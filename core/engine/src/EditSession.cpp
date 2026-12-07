// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/EditSession.h"

#include "aurora/project/ProjectFile.h"

#include <tracktion_engine/tracktion_engine.h>

#include <functional>
#include <map>

#include <cmath>

namespace aurora::engine
{

namespace te = tracktion;
using core::Result;

std::string toUtf8 (const juce::File& f)              { return f.getFullPathName().toStdString(); }
juce::File fileFromUtf8 (const std::string& utf8)     { return juce::File (juce::String::fromUTF8 (utf8.c_str())); }

//==============================================================================
EditSession::EditSession (EngineHost& h)
    : host (h), engine (h.getEngine())
{
    createEmptyEdit();
}

EditSession::~EditSession()
{
    if (edit != nullptr)
        edit->getTransport().stop (false, true);
}

std::unique_ptr<te::Edit> EditSession::makeEdit (const juce::ValueTree& state)
{
    te::Edit::Options options {
        engine,
        state,
        te::ProjectItemID::createNewID (0)
    };
    options.role = te::Edit::forEditing;
    options.numAudioTracks = 0;          // tracks are created by commands
    options.numUndoLevelsToStore = 1;    // undo is AURORA's CommandBus, not Tracktion's

    // Clip paths inside a saved project are relative to the project folder
    // ("audio/x.wav"), so the project can be moved or copied to another computer.
    options.filePathResolver = [folder = projectFolder] (const juce::String& path) -> juce::File
    {
        if (path.isEmpty())
            return {};
        if (juce::File::isAbsolutePath (path))
            return juce::File (path);
        if (*folder == juce::File())
            return {};
        return folder->getChildFile (path);
    };

    auto newEdit = te::Edit::createEdit (std::move (options));
    newEdit->getUndoManager().clearUndoHistory();
    return newEdit;
}

void EditSession::createEmptyEdit()
{
    edit = makeEdit (te::loadEditFromFile (engine, {}, te::ProjectItemID::createNewID (0)));   // fresh, unsaved state
}

void EditSession::reset()
{
    if (edit != nullptr)
        edit->getTransport().stop (false, true);

    edit.reset();
    *projectFolder = juce::File();
    createEmptyEdit();
}

//==============================================================================
namespace
{
    /** A name in `folder` for a copy of `source`: the same name if free,
        otherwise "name 2.wav", "name 3.wav", ... */
    juce::File uniqueTargetFor (const juce::File& folder, const juce::File& source)
    {
        auto target = folder.getChildFile (source.getFileName());
        for (int n = 2; target.exists(); ++n)
            target = folder.getChildFile (source.getFileNameWithoutExtension() + " " + juce::String (n) + source.getFileExtension());
        return target;
    }

