// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/EditSession.h"

#include "EngineHostImpl.h"
#include "SafeFileReplace.h"

#include "aurora/project/ProjectFile.h"

#include <tracktion_engine/tracktion_engine.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <tuple>

namespace aurora::engine
{

namespace te = tracktion;
using core::Result;

bool MidiNoteInfo::operator== (const MidiNoteInfo& o) const
{
    constexpr double tolerance = 1.0e-6;
    return pitch == o.pitch && velocity == o.velocity
        && std::abs (startBeat - o.startBeat) < tolerance
        && std::abs (lengthBeats - o.lengthBeats) < tolerance;
}

std::string toUtf8 (const juce::File& f)              { return f.getFullPathName().toStdString(); }
juce::File fileFromUtf8 (const std::string& utf8)     { return juce::File (juce::String::fromUTF8 (utf8.c_str())); }

//==============================================================================
struct EditItemSnapshot::Data
{
    juce::ValueTree state;     ///< copy of the TRACK or AUDIOCLIP state, id included
    bool isTrack = false;
    int trackIndex = 0;        ///< track: its position among the audio tracks
    te::EditItemID trackId;    ///< clip: the track it was on
};

//==============================================================================
struct EditSession::Impl
{
    explicit Impl (te::Engine& e) : engine (e) {}

    te::Engine& engine;
    std::unique_ptr<te::Edit> edit;

    /** Source file (full path) -> the copy a successful save made of it. After a
        Save As this chains (original -> copy in A -> copy in B), so a Redo of an
        import finds the audio even after the original and project A are gone.
        Cleared when the Edit is replaced. */
    std::map<juce::String, juce::File> savedCopies;

    /** Tracktion writes recordings into the folder of the Edit's "file"; the
        retriever of every Edit reads this, so it can change at any time. */
    std::shared_ptr<juce::File> recordingFolder = std::make_shared<juce::File> (
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("AURORA Recordings"));

    /** The temporary track a recording goes to; 0 when not recording. */
    te::EditItemID recordTrackId;
    te::WaveInputDevice* recordInput = nullptr;

    /** The note being previewed (startNotePreview), to stop it again. */
    te::EditItemID previewTrackId;
    int previewPitch = -1;

    void clearEngineUndoHistory()   { edit->getUndoManager().clearUndoHistory(); }
};

namespace
{
    juce::File toFile (const std::filesystem::path& p)
    {
        return fileFromUtf8 (project::ProjectFile::pathToUtf8 (p));
    }

    std::unique_ptr<te::Edit> makeEdit (te::Engine& engine, const juce::ValueTree& state,
                                        std::shared_ptr<juce::File> recordingFolder)
    {
        te::Edit::Options options {
            engine,
            state,
            te::ProjectItemID::createNewID (0)
        };
        options.role = te::Edit::forEditing;
        options.numAudioTracks = 0;          // tracks are created by commands
        options.numUndoLevelsToStore = 1;    // undo is AURORA's CommandBus, not Tracktion's
        options.defaultMasterVolumedB = 0.0f; // Tracktion's default is -3 dB; AURORA starts neutral
        // Only used to place new recordings ("%projectdir%" = this file's folder).
        options.editFileRetriever = [recordingFolder] { return recordingFolder->getChildFile ("recording.tracktionedit"); };

        auto edit = te::Edit::createEdit (std::move (options));
        if (edit != nullptr)
            edit->getUndoManager().clearUndoHistory();
        return edit;
    }

    juce::ValueTree createEmptyState (te::Engine& engine)
    {
        return te::loadEditFromFile (engine, {}, te::ProjectItemID::createNewID (0));   // fresh, unsaved state
    }

    /** Calls fn for every audio clip's state in an Edit state tree. */
    void forEachAudioClipState (juce::ValueTree tree, const std::function<void (juce::ValueTree&)>& fn)
    {
        if (tree.hasType (te::IDs::AUDIOCLIP))
            fn (tree);

        for (auto child : tree)
            forEachAudioClipState (child, fn);
    }

    /** Where the audio of a clip state lives, for a state whose paths are absolute
        (the open Edit, see loadContent). */
    juce::File sourceOf (const juce::ValueTree& clipState)
    {
        const auto source = clipState[te::IDs::source].toString();
        return source.isNotEmpty() && juce::File::isAbsolutePath (source) ? juce::File (source) : juce::File();
    }

    /** Copies `source` into `audioFolder` unless an identical file is already
        there under its name (or a numbered variant of it). Returns the copy, or
        an empty File on failure. */
    juce::File copyIntoFolder (const juce::File& source, const juce::File& audioFolder)
    {
        auto candidate = audioFolder.getChildFile (source.getFileName());

        for (int n = 2; candidate.exists(); ++n)
        {
            if (candidate.getSize() == source.getSize() && candidate.hasIdenticalContentTo (source))
                return candidate;   // saved before: reuse

            candidate = audioFolder.getChildFile (source.getFileNameWithoutExtension() + " " + juce::String (n)
                                                  + source.getFileExtension());
        }

        return source.copyFileTo (candidate) ? candidate : juce::File();
    }

    juce::String relativePath (const juce::File& file, const juce::File& folder)
    {
        return file.getRelativePathFrom (folder).replaceCharacter ('\\', '/');   // portable between Windows and macOS
    }

    /** Points clips whose audio file was deleted at the copy a save made of it. */
    void useSavedCopiesIn (const EditSession& session, juce::ValueTree& state)
    {
        forEachAudioClipState (state, [&session] (juce::ValueTree& clip)
        {
            const auto source = sourceOf (clip);
            if (const auto resolved = session.resolveImportFile (source); resolved != source)
                clip.setProperty (te::IDs::source, resolved.getFullPathName(), nullptr);
        });
    }

    /** Writes the state as XML to target through a temporary file. */
    bool writeStateAtomically (const juce::ValueTree& state, const juce::File& target)
    {
        const auto temp = target.getSiblingFile (target.getFileName() + ".tmp");
        auto xml = state.createXml();

        if (xml != nullptr && xml->writeTo (temp) && replaceFileSafely (temp, target))
            return true;

        temp.deleteFile();
        return false;
    }
}

//==============================================================================
EditSession::EditSession (EngineHost& h)
    : host (h), impl (std::make_unique<Impl> (EngineHostAccess::getEngine (h)))
{
    impl->edit = makeEdit (impl->engine, createEmptyState (impl->engine), impl->recordingFolder);
}

EditSession::~EditSession()
{
    if (impl->edit != nullptr)
    {
        (void) stopRecording();
        impl->edit->getTransport().stop (false, true);
    }
}

void EditSession::reset()
{
    (void) stopRecording();   // a running recording is thrown away with the Edit
    impl->edit->getTransport().stop (false, true);
    impl->edit.reset();
    impl->savedCopies.clear();
    impl->edit = makeEdit (impl->engine, createEmptyState (impl->engine), impl->recordingFolder);
}

//==============================================================================
Result EditSession::saveContent (const std::filesystem::path& folderPath)
{
    const auto folder = toFile (folderPath);
    const auto audioFolder = folder.getChildFile (audioFolderName);

    if (! folder.createDirectory())
        return Result::fail ("Could not create the project folder " + toUtf8 (folder));

    // Work on a copy of the state: the open Edit keeps its (absolute) paths,
    // so saving changes nothing the user can undo.
    impl->edit->flushState();
    auto state = impl->edit->state.createCopy();

    std::map<juce::String, juce::File> copies;   // original -> copy, this save
    juce::String failure;

    forEachAudioClipState (state, [&] (juce::ValueTree& clip)
    {
        if (failure.isNotEmpty())
            return;

        // An original deleted after an earlier save is replaced by the project's copy.
        const auto source = resolveImportFile (sourceOf (clip));
        if (! source.existsAsFile())
            return;   // missing audio keeps its old reference; reported on open

        juce::File inProject;
        if (source.isAChildOf (audioFolder))
            inProject = source;
        else if (auto it = copies.find (source.getFullPathName()); it != copies.end())
            inProject = it->second;
        else
        {
            if (! audioFolder.createDirectory())
            {
                failure = "Could not create " + audioFolder.getFullPathName();
                return;
            }

            inProject = copyIntoFolder (source, audioFolder);
            if (inProject == juce::File())
            {
                failure = "Could not copy " + source.getFullPathName() + " into the project";
                return;
            }
            copies[source.getFullPathName()] = inProject;
        }

        clip.setProperty (te::IDs::source, relativePath (inProject, folder), nullptr);
    });

    if (failure.isNotEmpty())
        return Result::fail (failure.toStdString());

    const auto target = folder.getChildFile (editFileName);
    if (! writeStateAtomically (state, target))
        return Result::fail ("Could not write " + toUtf8 (target));

    for (auto& [original, copy] : copies)
        impl->savedCopies[original] = copy;

    return Result::ok();
}

Result EditSession::writeSnapshot (const std::filesystem::path& folderPath)
{
    const auto folder = toFile (folderPath);
    if (! folder.createDirectory())
        return Result::fail ("Could not create " + toUtf8 (folder));

    // The open Edit's paths are already absolute, so the snapshot finds the
    // audio wherever it is stored. Nothing is copied.
    impl->edit->flushState();
    auto state = impl->edit->state.createCopy();

    useSavedCopiesIn (*this, state);

    const auto target = folder.getChildFile (editFileName);
    if (! writeStateAtomically (state, target))
        return Result::fail ("Could not write " + toUtf8 (target));

    return Result::ok();
}

Result EditSession::loadContent (const std::filesystem::path& folderPath, int formatVersion)
{
    const auto folder = toFile (folderPath);
    const auto editFile = folder.getChildFile (editFileName);

    juce::ValueTree state;
    if (editFile.existsAsFile())
    {
        auto xml = juce::parseXML (editFile);
        state = xml != nullptr ? juce::ValueTree::fromXml (*xml) : juce::ValueTree();

        if (! state.hasType (te::IDs::EDIT))
            return Result::fail ("The project's track data (" + std::string (editFileName) + ") is damaged and could not be read");

        // Saved paths are relative to the project folder; the open Edit uses
        // absolute ones, so it does not depend on where it was loaded from.
        forEachAudioClipState (state, [&folder] (juce::ValueTree& clip)
        {
            const auto source = clip[te::IDs::source].toString();
            if (source.isNotEmpty() && ! juce::File::isAbsolutePath (source))
                clip.setProperty (te::IDs::source, folder.getChildFile (source).getFullPathName(), nullptr);
        });
    }
    else if (formatVersion <= 1)
    {
        state = createEmptyState (impl->engine);   // version 1 project: no tracks yet
    }
    else
    {
        return Result::fail ("The project's track data (" + std::string (editFileName)
                             + ") is missing. The project is incomplete and was not opened, so it cannot be overwritten by mistake.");
    }

    auto loaded = makeEdit (impl->engine, state, impl->recordingFolder);
    if (loaded == nullptr)
        return Result::fail ("Could not load the project's tracks");

    // Only now, with the new Edit ready, stop and replace the old one.
    (void) stopRecording();
    impl->edit->getTransport().stop (false, true);
    impl->edit = std::move (loaded);
    impl->savedCopies.clear();
    return Result::ok();
}

std::vector<std::string> EditSession::getMissingAudioFiles() const
{
    std::vector<std::string> missing;
    for (auto* track : te::getAudioTracks (*impl->edit))
        for (auto* clip : track->getClips())
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip))
                if (const auto f = wave->getSourceFileReference().getFile(); ! f.existsAsFile())
                    missing.push_back (f == juce::File() ? wave->getSourceFileReference().source.get().toStdString() : toUtf8 (f));
    return missing;
}

//==============================================================================
void EditSession::play()
{
    auto& transport = impl->edit->getTransport();
    transport.ensureContextAllocated();
    transport.play (false);
}

void EditSession::stop()
{
    impl->edit->getTransport().stop (false, false);
}

bool EditSession::isPlaying() const                 { return impl->edit->getTransport().isPlaying(); }
double EditSession::getPositionSeconds() const      { return impl->edit->getTransport().getPosition().inSeconds(); }

void EditSession::setPositionSeconds (double seconds)
{
    impl->edit->getTransport().setPosition (te::TimePosition::fromSeconds (std::max (0.0, seconds)));
}

void EditSession::playFromStartIfAtEnd()
{
    const auto end = getContentEndSeconds();
    if (end > 0.0 && getPositionSeconds() >= end)
        setPositionSeconds (0.0);

    play();
}

bool EditSession::stopIfPastEnd()
{
    if (isRecording())
        return false;   // recording runs on past the end of the existing clips

    const auto end = getContentEndSeconds();
    if (! isPlaying() || end <= 0.0 || getPositionSeconds() < end)
        return false;

    stop();
    return true;
}

//==============================================================================
void EditSession::applySettings (const project::ProjectSettings& settings)
{
    auto& tempos = impl->edit->tempoSequence;

    if (auto* tempo = tempos.getTempo (0); tempo != nullptr && ! juce::exactlyEqual (tempo->getBpm(), settings.tempoBpm))
        tempo->setBpm (settings.tempoBpm);

    if (auto* sig = tempos.getTimeSig (0); sig != nullptr
         && (sig->numerator.get() != settings.timeSignature.numerator
             || sig->denominator.get() != settings.timeSignature.denominator))
    {
        sig->numerator = settings.timeSignature.numerator;
        sig->denominator = settings.timeSignature.denominator;
    }

    impl->clearEngineUndoHistory();
}