    juce::String relativePath (const juce::File& file, const juce::File& folder)
    {
        return file.getRelativePathFrom (folder).replaceCharacter ('\\', '/');   // portable between Windows and macOS
    }
}

Result EditSession::saveContent (const std::filesystem::path& folderPath)
{
    const auto folder = fileFromUtf8 (project::ProjectFile::pathToUtf8 (folderPath));
    const auto audioFolder = folder.getChildFile (audioFolderName);

    if (! folder.createDirectory())
        return Result::fail ("Could not create the project folder " + toUtf8 (folder));

    // 1. Copy audio that is not yet inside this project. Copies made for one
    //    source file are reused by every clip that uses it.
    struct Change { te::SourceFileReference* ref; juce::String oldSource, newSource; };
    std::vector<Change> changes;
    std::map<juce::String, juce::File> copied;

    for (auto* track : te::getAudioTracks (*edit))
    {
        for (auto* clip : track->getClips())
        {
            auto* wave = dynamic_cast<te::WaveAudioClip*> (clip);
            if (wave == nullptr)
                continue;

            auto& ref = wave->getSourceFileReference();
            const auto source = ref.getFile();
            if (! source.existsAsFile())
                continue;   // missing media stays as it is; reported on load

            juce::File inProject;
            if (source.isAChildOf (audioFolder))
                inProject = source;
            else if (auto it = copied.find (source.getFullPathName()); it != copied.end())
                inProject = it->second;
            else
            {
                if (! audioFolder.createDirectory())
                    return Result::fail ("Could not create " + toUtf8 (audioFolder));

                inProject = uniqueTargetFor (audioFolder, source);
                if (! source.copyFileTo (inProject))
                    return Result::fail ("Could not copy " + toUtf8 (source) + " into the project");

                copied[source.getFullPathName()] = inProject;
            }

            changes.push_back ({ &ref, ref.source.get(), relativePath (inProject, folder) });
        }
    }

    // 2. Point the clips at the copies, relative to the new folder.
    const auto oldFolder = *projectFolder;
    *projectFolder = folder;
    for (auto& c : changes)
        if (c.ref->source.get() != c.newSource)
            c.ref->source = c.newSource;

    // 3. Write the Edit through a temporary file, then replace the old one.
    edit->flushState();
    const auto target = folder.getChildFile (editFileName);
    const auto temp = folder.getChildFile (juce::String (editFileName) + ".tmp");
    auto xml = edit->state.createXml();
    const bool written = xml != nullptr && xml->writeTo (temp) && temp.moveFileTo (target);

    if (! written)
    {
        temp.deleteFile();
        *projectFolder = oldFolder;
        for (auto& c : changes)
            if (c.ref->source.get() != c.oldSource)
                c.ref->source = c.oldSource;
        clearEngineUndoHistory();
        return Result::fail ("Could not write " + toUtf8 (target));
    }

    clearEngineUndoHistory();
    return Result::ok();
}

Result EditSession::writeSnapshot (const std::filesystem::path& folderPath)
{
    const auto folder = fileFromUtf8 (project::ProjectFile::pathToUtf8 (folderPath));
    if (! folder.createDirectory())
        return Result::fail ("Could not create " + toUtf8 (folder));

    edit->flushState();
    auto state = edit->state.createCopy();

    // Absolute paths, so the snapshot finds the audio wherever it is stored.
    std::function<void (juce::ValueTree)> makeSourcesAbsolute = [&] (juce::ValueTree v)
    {
        if (v.hasType (te::IDs::AUDIOCLIP) && v.hasProperty (te::IDs::source))
        {
            const auto source = v[te::IDs::source].toString();
            if (source.isNotEmpty() && ! juce::File::isAbsolutePath (source))
                if (const auto file = edit->filePathResolver (source); file != juce::File())
                    v.setProperty (te::IDs::source, file.getFullPathName(), nullptr);
        }
        for (auto child : v)
            makeSourcesAbsolute (child);
    };
    makeSourcesAbsolute (state);

    auto xml = state.createXml();
    const auto target = folder.getChildFile (editFileName);
    const auto temp = folder.getChildFile (juce::String (editFileName) + ".tmp");

    if (xml == nullptr || ! xml->writeTo (temp) || ! temp.moveFileTo (target))
    {
        temp.deleteFile();
        return Result::fail ("Could not write " + toUtf8 (target));
    }
    return Result::ok();
}

Result EditSession::loadContent (const std::filesystem::path& folderPath)
{
    const auto folder = fileFromUtf8 (project::ProjectFile::pathToUtf8 (folderPath));
    const auto editFile = folder.getChildFile (editFileName);

    juce::ValueTree state;
    if (editFile.existsAsFile())
    {
        auto xml = juce::parseXML (editFile);
        state = xml != nullptr ? juce::ValueTree::fromXml (*xml) : juce::ValueTree();

        if (! state.hasType (te::IDs::EDIT))
            return Result::fail ("The project's track data (" + std::string (editFileName) + ") is damaged and could not be read");
    }
    else
    {
        state = te::loadEditFromFile (engine, {}, te::ProjectItemID::createNewID (0));   // version 1 project: no tracks yet
    }

    if (edit != nullptr)
        edit->getTransport().stop (false, true);

    // The resolver of the new Edit must already see the new folder while it loads.
    const auto oldFolder = *projectFolder;
    *projectFolder = folder;

    auto loaded = makeEdit (state);
    if (loaded == nullptr)
    {
        *projectFolder = oldFolder;
        return Result::fail ("Could not load the project's tracks");
    }

    edit = std::move (loaded);
    return Result::ok();
}

std::vector<std::string> EditSession::getMissingAudioFiles() const
{
    std::vector<std::string> missing;
    for (auto* track : te::getAudioTracks (*edit))
        for (auto* clip : track->getClips())
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip))
                if (const auto f = wave->getSourceFileReference().getFile(); ! f.existsAsFile())
                    missing.push_back (f == juce::File() ? wave->getSourceFileReference().source.get().toStdString() : toUtf8 (f));
    return missing;
}

void EditSession::clearEngineUndoHistory()
{
    edit->getUndoManager().clearUndoHistory();
}

//==============================================================================
void EditSession::play()
{
    auto& transport = edit->getTransport();
    transport.ensureContextAllocated();
    transport.play (false);
}

void EditSession::stop()
{
    edit->getTransport().stop (false, false);
}

bool EditSession::isPlaying() const                 { return edit->getTransport().isPlaying(); }
double EditSession::getPositionSeconds() const      { return edit->getTransport().getPosition().inSeconds(); }