double EditSession::getTempoBpm() const
{
    auto* tempo = impl->edit->tempoSequence.getTempo (0);
    return tempo != nullptr ? tempo->getBpm() : 0.0;
}

project::TimeSignature EditSession::getTimeSignature() const
{
    auto* sig = impl->edit->tempoSequence.getTimeSig (0);
    return sig != nullptr ? project::TimeSignature { sig->numerator.get(), sig->denominator.get() }
                          : project::TimeSignature {};
}

//==============================================================================
Result EditSession::checkAudioFile (const juce::File& file) const
{
    if (! file.existsAsFile())
        return Result::fail ("File not found: " + toUtf8 (file));

    te::AudioFile audioFile (impl->engine, file);

    if (! audioFile.isValid() || audioFile.getLength() <= 0.0)
        return Result::fail ("Not a supported audio file: " + file.getFileName().toStdString());

    return Result::ok();
}

juce::File EditSession::resolveImportFile (const juce::File& original) const
{
    if (original.existsAsFile())
        return original;

    // Follow the chain of saves: original -> copy in project A -> copy in
    // project B (Save As) ..., to the first copy that still exists.
    auto current = original;
    for (int hops = 0; hops < 32; ++hops)
    {
        const auto it = impl->savedCopies.find (current.getFullPathName());
        if (it == impl->savedCopies.end())
            break;

        current = it->second;
        if (current.existsAsFile())
            return current;
    }

    return original;
}

Result EditSession::insertAudioClip (const juce::File& file, double startSeconds, ClipId& newClipId)
{
    if (auto r = checkAudioFile (file); r.failed())
        return r;

    if (! std::isfinite (startSeconds) || startSeconds < 0.0)
        return Result::fail ("Clip start must be zero or later");

    auto& edit = *impl->edit;
    const auto length = te::AudioFile (impl->engine, file).getLength();
    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getTopLevelTracks (edit).getLast()), nullptr);

    if (track == nullptr)
        return Result::fail ("Could not create an audio track");

    const auto start = te::TimePosition::fromSeconds (startSeconds);
    auto clip = track->insertWaveClip (file.getFileNameWithoutExtension(), file,
                                       { { start, start + te::TimeDuration::fromSeconds (length) }, {} },
                                       false);
    if (clip == nullptr)
    {
        edit.deleteTrack (track.get());
        impl->clearEngineUndoHistory();
        return Result::fail ("Could not add " + file.getFileName().toStdString() + " to the project");
    }

    newClipId = clip->itemID.getRawID();
    impl->clearEngineUndoHistory();
    return Result::ok();
}

bool EditSession::removeAudioClip (ClipId clipId)
{
    if (clipId == 0)
        return false;

    auto* clip = te::findClipForID (*impl->edit, te::EditItemID::fromRawID (clipId));
    if (clip == nullptr)
        return false;

    auto* track = clip->getClipTrack();
    clip->removeFromParent();

    if (track != nullptr && track->getClips().isEmpty())
        impl->edit->deleteTrack (track);

    impl->clearEngineUndoHistory();
    return true;
}

std::vector<AudioClipInfo> EditSession::getAudioClips() const
{
    std::vector<AudioClipInfo> result;
    const auto tracks = te::getAudioTracks (*impl->edit);

    for (int t = 0; t < tracks.size(); ++t)
    {
        for (auto* clip : tracks[t]->getClips())
        {
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip))
            {
                const auto pos = wave->getPosition();
                result.push_back ({ wave->itemID.getRawID(),
                                    wave->getName().toStdString(),
                                    toUtf8 (wave->getSourceFileReference().getFile()),
                                    t,
                                    pos.getStart().inSeconds(),
                                    pos.getLength().inSeconds(),
                                    tracks[t]->itemID.getRawID(),
                                    pos.getOffset().inSeconds(),
                                    wave->getMaximumLength().inSeconds() });
            }
        }
    }
    return result;
}

int EditSession::getNumAudioTracks() const
{
    return te::getAudioTracks (*impl->edit).size();
}

std::optional<AudioClipInfo> EditSession::findAudioClip (ClipId clipId) const
{
    for (auto& c : getAudioClips())
        if (c.clipId == clipId)
            return c;
    return std::nullopt;
}

//==============================================================================
// Tracks, and putting tracks and clips back for undo/redo
//
// Tracktion reuses the object of a deleted track or clip while something
// (e.g. the playback graph) still holds it, and that object keeps its own
// state tree. So a restore must put back that very tree, brought up to the
// snapshot; inserting a copy would leave the object editing a tree that is
// no longer in the Edit. restoreTrack/restoreClip check this at the end.

namespace
{
    te::AudioTrack* findAudioTrack (te::Edit& edit, TrackId id)
    {
        return id == 0 ? nullptr : dynamic_cast<te::AudioTrack*> (te::findTrackForID (edit, te::EditItemID::fromRawID (id)));
    }

    /** Where a track must go to become the audio track at `index`. */
    te::TrackInsertPoint insertPointForAudioTrack (te::Edit& edit, int index)
    {
        const auto tracks = te::getAudioTracks (edit);
        if (index >= 0 && index < tracks.size())
            return te::TrackInsertPoint (*tracks[index], true);

        return te::TrackInsertPoint (nullptr, te::getTopLevelTracks (edit).getLast());
    }

    /** For each clip in a track state about to be put back: if Tracktion still
        holds that clip's object outside the Edit, use the object's own state
        tree (with the saved properties). */
    void useLiveClipStates (te::Edit& edit, juce::ValueTree& trackState)
    {
        for (int i = 0; i < trackState.getNumChildren(); ++i)
        {
            auto child = trackState.getChild (i);
            if (! te::Clip::isClipState (child))
                continue;

            auto live = edit.clipCache.findItem (te::EditItemID::fromID (child));
            if (live == nullptr || live->state == child || live->state.getParent().isValid())
                continue;

            auto liveState = live->state;
            liveState.copyPropertiesFrom (child, nullptr);
            trackState.removeChild (i, nullptr);
            trackState.addChild (liveState, i, nullptr);
        }
    }
}

std::vector<AudioTrackInfo> EditSession::getAudioTracks() const
{
    std::vector<AudioTrackInfo> result;
    for (auto* t : te::getAudioTracks (*impl->edit))
    {
        const auto id = t->itemID.getRawID();
        const bool instrument = ! t->pluginList.getPluginsOfType<te::FourOscPlugin>().isEmpty();
        result.push_back ({ id, t->getName().toStdString(), t->isMuted (false), t->isSolo (false),
                            instrument, instrument ? getInstrumentPreset (id) : std::string() });
    }
    return result;
}

int EditSession::getTrackIndex (TrackId id) const
{
    const auto tracks = te::getAudioTracks (*impl->edit);
    for (int i = 0; i < tracks.size(); ++i)
        if (tracks[i]->itemID.getRawID() == id)
            return i;
    return -1;
}

Result EditSession::insertAudioTrack (int index, TrackId& newTrackId)
{
    auto& edit = *impl->edit;
    auto track = edit.insertNewAudioTrack (insertPointForAudioTrack (edit, index), nullptr);
    impl->clearEngineUndoHistory();

    if (track == nullptr)
        return Result::fail ("Could not add a track (too many tracks?)");

    newTrackId = track->itemID.getRawID();
    return Result::ok();
}

EditItemSnapshot EditSession::snapshotTrack (TrackId id) const
{
    EditItemSnapshot snapshot;
    if (auto* track = findAudioTrack (*impl->edit, id))
    {
        impl->edit->flushState();
        auto data = std::make_shared<EditItemSnapshot::Data>();
        data->state = track->state.createCopy();
        data->isTrack = true;
        data->trackIndex = getTrackIndex (id);
        snapshot.data = std::move (data);
    }
    return snapshot;
}

bool EditSession::removeTrack (TrackId id)
{
    auto* track = findAudioTrack (*impl->edit, id);
    if (track == nullptr || te::EditItemID::fromRawID (id) == impl->recordTrackId)
        return false;

    if (impl->previewTrackId == track->itemID)
        stopNotePreview();   // send the note-off while the track still exists
    impl->edit->deleteTrack (track);
    impl->clearEngineUndoHistory();
    return true;
}

Result EditSession::restoreTrack (const EditItemSnapshot& snapshot)
{
    if (snapshot.isEmpty() || ! snapshot.data->isTrack)
        return Result::fail ("Nothing to restore");

    auto& edit = *impl->edit;
    const auto id = te::EditItemID::fromID (snapshot.data->state);
    if (te::findTrackForID (edit, id) != nullptr)
        return Result::fail ("The track already exists");

    juce::ValueTree state;
    if (auto cached = edit.trackCache.findItem (id); cached != nullptr && ! cached->state.getParent().isValid())
    {
        state = cached->state;   // its clips are the snapshot's: the history is linear
        state.copyPropertiesFrom (snapshot.data->state, nullptr);
    }
    else
    {
        state = snapshot.data->state.createCopy();
    }

    useLiveClipStates (edit, state);
    useSavedCopiesIn (*this, state);

    auto track = edit.insertTrack (insertPointForAudioTrack (edit, snapshot.data->trackIndex), state, nullptr);
    edit.updateMuteSoloStatuses();   // a track put back muted or soloed: Tracktion does not do this on insert
    impl->clearEngineUndoHistory();

    auto* restored = te::findTrackForID (edit, id);
    bool ok = track != nullptr && restored != nullptr && restored->state == state;

    if (auto* clipTrack = dynamic_cast<te::ClipTrack*> (restored))
        for (auto* clip : clipTrack->getClips())
            ok = ok && clip->state.getParent() == state;

    return ok ? Result::ok() : Result::fail ("Could not put the track back");
}

Result EditSession::setTrackMute (TrackId id, bool muted)
{
    auto* track = findAudioTrack (*impl->edit, id);
    if (track == nullptr)
        return Result::fail ("The track no longer exists");

    track->setMute (muted);
    impl->clearEngineUndoHistory();
    return Result::ok();
}

Result EditSession::setTrackSolo (TrackId id, bool solo)
{
    auto* track = findAudioTrack (*impl->edit, id);
    if (track == nullptr)
        return Result::fail ("The track no longer exists");

    track->setSolo (solo);
    impl->clearEngineUndoHistory();
    return Result::ok();
}

EditItemSnapshot EditSession::snapshotClip (ClipId clipId) const
{
    EditItemSnapshot snapshot;
    if (clipId == 0)
        return snapshot;

    if (auto* clip = te::findClipForID (*impl->edit, te::EditItemID::fromRawID (clipId)))
    {
        if (auto* track = clip->getClipTrack())
        {
            impl->edit->flushState();
            auto data = std::make_shared<EditItemSnapshot::Data>();
            data->state = clip->state.createCopy();
            data->trackId = track->itemID;
            snapshot.data = std::move (data);
        }
    }
    return snapshot;
}

bool EditSession::removeClip (ClipId clipId)
{
    if (clipId == 0)
        return false;

    auto* clip = te::findClipForID (*impl->edit, te::EditItemID::fromRawID (clipId));
    if (clip == nullptr)
        return false;

    clip->removeFromParent();
    impl->clearEngineUndoHistory();
    return true;
}

Result EditSession::insertAudioClipOnTrack (const juce::File& file, TrackId trackId, double startSeconds, ClipId& newClipId)
{
    if (auto r = checkAudioFile (file); r.failed())
        return r;

    if (! std::isfinite (startSeconds) || startSeconds < 0.0)
        return Result::fail ("Clip start must be zero or later");

    auto* track = findAudioTrack (*impl->edit, trackId);
    if (track == nullptr || te::EditItemID::fromRawID (trackId) == impl->recordTrackId)
        return Result::fail ("The track no longer exists");

    const auto length = te::AudioFile (impl->engine, file).getLength();
    const auto start = te::TimePosition::fromSeconds (startSeconds);
    auto clip = track->insertWaveClip (file.getFileNameWithoutExtension(), file,
                                       { { start, start + te::TimeDuration::fromSeconds (length) }, {} },
                                       false);
    impl->clearEngineUndoHistory();

    if (clip == nullptr)
        return Result::fail ("Could not add " + file.getFileName().toStdString() + " to the track");

    newClipId = clip->itemID.getRawID();
    return Result::ok();
}

namespace
{
    /** An audio or MIDI clip on a track (the kinds of clip AURORA edits). */
    te::Clip* findEditableClip (te::Edit& edit, ClipId id)
    {
        auto* clip = id == 0 ? nullptr : te::findClipForID (edit, te::EditItemID::fromRawID (id));
        return dynamic_cast<te::WaveAudioClip*> (clip) != nullptr || dynamic_cast<te::MidiClip*> (clip) != nullptr
                   ? clip : nullptr;
    }

    bool hasSynth (const te::AudioTrack& track)
    {
        return ! track.pluginList.getPluginsOfType<te::FourOscPlugin>().isEmpty();
    }

    bool isValidTime (double t)    { return std::isfinite (t) && t >= 0.0; }
}