void EditSession::setPositionSeconds (double seconds)
{
    edit->getTransport().setPosition (te::TimePosition::fromSeconds (std::max (0.0, seconds)));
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
    const auto end = getContentEndSeconds();
    if (! isPlaying() || end <= 0.0 || getPositionSeconds() < end)
        return false;

    stop();
    return true;
}

//==============================================================================
void EditSession::applySettings (const project::ProjectSettings& settings)
{
    auto& tempos = edit->tempoSequence;

    if (auto* tempo = tempos.getTempo (0); tempo != nullptr && ! juce::exactlyEqual (tempo->getBpm(), settings.tempoBpm))
        tempo->setBpm (settings.tempoBpm);

    if (auto* sig = tempos.getTimeSig (0); sig != nullptr
         && (sig->numerator.get() != settings.timeSignature.numerator
             || sig->denominator.get() != settings.timeSignature.denominator))
    {
        sig->numerator = settings.timeSignature.numerator;
        sig->denominator = settings.timeSignature.denominator;
    }

    clearEngineUndoHistory();
}

double EditSession::getTempoBpm() const
{
    auto* tempo = edit->tempoSequence.getTempo (0);
    return tempo != nullptr ? tempo->getBpm() : 0.0;
}

project::TimeSignature EditSession::getTimeSignature() const
{
    auto* sig = edit->tempoSequence.getTimeSig (0);
    return sig != nullptr ? project::TimeSignature { sig->numerator.get(), sig->denominator.get() }
                          : project::TimeSignature {};
}

//==============================================================================
Result EditSession::checkAudioFile (const juce::File& file) const
{
    if (! file.existsAsFile())
        return Result::fail ("File not found: " + toUtf8 (file));

    te::AudioFile audioFile (engine, file);

    if (! audioFile.isValid() || audioFile.getLength() <= 0.0)
        return Result::fail ("Not a supported audio file: " + file.getFileName().toStdString());

    return Result::ok();
}

Result EditSession::insertAudioClip (const juce::File& file, double startSeconds, ClipId& newClipId)
{
    if (auto r = checkAudioFile (file); r.failed())
        return r;

    if (! std::isfinite (startSeconds) || startSeconds < 0.0)
        return Result::fail ("Clip start must be zero or later");

    const auto length = te::AudioFile (engine, file).getLength();
    auto track = edit->insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getTopLevelTracks (*edit).getLast()), nullptr);

    if (track == nullptr)
        return Result::fail ("Could not create an audio track");

    const auto start = te::TimePosition::fromSeconds (startSeconds);
    auto clip = track->insertWaveClip (file.getFileNameWithoutExtension(), file,
                                       { { start, start + te::TimeDuration::fromSeconds (length) }, {} },
                                       false);
    if (clip == nullptr)
    {
        edit->deleteTrack (track.get());
        clearEngineUndoHistory();
        return Result::fail ("Could not add " + file.getFileName().toStdString() + " to the project");
    }

    newClipId = clip->itemID.getRawID();
    clearEngineUndoHistory();
    return Result::ok();
}

bool EditSession::removeAudioClip (ClipId clipId)
{
    if (clipId == 0)
        return false;

    auto* clip = te::findClipForID (*edit, te::EditItemID::fromRawID (clipId));
    if (clip == nullptr)
        return false;

    auto* track = clip->getClipTrack();
    clip->removeFromParent();

    if (track != nullptr && track->getClips().isEmpty())
        edit->deleteTrack (track);

    clearEngineUndoHistory();
    return true;
}

std::vector<AudioClipInfo> EditSession::getAudioClips() const
{
    std::vector<AudioClipInfo> result;
    const auto tracks = te::getAudioTracks (*edit);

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
                                    pos.getLength().inSeconds() });
            }
        }
    }
    return result;
}

int EditSession::getNumAudioTracks() const
{
    return te::getAudioTracks (*edit).size();
}

double EditSession::getContentEndSeconds() const
{
    double end = 0.0;
    for (const auto& c : getAudioClips())
        end = std::max (end, c.startSeconds + c.lengthSeconds);
    return end;
}

float EditSession::measureOutputPeak (double startSeconds, double endSeconds)
{
    if (! (endSeconds > startSeconds))
        return 0.0f;

    juce::BigInteger allTracks;
    allTracks.setRange (0, te::getAllTracks (*edit).size(), true);

    const auto stats = te::Renderer::measureStatistics ("AURORA peak", *edit,
                                                        { te::TimePosition::fromSeconds (std::max (0.0, startSeconds)),
                                                          te::TimePosition::fromSeconds (endSeconds) },
                                                        allTracks, 512, 44100.0);
    return stats.peak;
}

} // namespace aurora::engine