Result EditSession::moveClip (ClipId clipId, TrackId trackId, double startSeconds)
{
    auto& edit = *impl->edit;
    auto* clip = findEditableClip (edit, clipId);
    if (clip == nullptr)
        return Result::fail ("The clip no longer exists");

    auto* track = findAudioTrack (edit, trackId);
    if (track == nullptr || te::EditItemID::fromRawID (trackId) == impl->recordTrackId)
        return Result::fail ("The track no longer exists");

    if (dynamic_cast<te::MidiClip*> (clip) != nullptr && ! hasSynth (*track))
        return Result::fail ("A MIDI clip can only go onto an instrument track");

    if (! isValidTime (startSeconds))
        return Result::fail ("Clip start must be zero or later");

    te::Clip::Ptr keepAlive (clip);
    if (clip->getClipTrack() != track && ! clip->moveTo (*track))
        return Result::fail ("Could not move the clip to that track");

    clip->setStart (te::TimePosition::fromSeconds (startSeconds), false, true);
    impl->clearEngineUndoHistory();
    return Result::ok();
}

Result EditSession::trimClip (ClipId clipId, double startSeconds, double lengthSeconds)
{
    auto* clip = findEditableClip (*impl->edit, clipId);
    if (clip == nullptr)
        return Result::fail ("The clip no longer exists");

    if (! isValidTime (startSeconds) || ! std::isfinite (lengthSeconds) || lengthSeconds < minClipSeconds)
        return Result::fail ("A clip must start at zero or later and be at least 10 ms long");

    const auto pos = clip->getPosition();
    const auto offset = pos.getOffset().inSeconds() + (startSeconds - pos.getStart().inSeconds());
    constexpr double tolerance = 1.0e-6;

    if (offset < -tolerance)
        return Result::fail ("A clip cannot start before its content");

    if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip))
        if (offset + lengthSeconds > wave->getMaximumLength().inSeconds() + tolerance)
            return Result::fail ("A clip cannot be longer than its audio file");

    const auto start = te::TimePosition::fromSeconds (startSeconds);
    clip->setPosition ({ { start, start + te::TimeDuration::fromSeconds (lengthSeconds) },
                         te::TimeDuration::fromSeconds (std::max (0.0, offset)) });
    impl->clearEngineUndoHistory();
    return Result::ok();
}

Result EditSession::splitClip (ClipId clipId, double atSeconds, ClipId& rightClipId)
{
    auto* clip = findEditableClip (*impl->edit, clipId);
    if (clip == nullptr)
        return Result::fail ("The clip no longer exists");

    const auto pos = clip->getPosition();
    if (! std::isfinite (atSeconds)
         || atSeconds < pos.getStart().inSeconds() + minClipSeconds
         || atSeconds > pos.getEnd().inSeconds() - minClipSeconds)
        return Result::fail ("The split point must be inside the clip");

    auto* track = clip->getClipTrack();
    auto* right = track != nullptr ? track->splitClip (*clip, te::TimePosition::fromSeconds (atSeconds)) : nullptr;
    impl->clearEngineUndoHistory();

    if (right == nullptr)
        return Result::fail ("Could not split the clip");

    rightClipId = right->itemID.getRawID();
    return Result::ok();
}

Result EditSession::restoreClip (const EditItemSnapshot& snapshot)
{
    if (snapshot.isEmpty() || snapshot.data->isTrack)
        return Result::fail ("Nothing to restore");

    auto& edit = *impl->edit;
    auto* track = dynamic_cast<te::ClipTrack*> (te::findTrackForID (edit, snapshot.data->trackId));
    if (track == nullptr)
        return Result::fail ("The clip's track no longer exists");

    const auto id = te::EditItemID::fromID (snapshot.data->state);

    te::Clip::Ptr existing = te::findClipForID (edit, id);   // in the Edit (e.g. moved or trimmed since)
    if (existing == nullptr)
        existing = edit.clipCache.findItem (id);             // removed, but Tracktion still holds it

    const bool needsInsert = existing == nullptr || ! existing->state.getParent().isValid() || existing->getClipTrack() != track;
    if (needsInsert && track->getClips().size() >= impl->engine.getEngineBehaviour().getEditLimits().maxClipsInTrack)
        return Result::fail ("The clip's track is full");   // checked first, so nothing is changed

    juce::ValueTree state;
    te::ClipTrack* previousTrack = nullptr;
    juce::ValueTree previousProperties;

    if (existing != nullptr)
    {
        state = existing->state;
        previousProperties = state.createCopy();

        if (existing->getClipTrack() != track && state.getParent().isValid())
        {
            previousTrack = existing->getClipTrack();
            existing->removeFromParent();   // on another track: put it back on its old one below
        }

        state.copyPropertiesFrom (snapshot.data->state, nullptr);
    }
    else
    {
        state = snapshot.data->state.createCopy();
    }

    useSavedCopiesIn (*this, state);

    if (! state.getParent().isValid() && track->insertClipWithState (state) == nullptr && previousTrack != nullptr)
    {
        // Could not go back: leave the clip where it was, unchanged.
        state.copyPropertiesFrom (previousProperties, nullptr);
        if (! state.getParent().isValid())
            previousTrack->insertClipWithState (state);
    }

    impl->clearEngineUndoHistory();

    auto* restored = te::findClipForID (edit, id);
    return restored != nullptr && restored->state == state && restored->getClipTrack() == track
               ? Result::ok() : Result::fail ("Could not put the clip back");
}

//==============================================================================
// Instrument tracks and MIDI (M3)

Result EditSession::insertInstrumentTrack (int index, TrackId& newTrackId)
{
    auto& edit = *impl->edit;
    auto track = edit.insertNewAudioTrack (insertPointForAudioTrack (edit, index), nullptr);

    if (track == nullptr)
    {
        impl->clearEngineUndoHistory();
        return Result::fail ("Could not add a track (too many tracks?)");
    }

    // The synth goes first, before Tracktion's volume and level meter plugins.
    auto synth = edit.getPluginCache().createNewPlugin (te::FourOscPlugin::xmlTypeName, {});
    if (synth != nullptr)
        track->pluginList.insertPlugin (synth, 0, nullptr);
    impl->clearEngineUndoHistory();

    if (synth == nullptr)
    {
        edit.deleteTrack (track.get());
        impl->clearEngineUndoHistory();
        return Result::fail ("Could not create the built-in synth");
    }

    newTrackId = track->itemID.getRawID();
    return Result::ok();
}

bool EditSession::isInstrumentTrack (TrackId id) const
{
    auto* track = findAudioTrack (*impl->edit, id);
    return track != nullptr && hasSynth (*track);
}

//==============================================================================
// Sounds of the built-in synth (M3d)

namespace
{
    /** A preset lists only the 4OSC settings that differ from 4OSC's defaults:
        FourOscPlugin::restorePluginStateFromValueTree() resets every setting
        that is missing to its default, so applying one gives the same sound
        whatever was set before. Property names are Tracktion's (oscillators
        are numbered 1-4; wave shapes: 1 sine, 2 triangle, 3 saw, 5 square). */
    struct InstrumentPresetDefinition
    {
        InstrumentPresetInfo info;
        std::vector<std::pair<const char*, juce::var>> settings;
    };

    const std::vector<InstrumentPresetDefinition>& getPresetDefinitions()
    {
        static const std::vector<InstrumentPresetDefinition> presets {
            { { "sine", "Sine" }, {} },
            { { "saw-lead", "Saw Lead" },
              { { "waveShape1", 3 }, { "voices1", 2 }, { "detune1", 0.08 },
                { "ampAttack", 0.005 }, { "ampSustain", 90.0 }, { "ampRelease", 0.15 },
                { "filterType", 1 }, { "filterFreq", 115.0 }, { "filterResonance", 20.0 } } },
            { { "square-bass", "Square Bass" },
              { { "waveShape1", 5 }, { "tune1", -12 },
                { "ampAttack", 0.002 }, { "ampDecay", 0.3 }, { "ampSustain", 60.0 }, { "ampRelease", 0.05 },
                { "filterType", 1 }, { "filterFreq", 80.0 }, { "filterAmount", 0.3 },
                { "filterDecay", 0.25 }, { "filterSustain", 20.0 } } },
            { { "soft-pad", "Soft Pad" },
              { { "waveShape1", 2 }, { "waveShape2", 3 }, { "level2", -14.0 }, { "fineTune2", 7.0 },
                { "ampAttack", 0.6 }, { "ampSustain", 100.0 }, { "ampRelease", 1.2 },
                { "filterType", 1 }, { "filterFreq", 90.0 },
                { "reverbOn", true }, { "reverbSize", 0.6 }, { "reverbMix", 0.25 }, { "reverbWidth", 1.0 } } },
            { { "pluck", "Pluck" },
              { { "waveShape1", 3 },
                { "ampAttack", 0.001 }, { "ampDecay", 0.35 }, { "ampSustain", 0.0 }, { "ampRelease", 0.25 },
                { "filterType", 1 }, { "filterFreq", 60.0 }, { "filterAmount", 0.6 },
                { "filterDecay", 0.2 }, { "filterSustain", 0.0 } } },
        };
        return presets;
    }

    const InstrumentPresetDefinition* findPresetDefinition (const std::string& id)
    {
        for (auto& p : getPresetDefinitions())
            if (p.info.id == id)
                return &p;
        return nullptr;
    }

    /** AURORA's own property on the synth's state: the preset id. Saved with
        the Edit; 4OSC ignores it. */
    const juce::Identifier presetProperty ("auroraPreset");

    te::FourOscPlugin* findSynth (te::Edit& edit, TrackId id)
    {
        if (auto* track = findAudioTrack (edit, id))
            return track->pluginList.getPluginsOfType<te::FourOscPlugin>().getFirst();
        return nullptr;
    }
}

const std::vector<InstrumentPresetInfo>& EditSession::getInstrumentPresets()
{
    static const std::vector<InstrumentPresetInfo> infos = []
    {
        std::vector<InstrumentPresetInfo> result;
        for (auto& p : getPresetDefinitions())
            result.push_back (p.info);
        return result;
    }();
    return infos;
}

std::string EditSession::getInstrumentPreset (TrackId trackId) const
{
    auto* synth = findSynth (*impl->edit, trackId);
    if (synth == nullptr)
        return {};

    const auto id = synth->state.getProperty (presetProperty).toString().toStdString();
    return findPresetDefinition (id) != nullptr ? id : std::string (defaultInstrumentPreset);
}

Result EditSession::setInstrumentPreset (TrackId trackId, const std::string& presetId)
{
    auto* synth = findSynth (*impl->edit, trackId);
    if (synth == nullptr)
        return Result::fail ("Only instrument tracks have a sound to choose");
    const auto* preset = findPresetDefinition (presetId);
    if (preset == nullptr)
        return Result::fail ("Unknown sound: " + presetId);

    juce::ValueTree settings (te::IDs::PLUGIN);
    for (auto& [property, value] : preset->settings)
        settings.setProperty (property, value, nullptr);

    synth->restorePluginStateFromValueTree (settings);
    synth->state.setProperty (presetProperty, juce::String (presetId), nullptr);
    impl->clearEngineUndoHistory();
    return Result::ok();
}

std::string EditSession::getInstrumentState (TrackId trackId) const
{
    auto* synth = findSynth (*impl->edit, trackId);
    if (synth == nullptr)
        return {};

    // 4OSC keeps every setting in its state (CachedValues write through), so the state is current.
    return synth->state.toXmlString().toStdString();
}

Result EditSession::restoreInstrumentState (TrackId trackId, const std::string& stateText)
{
    auto* synth = findSynth (*impl->edit, trackId);
    if (synth == nullptr)
        return Result::fail ("The instrument track no longer exists");

    const auto saved = juce::ValueTree::fromXml (stateText);
    if (! saved.isValid())
        return Result::fail ("Invalid synth settings");

    synth->restorePluginStateFromValueTree (saved);
    // Assigning a CachedValue writes its property even when it equals the
    // default; make the properties (auroraPreset included) exactly the saved
    // ones again. A removed property reads as its default, so the sound stays.
    synth->state.copyPropertiesFrom (saved, nullptr);
    for (auto* p : synth->getAutomatableParameters())
        p->updateFromAttachedValue();
    impl->clearEngineUndoHistory();
    return Result::ok();
}

Result EditSession::checkMidiNote (const MidiNoteInfo& n)
{
    if (n.pitch < 0 || n.pitch > 127)
        return Result::fail ("A note's pitch must be between 0 and 127");
    if (n.velocity < 1 || n.velocity > 127)
        return Result::fail ("A note's velocity must be between 1 and 127");
    if (! isValidTime (n.startBeat))
        return Result::fail ("A note must start at beat 0 or later");
    if (! std::isfinite (n.lengthBeats) || n.lengthBeats < minNoteBeats - 1.0e-9)
        return Result::fail ("A note must be at least 1/64 of a beat long");
    return Result::ok();
}

Result EditSession::insertMidiClip (TrackId trackId, double startBeat, double lengthBeats, ClipId& newClipId,
                                    const std::string& name)
{
    auto& edit = *impl->edit;
    auto* track = findAudioTrack (edit, trackId);
    if (track == nullptr || te::EditItemID::fromRawID (trackId) == impl->recordTrackId)
        return Result::fail ("The track no longer exists");

    if (! hasSynth (*track))
        return Result::fail ("MIDI clips go on instrument tracks (Edit > Add Instrument Track)");

    if (! isValidTime (startBeat) || ! std::isfinite (lengthBeats) || lengthBeats < minMidiClipBeats)
        return Result::fail ("A MIDI clip must start at beat 0 or later and be at least 1/16 of a beat long");

    if (track->getClips().size() >= impl->engine.getEngineBehaviour().getEditLimits().maxClipsInTrack)
        return Result::fail ("The track is full");

    const auto range = edit.tempoSequence.toTime (te::BeatRange (te::BeatPosition::fromBeats (startBeat),
                                                                  te::BeatDuration::fromBeats (lengthBeats)));
    auto clip = track->insertMIDIClip (name.empty() ? juce::String ("MIDI") : juce::String::fromUTF8 (name.c_str()), range, nullptr);
    impl->clearEngineUndoHistory();

    if (clip == nullptr)
        return Result::fail ("Could not add a MIDI clip");

    newClipId = clip->itemID.getRawID();
    return Result::ok();
}

std::vector<MidiClipInfo> EditSession::getMidiClips() const
{
    std::vector<MidiClipInfo> result;
    auto& edit = *impl->edit;
    const auto tracks = te::getAudioTracks (edit);

    for (int t = 0; t < tracks.size(); ++t)
    {
        for (auto* clip : tracks[t]->getClips())
        {
            auto* midi = dynamic_cast<te::MidiClip*> (clip);
            if (midi == nullptr)
                continue;

            const auto pos = midi->getPosition();
            MidiClipInfo info;
            info.clipId = midi->itemID.getRawID();
            info.name = midi->getName().toStdString();
            info.trackIndex = t;
            info.trackId = tracks[t]->itemID.getRawID();
            info.startSeconds = pos.getStart().inSeconds();
            info.lengthSeconds = pos.getLength().inSeconds();
            const auto beats = edit.tempoSequence.toBeats (pos.time);
            info.startBeat = beats.getStart().inBeats();
            info.lengthBeats = beats.getLength().inBeats();
            info.contentStartBeat = midi->getContentBeatAtTime (pos.getStart()).inBeats();
            info.contentEndBeat = midi->getContentBeatAtTime (pos.getEnd()).inBeats();

            for (auto* n : midi->getSequence().getNotes())
                info.notes.push_back ({ n->getNoteNumber(), n->getStartBeat().inBeats(),
                                        n->getLengthBeats().inBeats(), n->getVelocity() });

            std::sort (info.notes.begin(), info.notes.end(), [] (const MidiNoteInfo& a, const MidiNoteInfo& b)
            {
                return std::tie (a.startBeat, a.pitch, a.lengthBeats) < std::tie (b.startBeat, b.pitch, b.lengthBeats);
            });

            result.push_back (std::move (info));
        }
    }
    return result;
}

std::optional<MidiClipInfo> EditSession::findMidiClip (ClipId clipId) const
{
    for (auto& c : getMidiClips())
        if (c.clipId == clipId)
            return c;
    return std::nullopt;
}

Result EditSession::setMidiNotes (ClipId clipId, const std::vector<MidiNoteInfo>& notes)
{
    auto* clip = clipId == 0 ? nullptr
                             : dynamic_cast<te::MidiClip*> (te::findClipForID (*impl->edit, te::EditItemID::fromRawID (clipId)));
    if (clip == nullptr)
        return Result::fail ("The MIDI clip no longer exists");

    for (const auto& n : notes)
        if (auto r = checkMidiNote (n); r.failed())
            return r;

    auto& sequence = clip->getSequence();
    sequence.removeAllNotes (nullptr);
    for (const auto& n : notes)
        sequence.addNote (n.pitch, te::BeatPosition::fromBeats (n.startBeat), te::BeatDuration::fromBeats (n.lengthBeats),
                          n.velocity, 0, nullptr);

    impl->clearEngineUndoHistory();
    return Result::ok();
}

Result EditSession::startNotePreview (TrackId trackId, int pitch, int velocity)
{
    stopNotePreview();

    auto* track = findAudioTrack (*impl->edit, trackId);
    if (track == nullptr || ! hasSynth (*track))
        return Result::fail ("Notes can only be heard on an instrument track");
    if (pitch < 0 || pitch > 127 || velocity < 1 || velocity > 127)
        return Result::fail ("Pitch must be 0-127 and velocity 1-127");

    // The live MIDI path exists once the playback graph does.
    impl->edit->getTransport().ensureContextAllocated();
    track->injectLiveMidiMessage (juce::MidiMessage::noteOn (1, pitch, (juce::uint8) velocity), 0);
    impl->previewTrackId = track->itemID;
    impl->previewPitch = pitch;
    return Result::ok();
}

void EditSession::stopNotePreview()
{
    if (impl->previewPitch < 0)
        return;

    if (auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*impl->edit, impl->previewTrackId)))
        track->injectLiveMidiMessage (juce::MidiMessage::noteOff (1, impl->previewPitch), 0);

    impl->previewTrackId = {};
    impl->previewPitch = -1;
}

double EditSession::beatsToSeconds (double beats) const
{
    return impl->edit->tempoSequence.toTime (te::BeatPosition::fromBeats (beats)).inSeconds();
}

double EditSession::secondsToBeats (double seconds) const
{
    return impl->edit->tempoSequence.toBeats (te::TimePosition::fromSeconds (seconds)).inBeats();
}

double EditSession::getContentEndSeconds() const
{
    double end = 0.0;
    for (const auto& c : getAudioClips())
        end = std::max (end, c.startSeconds + c.lengthSeconds);
    for (const auto& c : getMidiClips())
        end = std::max (end, c.startSeconds + c.lengthSeconds);
    return end;
}

float EditSession::measureOutputPeak (double startSeconds, double endSeconds)
{
    if (! (endSeconds > startSeconds))
        return 0.0f;

    auto& edit = *impl->edit;
    juce::BigInteger allTracks;
    allTracks.setRange (0, te::getAllTracks (edit).size(), true);

    const auto stats = te::Renderer::measureStatistics ("AURORA peak", edit,
                                                        { te::TimePosition::fromSeconds (std::max (0.0, startSeconds)),
                                                          te::TimePosition::fromSeconds (endSeconds) },
                                                        allTracks, 512, 44100.0);
    return stats.peak;
}

//==============================================================================
float EditSession::getMasterVolumeDb() const
{
    auto vol = impl->edit->getMasterVolumePlugin();
    return vol != nullptr ? vol->getVolumeDb() : 0.0f;
}

Result EditSession::setMasterVolumeDb (float db)
{
    if (! std::isfinite (db) || db < minMasterVolumeDb || db > maxMasterVolumeDb)
        return Result::fail ("Master volume must be between " + std::to_string ((int) minMasterVolumeDb)
                             + " dB and +" + std::to_string ((int) maxMasterVolumeDb) + " dB");

    auto vol = impl->edit->getMasterVolumePlugin();
    if (vol == nullptr)
        return Result::fail ("The project has no master volume");

    vol->setVolumeDb (db);
    impl->clearEngineUndoHistory();
    return Result::ok();
}

//==============================================================================
Result EditSession::exportWav (const juce::File& target, const ExportOptions& options)
{
    if (target == juce::File() || target.isDirectory())
        return Result::fail ("Choose a file name to export to");

    if (! (options.sampleRate >= 8000.0 && options.sampleRate <= 384000.0))
        return Result::fail ("Unsupported sample rate for export");

    if (options.bitDepth != 16 && options.bitDepth != 24 && options.bitDepth != 32)
        return Result::fail ("Export bit depth must be 16, 24 or 32");

    const auto end = getContentEndSeconds();
    if (end <= 0.0)
        return Result::fail ("The project is empty; import some audio before exporting");

    if (! target.getParentDirectory().createDirectory())
        return Result::fail ("Could not create the folder " + toUtf8 (target.getParentDirectory()));

    if (isRecording())
        return Result::fail ("Stop recording before exporting");

    stop();   // the render takes over the Edit's playback graph

    auto& edit = *impl->edit;
    const auto temp = target.getSiblingFile (target.getFileNameWithoutExtension() + ".aurora-export.tmp.wav");
    temp.deleteFile();

    te::Renderer::Parameters params (edit);
    params.destFile = temp;
    params.audioFormat = impl->engine.getAudioFileFormatManager().getWavFormat();
    params.bitDepth = options.bitDepth;
    params.sampleRateForAudio = options.sampleRate;
    params.blockSizeForAudio = 512;
    params.time = { te::TimePosition(), te::TimePosition::fromSeconds (end) };
    params.tracksToDo.setRange (0, te::getAllTracks (edit).size(), true);
    params.usePlugins = true;
    params.useMasterPlugins = true;    // includes the master volume: export what you hear
    params.checkNodesForAudio = false; // a silent project still exports (as silence)

    const auto written = te::Renderer::renderToFile ("AURORA export", params);

    if (written != temp || ! temp.existsAsFile())
    {
        temp.deleteFile();
        return Result::fail ("Could not render the project to " + toUtf8 (target));
    }

    if (! replaceFileSafely (temp, target))
        return Result::fail ("Could not write " + toUtf8 (target));

    return Result::ok();
}

//==============================================================================
std::vector<AudioInputInfo> EditSession::getAudioInputs() const
{
    std::vector<AudioInputInfo> inputs;
    auto& dm = impl->engine.getDeviceManager();
    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
        if (auto* in = dm.getWaveInDevice (i))
            inputs.push_back ({ in->getName().toStdString(), in->isStereoPair() });
    return inputs;
}

void EditSession::setRecordingFolder (const juce::File& folder)   { *impl->recordingFolder = folder; }
juce::File EditSession::getRecordingFolder() const                { return *impl->recordingFolder; }

bool EditSession::isRecording() const
{
    return impl->recordTrackId.isValid();
}

Result EditSession::startRecording (int inputIndex)
{
    if (isRecording())
        return Result::fail ("Already recording");

    stopNotePreview();   // a previewed note must not keep sounding into the recording
    auto& dm = impl->engine.getDeviceManager();
    if (inputIndex < 0 || inputIndex >= dm.getNumWaveInDevices() || dm.getWaveInDevice (inputIndex) == nullptr)
        return Result::fail ("No audio input to record from. Turn one on in File > Audio Settings.");

    if (! impl->recordingFolder->createDirectory() || ! impl->recordingFolder->hasWriteAccess())
        return Result::fail ("Cannot write recordings to " + toUtf8 (*impl->recordingFolder));

    auto* input = dm.getWaveInDevice (inputIndex);
    input->setEnabled (true);
    input->setMonitorMode (te::InputDevice::MonitorMode::off);   // no feedback through the speakers
    input->setFilenameMask ("%projectdir%/Recording %date% %time%");
    dm.dispatchPendingUpdates();

    auto& edit = *impl->edit;
    auto& transport = edit.getTransport();
    transport.stop (false, false);
    transport.ensureContextAllocated();

    auto* context = transport.getCurrentPlaybackContext();
    te::InputDeviceInstance* instance = nullptr;
    if (context != nullptr)
        for (auto* i : context->getAllInputs())
            if (&i->owner == input)
                instance = i;

    if (instance == nullptr)
        return Result::fail ("The audio input " + input->getName().toStdString() + " is not available");

    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getTopLevelTracks (edit).getLast()), nullptr);
    if (track == nullptr)
        return Result::fail ("Could not create a track to record on");

    track->setName ("Recording");

    auto cleanUp = [&]
    {
        (void) instance->removeTarget (track->itemID, nullptr);
        edit.deleteTrack (track.get());
        impl->clearEngineUndoHistory();
    };

    if (auto target = instance->setTarget (track->itemID, true, nullptr, 0); ! target)
    {
        cleanUp();
        return Result::fail ("Could not route the input: " + target.error().toStdString());
    }

    instance->setRecordingEnabled (track->itemID, true);
    impl->recordTrackId = track->itemID;
    impl->recordInput = input;

    transport.record (false, false);

    if (! transport.isRecording())
    {
        impl->recordTrackId = {};
        impl->recordInput = nullptr;
        cleanUp();
        return Result::fail ("Recording could not start (is the audio device running?)");
    }

    impl->clearEngineUndoHistory();
    return Result::ok();
}

std::vector<RecordedTake> EditSession::stopRecording()
{
    std::vector<RecordedTake> takes;
    if (! isRecording())
        return takes;

    auto& edit = *impl->edit;
    edit.getTransport().stop (false, true);   // finishes the files and adds their clips

    const auto trackId = impl->recordTrackId;
    impl->recordTrackId = {};

    if (auto* context = edit.getTransport().getCurrentPlaybackContext())
        for (auto* i : context->getAllInputs())
            if (&i->owner == impl->recordInput)
                if (i->getTargets().contains (trackId))
                {
                    i->setRecordingEnabled (trackId, false);
                    (void) i->removeTarget (trackId, nullptr);
                }

    impl->recordInput = nullptr;

    if (auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (edit, trackId)))
    {
        for (auto* clip : track->getClips())
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip))
                if (const auto f = wave->getSourceFileReference().getFile(); f.existsAsFile())
                    takes.push_back ({ f, wave->getPosition().getStart().inSeconds() });

        edit.deleteTrack (track);
    }

    impl->clearEngineUndoHistory();
    return takes;
}

} // namespace aurora::engine
