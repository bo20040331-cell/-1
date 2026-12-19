// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/EditSession.h"

#include "EngineHostImpl.h"
#include "SafeFileReplace.h"

#include "aurora/project/ProjectFile.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <tracktion_engine/tracktion_engine.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <tuple>

namespace aurora::engine
{

namespace te = tracktion;
using core::Result;

const char* instrumentPresetName (InstrumentPreset preset) noexcept
{
    switch (preset)
    {
        case InstrumentPreset::piano:        return "Piano";
        case InstrumentPreset::electricPiano: return "Electric Piano";
        case InstrumentPreset::bass:          return "Bass";
        case InstrumentPreset::pad:           return "Pad";
        case InstrumentPreset::lead:          return "Lead";
        case InstrumentPreset::pluck:         return "Pluck";
        case InstrumentPreset::drumKit:       return "Drum Kit";
    }
    return "Piano";
}

std::string_view instrumentPresetId (InstrumentPreset preset) noexcept
{
    switch (preset)
    {
        case InstrumentPreset::piano:        return "piano";
        case InstrumentPreset::electricPiano: return "electric_piano";
        case InstrumentPreset::bass:          return "bass";
        case InstrumentPreset::pad:           return "pad";
        case InstrumentPreset::lead:          return "lead";
        case InstrumentPreset::pluck:         return "pluck";
        case InstrumentPreset::drumKit:       return "drum_kit";
    }
    return {};
}

std::optional<InstrumentPreset> parseInstrumentPreset (std::string_view name)
{
    std::string lowered (name);
    std::transform (lowered.begin(), lowered.end(), lowered.begin(), [] (unsigned char c)
    {
        return static_cast<char> (c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    });

    for (const auto preset : { InstrumentPreset::piano, InstrumentPreset::electricPiano, InstrumentPreset::bass,
                               InstrumentPreset::pad, InstrumentPreset::lead, InstrumentPreset::pluck,
                               InstrumentPreset::drumKit })
    {
        if (lowered == instrumentPresetId (preset))
            return preset;
        auto displayName = std::string (instrumentPresetName (preset));
        std::transform (displayName.begin(), displayName.end(), displayName.begin(), [] (unsigned char c)
        {
            return static_cast<char> (c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        });
        if (lowered == displayName)
            return preset;
    }

    if (lowered == "electric piano" || lowered == "epiano" || lowered == "e-piano")
        return InstrumentPreset::electricPiano;
    if (lowered == "drum kit" || lowered == "drums" || lowered == "drum")
        return InstrumentPreset::drumKit;
    return std::nullopt;
}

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
    TrackId outputTrack = 0;     ///< M4e: a track's bus (0 = master), put back by restoreTrack
    juce::ValueTree state;     ///< copy of the TRACK or AUDIOCLIP state, id included
    bool isTrack = false;
    bool isEffect = false;     ///< state is a PLUGIN (an effect on track trackId)
    int trackIndex = 0;        ///< track: its position among the audio tracks; effect: its position in the chain
    te::EditItemID trackId;    ///< clip: the track it was on

    // A clipboard snapshot also keeps the editable source data needed to make
    // a new clip after the original has been removed (Cut).
    bool isMidiClip = false;
    std::string clipName, sourceFileUtf8;
    double clipStartSeconds = 0.0, clipLengthSeconds = 0.0, clipOffsetSeconds = 0.0, sourceLengthSeconds = 0.0;
    double midiLengthBeats = 0.0;
    std::vector<MidiNoteInfo> midiNotes;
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
    MetronomeSettings metronome;
    bool countInActive = false;

    /** Meter clients, one per track's level meter plugin and one for the
        master, registered while the measurer exists (weak references: a
        deleted track takes its measurer with it). */
    struct Meter
    {
        te::LevelMeasurer::Client client;
        juce::WeakReference<te::LevelMeasurer> measurer;
    };
    std::map<juce::uint64, std::unique_ptr<Meter>> meters;   ///< key: track id, 0 = master

    void removeMeters()
    {
        for (auto& [id, m] : meters)
            if (auto* lm = m->measurer.get())
                lm->removeClient (m->client);
        meters.clear();
    }

    void applyMetronomeSettings()
    {
        edit->clickTrackEnabled = metronome.enabled;
        edit->clickTrackEmphasiseBars = true;
        edit->clickTrackRecordingOnly = metronome.recordingOnly;
        edit->clickTrackGain = std::pow (10.0f, metronome.gainDb / 20.0f);
    }

    /** The note being previewed (startNotePreview), to stop it again. */
    te::EditItemID previewTrackId;
    int previewPitch = -1;

    /** Live MIDI input (setLiveMidiInput) and the track it plays (setLiveMidiTrack). */
    juce::String liveInputId;
    te::EditItemID liveTrackId;

    void clearEngineUndoHistory()   { edit->getUndoManager().clearUndoHistory(); }

    /** Routes the live MIDI input to the live track, and no MIDI input anywhere
        else. Tracktion keeps the routing in the Edit state (INPUTDEVICES), which
        saveContent leaves out. Not undoable: no UndoManager is passed. */
    void applyLiveMidiRouting (bool rebuildGraph = false);
};

namespace
{
    const juce::Identifier instrumentPresetProperty ("auroraInstrumentPreset");
    /** Which devices feed which tracks is a setting of this computer, not of
        the project: drop it from a state that is saved or loaded. */
    void removeInputRouting (juce::ValueTree& editState)
    {
        if (auto devices = editState.getChildWithName (te::IDs::INPUTDEVICES); devices.isValid())
            devices.removeAllChildren (nullptr);
    }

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

    const juce::Identifier samplerSourceProperty ("source");

    /** Visits media source properties under a Tracktion Sampler plug-in state. */
    void forEachSamplerSource (juce::ValueTree tree, bool insideSampler,
                               const std::function<void (juce::ValueTree&, const juce::Identifier&)>& fn)
    {
        const juce::Identifier pluginTypeProperty ("type");
        insideSampler = insideSampler || (tree.hasType (te::IDs::PLUGIN)
            && tree.getProperty (pluginTypeProperty).toString() == te::SamplerPlugin::xmlTypeName);
        if (insideSampler && tree.hasProperty (samplerSourceProperty))
            fn (tree, samplerSourceProperty);

        for (auto child : tree)
            forEachSamplerSource (child, insideSampler, fn);
    }

    void forEachSamplerSource (juce::ValueTree tree,
                               const std::function<void (juce::ValueTree&, const juce::Identifier&)>& fn)
    {
        forEachSamplerSource (tree, false, fn);
    }

    struct BuiltInDrumSample
    {
        int midiNote = 0;
        const char* name = "";
        double seconds = 0.0;
        juce::File file;
    };

    constexpr double builtinDrumSampleRate = 44100.0;
    const std::array<std::tuple<int, const char*, double>, 5> builtinDrumNotes {
        std::tuple { 36, "Kick 36", 0.62 },
        std::tuple { 38, "Snare 38", 0.30 },
        std::tuple { 42, "Closed Hat 42", 0.10 },
        std::tuple { 46, "Open Hat 46", 0.48 },
        std::tuple { 49, "Crash 49", 0.82 }
    };

    float nextNoise (std::uint32_t& state)
    {
        state = state * 1664525u + 1013904223u;
        return (static_cast<float> ((state >> 8) & 0x00ffffffu) / 8388607.5f) - 1.0f;
    }

    void renderDrumSample (int midiNote, juce::AudioBuffer<float>& audio)
    {
        double phase = 0.0;
        float previousNoise = 0.0f;
        std::uint32_t randomState = 0x6175726fu ^ static_cast<std::uint32_t> (midiNote * 7919);
        const auto count = audio.getNumSamples();

        for (int i = 0; i < count; ++i)
        {
            const auto time = static_cast<double> (i) / builtinDrumSampleRate;
            const auto noise = nextNoise (randomState);
            float value = 0.0f;

            if (midiNote == 36) // Kick: fast downward pitch sweep with a short click.
            {
                phase += juce::MathConstants<double>::twoPi * (42.0 + 132.0 * std::exp (-time * 23.0)) / builtinDrumSampleRate;
                value = static_cast<float> (std::sin (phase) * std::exp (-time * 8.0))
                      + (time < 0.012 ? noise * static_cast<float> (0.10 * std::exp (-time * 240.0)) : 0.0f);
            }
            else if (midiNote == 38) // Snare: broadband rattle plus a low body tone.
            {
                phase += juce::MathConstants<double>::twoPi * 184.0 / builtinDrumSampleRate;
                value = noise * static_cast<float> (0.70 * std::exp (-time * 16.0))
                      + static_cast<float> (0.28 * std::sin (phase) * std::exp (-time * 13.0));
            }
            else // Hats and crash: bright, differentiated high-passed noise decays.
            {
                const auto brightness = midiNote == 49 ? 0.86f : 0.68f;
                const auto decay = midiNote == 42 ? 46.0 : midiNote == 46 ? 8.5 : 4.4;
                const auto metallic = noise - previousNoise;
                value = (noise * (1.0f - brightness) + metallic * brightness)
                      * static_cast<float> (std::exp (-time * decay));
            }

            previousNoise = noise;
            audio.setSample (0, i, value);
        }

        const auto peak = audio.getMagnitude (0, 0, count);
        if (peak > 0.0f)
            audio.applyGain (0, 0, count, 0.86f / peak);
    }

    Result makeBuiltinDrumSamples (std::vector<BuiltInDrumSample>& samples)
    {
        samples.clear();
        auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("AURORA").getChildFile ("BuiltInDrums-v1");
        if (! folder.createDirectory())
            return Result::fail ("Could not create the built-in drum sample folder");

        for (const auto& [note, name, seconds] : builtinDrumNotes)
        {
            const auto file = folder.getChildFile (juce::String (note) + ".wav");
            const auto numSamples = juce::roundToInt (seconds * builtinDrumSampleRate);

            if (! file.existsAsFile() || file.getSize() <= 44)
            {
                juce::AudioBuffer<float> audio (1, numSamples);
                renderDrumSample (note, audio);

                juce::WavAudioFormat wav;
                auto stream = file.createOutputStream();
                if (stream == nullptr)
                    return Result::fail ("Could not write a built-in drum sample");

                std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), builtinDrumSampleRate,
                                                                                       1, 16, {}, 0));
                if (writer == nullptr)
                    return Result::fail ("Could not create a built-in drum sample writer");
                stream.release();
                if (! writer->writeFromAudioSampleBuffer (audio, 0, numSamples))
                {
                    writer.reset();
                    file.deleteFile();
                    return Result::fail ("Could not finish a built-in drum sample");
                }
            }

            samples.push_back ({ note, name, seconds, file });
        }
        return Result::ok();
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

        forEachSamplerSource (state, [&session] (juce::ValueTree& sound, const juce::Identifier& property)
        {
            const auto path = sound.getProperty (property).toString();
            if (! juce::File::isAbsolutePath (path))
                return;
            const auto source = juce::File (path);
            if (const auto resolved = session.resolveImportFile (source); resolved != source)
                sound.setProperty (property, resolved.getFullPathName(), nullptr);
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

/** Preferences are application state. Keep them out of project and autosave
    copies; applySettings() restores the project's cycle on load. */
void stripApplicationPreferences (juce::ValueTree& state)
{
    auto click = state.getChildWithName (te::IDs::CLICKTRACK);
    if (click.isValid())
        for (const auto id : { te::IDs::active, te::IDs::level, te::IDs::emphasiseBars, te::IDs::onlyRecording })
            click.removeProperty (id, nullptr);

    auto transport = state.getChildWithName (te::IDs::TRANSPORT);
    if (transport.isValid())
        for (const auto id : { te::IDs::looping, te::IDs::loopPoint1, te::IDs::loopPoint2 })
            transport.removeProperty (id, nullptr);
}
}

//==============================================================================
EditSession::EditSession (EngineHost& h)
    : host (h), impl (std::make_unique<Impl> (EngineHostAccess::getEngine (h)))
{
    impl->edit = makeEdit (impl->engine, createEmptyState (impl->engine), impl->recordingFolder);
    impl->applyMetronomeSettings();
}

EditSession::~EditSession()
{
    impl->removeMeters();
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
    impl->removeMeters();
    impl->edit.reset();
    impl->savedCopies.clear();
    impl->liveTrackId = {};
    impl->edit = makeEdit (impl->engine, createEmptyState (impl->engine), impl->recordingFolder);
    impl->edit->setClickTrackRange ({});
    impl->applyMetronomeSettings();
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
    removeInputRouting (state);   // live MIDI / recording routing is not part of the project
    stripApplicationPreferences (state);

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

    forEachSamplerSource (state, [&] (juce::ValueTree& sound, const juce::Identifier& property)
    {
        if (failure.isNotEmpty())
            return;

        const auto path = sound.getProperty (property).toString();
        if (path.isEmpty() || ! juce::File::isAbsolutePath (path))
            return;

        const auto source = resolveImportFile (juce::File (path));
        if (! source.existsAsFile())
        {
            failure = "Could not find the built-in drum sample " + source.getFullPathName();
            return;
        }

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

        sound.setProperty (property, relativePath (inProject, folder), nullptr);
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
    removeInputRouting (state);   // live MIDI / recording routing is not part of the project
    stripApplicationPreferences (state);

    useSavedCopiesIn (*this, state);

    const auto target = folder.getChildFile (editFileName);
    if (! writeStateAtomically (state, target))
        return Result::fail ("Could not write " + toUtf8 (target));

    return Result::ok();
}

namespace
{
    /** Tracktion rebuilds a parameter's automation stream on a timer after its
        curve changes (or its track/effect is loaded or put back). Doing it at
        once means playback and offline renders use the curve immediately,
        also without a running message loop (tests, smoke test). */
    void refreshAutomationStreams (te::Edit& edit)
    {
        for (auto* track : te::getAudioTracks (edit))
            for (auto* plugin : track->pluginList)
                for (auto* param : plugin->getAutomatableParameters())
                    if (param->getCurve().getNumPoints() > 0)
                        param->updateStream();
    }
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

        forEachSamplerSource (state, [&folder] (juce::ValueTree& sound, const juce::Identifier& property)
        {
            const auto source = sound.getProperty (property).toString();
            if (source.isNotEmpty() && ! juce::File::isAbsolutePath (source))
                sound.setProperty (property, folder.getChildFile (source).getFullPathName(), nullptr);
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

    removeInputRouting (state);
    stripApplicationPreferences (state);
    auto loaded = makeEdit (impl->engine, state, impl->recordingFolder);
    if (loaded == nullptr)
        return Result::fail ("Could not load the project's tracks");

    // Only now, with the new Edit ready, stop and replace the old one.
    (void) stopRecording();
    impl->edit->getTransport().stop (false, true);
    impl->removeMeters();
    impl->edit = std::move (loaded);
    impl->savedCopies.clear();
    impl->liveTrackId = {};
    impl->edit->setClickTrackRange ({});
    impl->applyMetronomeSettings();
    refreshAutomationStreams (*impl->edit);
    return Result::ok();
}

std::vector<std::string> EditSession::getMissingAudioFiles() const
{
    std::vector<std::string> missing;
    for (auto* track : te::getAudioTracks (*impl->edit))
    {
        for (auto* clip : track->getClips())
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip))
                if (const auto f = wave->getSourceFileReference().getFile(); ! f.existsAsFile())
                    missing.push_back (f == juce::File() ? wave->getSourceFileReference().source.get().toStdString() : toUtf8 (f));
        for (auto* sampler : track->pluginList.getPluginsOfType<te::SamplerPlugin>())
            for (int i = 0; i < sampler->getNumSounds(); ++i)
                if (const auto f = sampler->getSoundFile (i).getFile(); ! f.existsAsFile())
                    missing.push_back (f == juce::File() ? sampler->getSoundMedia (i).toStdString() : toUtf8 (f));
    }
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
bool EditSession::isLooping() const                  { return impl->edit->getTransport().looping; }

void EditSession::setLoopingForPlayback (bool enabled)
{
    impl->edit->getTransport().looping = enabled;
}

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

    // The tempo map: the start tempo, then a step to each change. Rebuilt only
    // when it differs, keeping every clip and automation point on its beat
    // (Tracktion's remapper), as a tempo change in any DAW keeps clips on their bars.
    // Tracktion plays 20-300 BPM; faster project tempos play at 300 (as before M3g).
    auto playable = [] (double bpm) { return juce::jlimit (te::TempoSetting::minBPM, te::TempoSetting::maxBPM, bpm); };
    std::vector<project::TempoChange> wanted { { 0.0, playable (settings.tempoBpm) } };
    const auto quarterNotesPerBeatUnit = project::quarterNotesPerDenominatorBeat (settings.timeSignature.denominator);
    for (const auto& c : settings.tempoChanges)
        wanted.push_back ({ c.beat * quarterNotesPerBeatUnit, playable (c.bpm) });

    bool same = tempos.getNumTempos() == (int) wanted.size();
    for (int i = 0; same && i < tempos.getNumTempos(); ++i)
    {
        auto* t = tempos.getTempo (i);
        same = juce::exactlyEqual (t->getStartBeat().inBeats(), wanted[(size_t) i].beat)
            && juce::exactlyEqual (t->getBpm(), wanted[(size_t) i].bpm)
            && (i == tempos.getNumTempos() - 1 || juce::exactlyEqual (t->getCurve(), 1.0f));   // 1 = step to the next
    }

    if (! same)
    {
        te::EditTimecodeRemapperSnapshot remapper;
        remapper.savePreChangeState (*impl->edit);

        // Tracktion's remapper moves only curves marked remapOnTempoChange,
        // which track and effect parameters are not by default; so the
        // automation points (M4c) are kept on their beats here, like the clips.
        struct CurveBeats { te::AutomatableParameter::Ptr param; std::vector<te::BeatPosition> beats; };
        std::vector<CurveBeats> curves;
        for (auto* item : te::getAllAutomatableEditItems (*impl->edit))
            if (item != nullptr)
                for (auto* param : item->getAutomatableParameters())
                    if (auto& curve = param->getCurve(); curve.getNumPoints() > 0)
                    {
                        CurveBeats entry { param, {} };
                        for (int p = 0; p < curve.getNumPoints(); ++p)
                            entry.beats.push_back (tempos.toBeats (curve.getPoint (p).time));
                        curves.push_back (std::move (entry));
                    }

        for (int i = tempos.getNumTempos(); --i >= 1;)
            tempos.removeTempo (i, false);
        tempos.getTempo (0)->set (te::BeatPosition(), wanted[0].bpm, 1.0f, false);
        for (size_t i = 1; i < wanted.size(); ++i)
            tempos.insertTempo (te::BeatPosition::fromBeats (wanted[i].beat), wanted[i].bpm, 1.0f);

        remapper.remapEdit (*impl->edit);

        {
            const te::ParameterChangeHandler::Disabler disabler (impl->edit->getParameterChangeHandler());
            for (auto& c : curves)
            {
                auto& curve = c.param->getCurve();
                for (int p = std::min (curve.getNumPoints(), (int) c.beats.size()); --p >= 0;)   // last first, as Tracktion does
                    curve.setPointTime (p, tempos.toTime (c.beats[(size_t) p]));
            }
        }
        refreshAutomationStreams (*impl->edit);
    }

    if (auto* sig = tempos.getTimeSig (0); sig != nullptr
         && (sig->numerator.get() != settings.timeSignature.numerator
             || sig->denominator.get() != settings.timeSignature.denominator))
    {
        sig->numerator = settings.timeSignature.numerator;
        sig->denominator = settings.timeSignature.denominator;
    }

    auto& transport = impl->edit->getTransport();
    if (settings.loopRange)
    {
        const auto start = beatsToSeconds (settings.loopRange->startBeat);
        const auto end = beatsToSeconds (settings.loopRange->endBeat);
        transport.setLoopRange ({ te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (end) });
        transport.looping = settings.loopEnabled;
    }
    else
    {
        transport.setLoopRange ({});
        transport.looping = false;
    }

    impl->clearEngineUndoHistory();
}

Result validateMetronomeSettings (const MetronomeSettings& settings)
{
    if (! std::isfinite (settings.gainDb) || settings.gainDb < minimumMetronomeGainDb
        || settings.gainDb > maximumMetronomeGainDb)
        return Result::fail ("Metronome level must be between -13.98 and 0 dB (Tracktion click range)");

    return Result::ok();
}

Result EditSession::setMetronomeSettings (const MetronomeSettings& settings)
{
    if (auto result = validateMetronomeSettings (settings); result.failed())
        return result;

    impl->metronome = settings;
    impl->applyMetronomeSettings();
    return Result::ok();
}

MetronomeSettings EditSession::getMetronomeSettings() const
{
    return impl->metronome;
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

    /** Reuses detached plugin states held by Tracktion's PluginCache. A live
        plugin can outlast its track through the playback graph, so restoring a
        copied PLUGIN tree would leave that object bound to a different tree. */
    void useLivePluginStates (te::Edit& edit, juce::ValueTree& state)
    {
        for (int i = 0; i < state.getNumChildren(); ++i)
        {
            auto child = state.getChild (i);
            if (child.hasType (te::IDs::PLUGIN))
            {
                const auto id = te::EditItemID::fromID (child);
                if (auto live = edit.getPluginCache().getPluginFor (id);
                    live != nullptr && ! live->state.getParent().isValid())
                {
                    auto liveState = live->state;
                    liveState.copyPropertiesAndChildrenFrom (child, nullptr);
                    live->restorePluginStateFromValueTree (liveState);
                    state.removeChild (i, nullptr);
                    state.addChild (liveState, i, nullptr);
                    child = liveState;
                }
            }

            useLivePluginStates (edit, child);
        }
    }
}

namespace
{
    const juce::Identifier busProperty ("auroraBus");

    /** A bus (M4e) is an audio track marked with this property, saved in the Edit. */
    bool isBus (const te::AudioTrack& track)   { return track.state.getProperty (busProperty, false); }

    std::string instrumentNameForTrack (const te::AudioTrack& track)
    {
        if (! track.pluginList.getPluginsOfType<te::FourOscPlugin>().isEmpty())
        {
            const auto id = track.state.getProperty (instrumentPresetProperty, "piano").toString().toStdString();
            return instrumentPresetName (parseInstrumentPreset (id).value_or (InstrumentPreset::piano));
        }
        if (! track.pluginList.getPluginsOfType<te::SamplerPlugin>().isEmpty())
            return instrumentPresetName (InstrumentPreset::drumKit);
        return {};
    }
}

std::vector<AudioTrackInfo> EditSession::getAudioTracks() const
{
    std::vector<AudioTrackInfo> result;
    for (auto* t : te::getAudioTracks (*impl->edit))
    {
        auto* vol = t->getVolumePlugin();
        auto* dest = t->getOutput().getDestinationTrack();
        const bool instrument = ! t->pluginList.getPluginsOfType<te::FourOscPlugin>().isEmpty()
                             || ! t->pluginList.getPluginsOfType<te::SamplerPlugin>().isEmpty();
        result.push_back ({ t->itemID.getRawID(), t->getName().toStdString(), t->isMuted (false), t->isSolo (false),
                            instrument,
                            vol != nullptr ? vol->getVolumeDb() : 0.0f,
                            vol != nullptr ? vol->getPan() : 0.0f,
                            isBus (*t),
                            dest != nullptr ? dest->itemID.getRawID() : 0,
                            instrument ? instrumentNameForTrack (*t) : std::string() });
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
        data->outputTrack = getTrackOutput (id);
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
    const bool wasLiveTrack = impl->liveTrackId == track->itemID;
    impl->edit->deleteTrack (track);
    if (wasLiveTrack)
    {
        impl->liveTrackId = {};
        impl->applyLiveMidiRouting (true);   // the old graph still plays the deleted track
    }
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
        state = cached->state;   // Keep Tracktion's live track object and restore the full saved tree.
        state.copyPropertiesAndChildrenFrom (snapshot.data->state, nullptr);
    }
    else
    {
        state = snapshot.data->state.createCopy();
    }

    useLiveClipStates (edit, state);
    useLivePluginStates (edit, state);
    useSavedCopiesIn (*this, state);

    auto track = edit.insertTrack (insertPointForAudioTrack (edit, snapshot.data->trackIndex), state, nullptr);

    // M4e: back into its bus (Tracktion does not keep a track's destination across delete and insert).
    if (auto* audioTrack = dynamic_cast<te::AudioTrack*> (track.get()); audioTrack != nullptr && snapshot.data->outputTrack != 0)
        if (auto* bus = findAudioTrack (edit, snapshot.data->outputTrack); bus != nullptr && isBus (*bus)
             && ! bus->getOutput().feedsInto (audioTrack))
        {
            // Tracktion stores the destination as "track <number>" and only re-reads it
            // when that text changes; it may be unchanged here, so re-read it explicitly.
            audioTrack->getOutput().setOutputToTrack (bus);
            audioTrack->getOutput().updateOutput();
        }

    edit.updateMuteSoloStatuses();   // a track put back muted or soloed: Tracktion does not do this on insert
    impl->clearEngineUndoHistory();

    auto* restored = te::findTrackForID (edit, id);
    bool ok = track != nullptr && restored != nullptr && restored->state == state;

    if (auto* clipTrack = dynamic_cast<te::ClipTrack*> (restored))
        for (auto* clip : clipTrack->getClips())
            ok = ok && clip->state.getParent() == state;

    refreshAutomationStreams (edit);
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
            const auto position = clip->getPosition();
            data->clipName = clip->getName().toStdString();
            data->clipStartSeconds = position.getStart().inSeconds();
            data->clipLengthSeconds = position.getLength().inSeconds();
            data->clipOffsetSeconds = position.getOffset().inSeconds();

            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip))
            {
                data->sourceFileUtf8 = toUtf8 (wave->getSourceFileReference().getFile());
                data->sourceLengthSeconds = wave->getMaximumLength().inSeconds();
            }
            else if (auto* midi = dynamic_cast<te::MidiClip*> (clip))
            {
                data->isMidiClip = true;
                const auto beats = impl->edit->tempoSequence.toBeats (position.time);
                data->midiLengthBeats = beats.getLength().inBeats();
                for (auto* note : midi->getSequence().getNotes())
                    data->midiNotes.push_back ({ note->getNoteNumber(), note->getStartBeat().inBeats(),
                                                 note->getLengthBeats().inBeats(), note->getVelocity() });
            }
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
    if (isBus (*track))
        return Result::fail ("A bus has no clips: put the clip on a track and send that track to the bus");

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
        return ! track.pluginList.getPluginsOfType<te::FourOscPlugin>().isEmpty()
            || ! track.pluginList.getPluginsOfType<te::SamplerPlugin>().isEmpty();
    }

    te::Plugin* findInstrumentPlugin (te::AudioTrack& track)
    {
        for (auto* plugin : track.pluginList)
            if (dynamic_cast<te::FourOscPlugin*> (plugin) != nullptr
                || dynamic_cast<te::SamplerPlugin*> (plugin) != nullptr)
                return plugin;
        return nullptr;
    }

    void setAutomatableParameter (te::AutomatableParameter::Ptr parameter, float value)
    {
        if (parameter == nullptr)
            return;
        const auto range = parameter->getValueRange();
        parameter->setParameter (juce::jlimit (range.getStart(), range.getEnd(), value), juce::sendNotificationSync);
    }

    /** 4OSC's continuous values must pass through AutomatableParameter: setting
        its CachedValue alone leaves the audio processor's render state stale. */
    void applyFourOscPreset (te::FourOscPlugin& synth, InstrumentPreset preset)
    {
        struct Values { float attack, decay, sustain, release, cutoff, resonance, reverb, chorus, delay; };
        Values values {};
        bool useReverb = false, useChorus = false, useDelay = false;
        std::array<te::Oscillator::Waves, 4> waves { te::Oscillator::sine, te::Oscillator::none,
                                                   te::Oscillator::none, te::Oscillator::none };
        std::array<float, 4> oscillatorLevels { 0.0f, -100.0f, -100.0f, -100.0f };
        std::array<float, 4> oscillatorTunes {};
        std::array<float, 4> oscillatorFineTunes {};
        std::array<float, 4> oscillatorDetunes {};
        std::array<float, 4> oscillatorSpreads {};
        std::array<int, 4> oscillatorVoices { 1, 1, 1, 1 };

        const auto filterNoteForHz = [] (float hz)
        {
            return 69.0f + 12.0f * std::log2 (hz / 440.0f);
        };

        switch (preset)
        {
            case InstrumentPreset::piano:
                values = { 0.008f, 0.38f, 0.06f, 0.18f, filterNoteForHz (11500.0f), 8.0f, 0.12f, 0.00f, 0.00f };
                waves = { te::Oscillator::sine, te::Oscillator::sine, te::Oscillator::none, te::Oscillator::none };
                oscillatorLevels = { 0.0f, -18.0f, -100.0f, -100.0f };
                oscillatorTunes = { 0.0f, 19.0f, 0.0f, 0.0f };
                useReverb = true;
                break;
            case InstrumentPreset::electricPiano:
                values = { 0.004f, 0.55f, 0.30f, 0.34f, filterNoteForHz (7600.0f), 12.0f, 0.12f, 0.24f, 0.00f };
                waves = { te::Oscillator::triangle, te::Oscillator::sine, te::Oscillator::none, te::Oscillator::none };
                oscillatorLevels = { 0.0f, -12.0f, -100.0f, -100.0f };
                oscillatorTunes = { 0.0f, 12.0f, 0.0f, 0.0f };
                useReverb = true;
                useChorus = true;
                break;
            case InstrumentPreset::bass:
                values = { 0.003f, 0.24f, 0.72f, 0.08f, filterNoteForHz (920.0f), 20.0f, 0.00f, 0.00f, 0.00f };
                waves = { te::Oscillator::square, te::Oscillator::sine, te::Oscillator::none, te::Oscillator::none };
                oscillatorLevels = { -2.0f, -10.0f, -100.0f, -100.0f };
                oscillatorTunes = { 0.0f, -12.0f, 0.0f, 0.0f };
                break;
            case InstrumentPreset::pad:
                values = { 0.62f, 0.70f, 0.82f, 1.60f, filterNoteForHz (4200.0f), 12.0f, 0.34f, 0.36f, 0.00f };
                waves = { te::Oscillator::saw, te::Oscillator::saw, te::Oscillator::triangle, te::Oscillator::none };
                oscillatorLevels = { -2.0f, -4.0f, -16.0f, -100.0f };
                oscillatorFineTunes = { 0.0f, 7.0f, 0.0f, 0.0f };
                oscillatorVoices = { 3, 3, 1, 1 };
                oscillatorDetunes = { 0.08f, 0.08f, 0.0f, 0.0f };
                oscillatorSpreads = { 45.0f, -45.0f, 0.0f, 0.0f };
                useReverb = true;
                useChorus = true;
                break;
            case InstrumentPreset::lead:
                values = { 0.003f, 0.16f, 0.78f, 0.12f, filterNoteForHz (12500.0f), 16.0f, 0.08f, 0.00f, 0.16f };
                waves = { te::Oscillator::saw, te::Oscillator::square, te::Oscillator::none, te::Oscillator::none };
                oscillatorLevels = { -1.0f, -10.0f, -100.0f, -100.0f };
                oscillatorTunes = { 0.0f, 12.0f, 0.0f, 0.0f };
                useReverb = true;
                useDelay = true;
                break;
            case InstrumentPreset::pluck:
                values = { 0.001f, 0.18f, 0.025f, 0.10f, filterNoteForHz (6100.0f), 8.0f, 0.06f, 0.00f, 0.00f };
                waves = { te::Oscillator::triangle, te::Oscillator::sine, te::Oscillator::none, te::Oscillator::none };
                oscillatorLevels = { 0.0f, -16.0f, -100.0f, -100.0f };
                oscillatorTunes = { 0.0f, 19.0f, 0.0f, 0.0f };
                useReverb = true;
                break;
            case InstrumentPreset::drumKit:       return;
        }

        for (int i = 0; i < synth.oscParams.size(); ++i)
        {
            auto& oscillator = *synth.oscParams.getUnchecked (i);
            oscillator.waveShapeValue = static_cast<int> (waves[(std::size_t) i]);
            oscillator.voicesValue = oscillatorVoices[(std::size_t) i];
            setAutomatableParameter (oscillator.tune, oscillatorTunes[(std::size_t) i]);
            setAutomatableParameter (oscillator.fineTune, oscillatorFineTunes[(std::size_t) i]);
            setAutomatableParameter (oscillator.level, oscillatorLevels[(std::size_t) i]);
            setAutomatableParameter (oscillator.detune, oscillatorDetunes[(std::size_t) i]);
            setAutomatableParameter (oscillator.spread, oscillatorSpreads[(std::size_t) i]);
        }

        setAutomatableParameter (synth.ampAttack, values.attack);
        setAutomatableParameter (synth.ampDecay, values.decay);
        setAutomatableParameter (synth.ampSustain, values.sustain);
        setAutomatableParameter (synth.ampRelease, values.release);
        setAutomatableParameter (synth.filterFreq, values.cutoff);
        setAutomatableParameter (synth.filterResonance, values.resonance);
        synth.filterTypeValue = 1;   // Tracktion 4OSC: 0 = Off, 1 = low-pass.
        synth.filterSlopeValue = 12;
        setAutomatableParameter (synth.reverbMix, values.reverb);
        setAutomatableParameter (synth.chorusMix, values.chorus);
        setAutomatableParameter (synth.delayMix, values.delay);
        synth.reverbOnValue = useReverb;
        synth.chorusOnValue = useChorus;
        synth.delayOnValue = useDelay;
        synth.flushPluginStateToValueTree();
    }

    Result prepareSampler (te::Edit& edit, te::Plugin::Ptr& plugin)
    {
        std::vector<BuiltInDrumSample> samples;
        if (auto r = makeBuiltinDrumSamples (samples); r.failed())
            return r;

        plugin = edit.getPluginCache().createNewPlugin (te::SamplerPlugin::xmlTypeName, {});
        auto* sampler = dynamic_cast<te::SamplerPlugin*> (plugin.get());
        if (sampler == nullptr)
            return Result::fail ("Could not create the built-in Drum Kit sampler");

        for (const auto& sample : samples)
        {
            const auto error = sampler->addSound (sample.file.getFullPathName(), sample.name, 0.0, sample.seconds, 0.0f);
            if (error.isNotEmpty())
                return Result::fail ("Could not add a built-in drum sound: " + error.toStdString());

            const auto soundIndex = sampler->getNumSounds() - 1;
            sampler->setSoundParams (soundIndex, sample.midiNote, sample.midiNote, sample.midiNote);
            sampler->setSoundOpenEnded (soundIndex, true);  // drum hits ring out after MIDI note-off
        }
        sampler->flushPendingUpdates();
        return Result::ok();
    }

    bool isValidTime (double t)    { return std::isfinite (t) && t >= 0.0; }
}

Result EditSession::checkCanDuplicateClip (const EditItemSnapshot& snapshot, TrackId targetTrack) const
{
    if (isRecording())
        return Result::fail ("Stop recording first");
    if (snapshot.isEmpty() || snapshot.data->isTrack || snapshot.data->isEffect
         || snapshot.data->clipName.empty())
        return Result::fail ("The clip is no longer available to copy");

    auto* track = findAudioTrack (*impl->edit, targetTrack);
    if (track == nullptr || te::EditItemID::fromRawID (targetTrack) == impl->recordTrackId)
        return Result::fail ("The target track no longer exists");
    if (isBus (*track))
        return Result::fail ("A bus cannot contain clips");
    if (snapshot.data->isMidiClip != hasSynth (*track))
        return Result::fail (snapshot.data->isMidiClip ? "A MIDI clip can only go onto an instrument track"
                                                       : "An audio clip can only go onto an audio track");
    if (track->getClips().size() >= impl->engine.getEngineBehaviour().getEditLimits().maxClipsInTrack)
        return Result::fail ("The target track is full");

    if (snapshot.data->isMidiClip)
    {
        if (! std::isfinite (snapshot.data->midiLengthBeats) || snapshot.data->midiLengthBeats < minMidiClipBeats)
            return Result::fail ("The MIDI clip is invalid");
        for (const auto& note : snapshot.data->midiNotes)
            if (auto r = checkMidiNote (note); r.failed())
                return r;
        return Result::ok();
    }

    const auto source = resolveImportFile (fileFromUtf8 (snapshot.data->sourceFileUtf8));
    if (auto r = checkAudioFile (source); r.failed())
        return r;
    if (! std::isfinite (snapshot.data->clipOffsetSeconds) || snapshot.data->clipOffsetSeconds < 0.0
         || ! std::isfinite (snapshot.data->clipLengthSeconds) || snapshot.data->clipLengthSeconds < minClipSeconds
         || snapshot.data->clipOffsetSeconds + snapshot.data->clipLengthSeconds > snapshot.data->sourceLengthSeconds + 1.0e-6)
        return Result::fail ("The audio clip's source range is invalid");
    return Result::ok();
}

Result EditSession::duplicateClip (const EditItemSnapshot& snapshot, TrackId targetTrack, double startSeconds,
                                  ClipId& newClipId)
{
    if (! isValidTime (startSeconds))
        return Result::fail ("Clip start must be zero or later");
    if (auto r = checkCanDuplicateClip (snapshot, targetTrack); r.failed())
        return r;

    const auto& data = *snapshot.data;
    if (data.isMidiClip)
    {
        const auto startBeat = secondsToBeats (startSeconds);
        if (auto r = insertMidiClip (targetTrack, startBeat, data.midiLengthBeats, newClipId, data.clipName); r.failed())
            return r;

        if (auto* clip = dynamic_cast<te::MidiClip*> (te::findClipForID (*impl->edit, te::EditItemID::fromRawID (newClipId))))
        {
            auto position = clip->getPosition();
            clip->setPosition ({ position.time, te::TimeDuration::fromSeconds (data.clipOffsetSeconds) });
        }

        if (auto r = setMidiNotes (newClipId, data.midiNotes); r.failed())
        {
            removeClip (newClipId);
            newClipId = 0;
            return r;
        }
        return Result::ok();
    }

    const auto source = resolveImportFile (fileFromUtf8 (data.sourceFileUtf8));
    if (auto r = insertAudioClipOnTrack (source, targetTrack, startSeconds, newClipId); r.failed())
        return r;

    if (auto* clip = dynamic_cast<te::WaveAudioClip*> (te::findClipForID (*impl->edit, te::EditItemID::fromRawID (newClipId))))
    {
        const auto start = te::TimePosition::fromSeconds (startSeconds);
        clip->setName (juce::String::fromUTF8 (data.clipName.c_str()));
        clip->setPosition ({ { start, start + te::TimeDuration::fromSeconds (data.clipLengthSeconds) },
                             te::TimeDuration::fromSeconds (data.clipOffsetSeconds) });
        impl->clearEngineUndoHistory();
        return Result::ok();
    }

    removeClip (newClipId);
    newClipId = 0;
    return Result::fail ("Could not create the copied audio clip");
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

    if (isBus (*track))
        return Result::fail ("A bus has no clips: put the clip on a track and send that track to the bus");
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
    if (snapshot.isEmpty() || snapshot.data->isTrack || snapshot.data->isEffect)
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

Result EditSession::insertInstrumentTrack (int index, TrackId& newTrackId, const std::string& name)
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
    {
        track->pluginList.insertPlugin (synth, 0, nullptr);
        track->state.setProperty (instrumentPresetProperty, "piano", nullptr);
        if (auto* fourOsc = dynamic_cast<te::FourOscPlugin*> (synth.get()))
            applyFourOscPreset (*fourOsc, InstrumentPreset::piano);
    }
    impl->clearEngineUndoHistory();

    if (synth == nullptr)
    {
        edit.deleteTrack (track.get());
        impl->clearEngineUndoHistory();
        return Result::fail ("Could not create the built-in synth");
    }

    if (! name.empty())
        track->setName (juce::String::fromUTF8 (name.c_str()));

    newTrackId = track->itemID.getRawID();
    return Result::ok();
}

bool EditSession::isInstrumentTrack (TrackId id) const
{
    auto* track = findAudioTrack (*impl->edit, id);
    return track != nullptr && hasSynth (*track);
}

Result EditSession::setInstrumentPreset (TrackId id, InstrumentPreset preset)
{
    if (isRecording())
        return Result::fail ("Stop recording first");
    if (! parseInstrumentPreset (instrumentPresetId (preset)))
        return Result::fail ("Unknown built-in instrument");

    auto& edit = *impl->edit;
    auto* track = findAudioTrack (edit, id);
    if (track == nullptr || ! hasSynth (*track))
        return Result::fail ("Choose an instrument track first");

    stopNotePreview();

    auto* current = findInstrumentPlugin (*track);
    if (current == nullptr)
        return Result::fail ("The track's instrument is missing");
    te::Plugin::Ptr keepCurrentAlive (current);

    if (preset == InstrumentPreset::drumKit)
    {
        if (dynamic_cast<te::SamplerPlugin*> (current) == nullptr)
        {
            te::Plugin::Ptr samplerPlugin;
            if (auto r = prepareSampler (edit, samplerPlugin); r.failed())
                return r;

            auto* sampler = dynamic_cast<te::SamplerPlugin*> (samplerPlugin.get());
            if (sampler == nullptr)
                return Result::fail ("Could not create the built-in Drum Kit sampler");
            if (track->pluginList.insertPlugin (samplerPlugin, 0, nullptr) == nullptr)
                return Result::fail ("Could not add the built-in Drum Kit sampler");
            current->deleteFromParent();
        }
    }
    else if (auto* fourOsc = dynamic_cast<te::FourOscPlugin*> (current))
    {
        applyFourOscPreset (*fourOsc, preset);
    }
    else
    {
        auto synth = edit.getPluginCache().createNewPlugin (te::FourOscPlugin::xmlTypeName, {});
        auto* fourOsc = dynamic_cast<te::FourOscPlugin*> (synth.get());
        if (fourOsc == nullptr)
            return Result::fail ("Could not create the built-in 4OSC instrument");
        applyFourOscPreset (*fourOsc, preset);
        if (track->pluginList.insertPlugin (synth, 0, nullptr) == nullptr)
            return Result::fail ("Could not add the built-in 4OSC instrument");
        current->deleteFromParent();
    }

    const auto idText = instrumentPresetId (preset);
    track->state.setProperty (instrumentPresetProperty,
                              juce::String::fromUTF8 (idText.data(), (int) idText.size()), nullptr);
    edit.flushState();
    impl->clearEngineUndoHistory();
    return Result::ok();
}

//==============================================================================
// Buses and routing (M4e)

Result EditSession::insertBusTrack (int index, TrackId& newTrackId)
{
    auto& edit = *impl->edit;
    // First unused "Bus N" name, so deleting Bus 1 and adding a bus does not give two "Bus 2".
    int number = 1;
    for (bool taken = true; taken; )
    {
        taken = false;
        for (auto* t : te::getAudioTracks (edit))
            if (isBus (*t) && t->getName() == "Bus " + juce::String (number))
            {
                taken = true;
                ++number;
                break;
            }
    }

    auto track = edit.insertNewAudioTrack (insertPointForAudioTrack (edit, index), nullptr);
    if (track == nullptr)
    {
        impl->clearEngineUndoHistory();
        return Result::fail ("Could not add a bus (too many tracks?)");
    }
    track->state.setProperty (busProperty, true, nullptr);
    track->setName ("Bus " + juce::String (number));
    impl->clearEngineUndoHistory();

    newTrackId = track->itemID.getRawID();
    return Result::ok();
}

bool EditSession::isBusTrack (TrackId id) const
{
    auto* track = findAudioTrack (*impl->edit, id);
    return track != nullptr && isBus (*track);
}

TrackId EditSession::getTrackOutput (TrackId id) const
{
    auto* track = findAudioTrack (*impl->edit, id);
    auto* dest = track != nullptr ? track->getOutput().getDestinationTrack() : nullptr;
    return dest != nullptr ? dest->itemID.getRawID() : 0;
}

Result EditSession::setTrackOutput (TrackId id, TrackId destination)
{
    auto& edit = *impl->edit;
    auto* track = findAudioTrack (edit, id);
    if (track == nullptr || te::EditItemID::fromRawID (id) == impl->recordTrackId)
        return Result::fail ("The track no longer exists");

    if (destination == 0)
    {
        track->getOutput().setOutputToDefaultDevice (false);
    }
    else
    {
        auto* bus = findAudioTrack (edit, destination);
        if (bus == nullptr || ! isBus (*bus))
            return Result::fail ("A track can only send its sound to a bus or to the master");
        if (bus == track || bus->getOutput().feedsInto (track))
            return Result::fail ("That would send the bus's sound back into itself");
        track->getOutput().setOutputToTrack (bus);
    }
    track->getOutput().updateOutput();   // see restoreTrack: the stored text may not have changed
    edit.updateMuteSoloStatuses();   // "muted because its bus is muted" depends on the routing
    impl->clearEngineUndoHistory();
    return getTrackOutput (id) == destination ? Result::ok() : Result::fail ("Could not change where the track goes");
}

std::vector<TrackId> EditSession::getTracksRoutedTo (TrackId busId) const
{
    std::vector<TrackId> result;
    for (auto* t : te::getAudioTracks (*impl->edit))
        if (auto* dest = t->getOutput().getDestinationTrack(); dest != nullptr && dest->itemID.getRawID() == busId)
            result.push_back (t->itemID.getRawID());
    return result;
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

//==============================================================================
void EditSession::Impl::applyLiveMidiRouting (bool rebuildGraph)
{
    auto& transport = edit->getTransport();
    transport.ensureContextAllocated();
    auto* context = transport.getCurrentPlaybackContext();
    if (context == nullptr)
        return;

    auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*edit, liveTrackId));
    const bool haveTrack = track != nullptr && hasSynth (*track);

    bool changed = rebuildGraph;
    for (auto* instance : context->getAllInputs())
    {
        if (! instance->owner.isMidi() || instance->owner.isTrackDevice())
            continue;

        const bool wanted = haveTrack && liveInputId.isNotEmpty() && instance->owner.getDeviceID() == liveInputId;
        for (auto target : instance->getTargets())
            if (! (wanted && target == liveTrackId))
                changed = instance->removeTarget (target, nullptr).wasOk() || changed;

        if (wanted && ! instance->getTargets().contains (liveTrackId))
            changed = instance->setTarget (liveTrackId, false, nullptr, 0).has_value() || changed;
    }

    // Tracktion rebuilds the playback graph for new routing on a timer; do it
    // now (its own path, which waits while a reallocation is inhibited), so
    // the keyboard sounds on the next audio block.
    if (changed)
        transport.editHasChanged();
}

std::vector<MidiInputInfo> EditSession::getMidiInputs() const
{
    std::vector<MidiInputInfo> inputs;
    for (auto& device : impl->engine.getDeviceManager().getMidiInDevices())
        if (device != nullptr && ! device->isTrackDevice())
            inputs.push_back ({ device->getDeviceID().toStdString(), device->getName().toStdString() });
    return inputs;
}

Result EditSession::setLiveMidiInput (const std::string& inputId)
{
    auto& dm = impl->engine.getDeviceManager();
    if (! inputId.empty())
    {
        std::shared_ptr<te::MidiInputDevice> device;
        for (auto& d : dm.getMidiInDevices())
            if (d != nullptr && ! d->isTrackDevice() && d->getDeviceID().toStdString() == inputId)
                device = d;

        if (device == nullptr)
            return Result::fail ("The MIDI input is not connected");

        device->setEnabled (true);
        device->setMonitorMode (te::InputDevice::MonitorMode::on);   // heard without arming a recording
        dm.dispatchPendingUpdates();
    }

    impl->liveInputId = juce::String::fromUTF8 (inputId.c_str());
    impl->applyLiveMidiRouting();
    return Result::ok();
}

std::string EditSession::getLiveMidiInput() const
{
    return impl->liveInputId.toStdString();
}

Result EditSession::setLiveMidiTrack (TrackId trackId)
{
    te::AudioTrack* track = nullptr;
    if (trackId != 0)
    {
        track = findAudioTrack (*impl->edit, trackId);
        if (track == nullptr || ! hasSynth (*track))
            return Result::fail ("Only an instrument track can play from a MIDI keyboard");
    }

    const auto newId = track != nullptr ? track->itemID : te::EditItemID();
    if (newId == impl->liveTrackId)
        return Result::ok();

    // Release what is held on the old track: its note-offs would go to the new one.
    if (auto* old = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*impl->edit, impl->liveTrackId)))
        for (int channel = 1; channel <= 16; ++channel)
            old->injectLiveMidiMessage (juce::MidiMessage::allNotesOff (channel), {});

    impl->liveTrackId = newId;
    impl->applyLiveMidiRouting();
    return Result::ok();
}

TrackId EditSession::getLiveMidiTrack() const
{
    return impl->liveTrackId.getRawID();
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
Result EditSession::setTrackVolumeDb (TrackId id, float db)
{
    if (! std::isfinite (db) || db < minTrackVolumeDb || db > maxTrackVolumeDb)
        return Result::fail ("Track volume must be between -60 dB and +6 dB");

    auto* track = findAudioTrack (*impl->edit, id);
    auto* vol = track != nullptr ? track->getVolumePlugin() : nullptr;
    if (vol == nullptr)
        return Result::fail ("The track no longer exists");

    vol->setVolumeDb (db);
    impl->clearEngineUndoHistory();
    return Result::ok();
}

Result EditSession::setTrackPan (TrackId id, float pan)
{
    if (! std::isfinite (pan) || pan < -1.0f || pan > 1.0f)
        return Result::fail ("Pan must be between -1 (left) and +1 (right)");

    auto* track = findAudioTrack (*impl->edit, id);
    auto* vol = track != nullptr ? track->getVolumePlugin() : nullptr;
    if (vol == nullptr)
        return Result::fail ("The track no longer exists");

    vol->setPan (pan);
    impl->clearEngineUndoHistory();
    return Result::ok();
}

//==============================================================================
// Track effects (M4b)

const char* getEffectKindName (EffectKind kind)
{
    switch (kind)
    {
        case EffectKind::equaliser:  return "EQ";
        case EffectKind::compressor: return "Compressor";
        case EffectKind::reverb:     return "Reverb";
        case EffectKind::delay:      return "Delay";
        case EffectKind::external:   return "Plug-in";
    }
    return "Effect";
}

namespace
{
    const char* effectXmlType (EffectKind kind)
    {
        switch (kind)
        {
            case EffectKind::equaliser:  return te::EqualiserPlugin::xmlTypeName;
            case EffectKind::compressor: return te::CompressorPlugin::xmlTypeName;
            case EffectKind::reverb:     return te::ReverbPlugin::xmlTypeName;
            case EffectKind::delay:      return te::DelayPlugin::xmlTypeName;
            case EffectKind::external:   break;   // created from a PluginDescription
        }
        return "";
    }

    std::optional<EffectKind> effectKindOf (te::Plugin& plugin)
    {
        if (dynamic_cast<te::EqualiserPlugin*> (&plugin) != nullptr)  return EffectKind::equaliser;
        if (dynamic_cast<te::CompressorPlugin*> (&plugin) != nullptr) return EffectKind::compressor;
        if (dynamic_cast<te::ReverbPlugin*> (&plugin) != nullptr)     return EffectKind::reverb;
        if (dynamic_cast<te::DelayPlugin*> (&plugin) != nullptr)      return EffectKind::delay;
        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (&plugin); ext != nullptr && ! ext->desc.isInstrument)
            return EffectKind::external;
        return std::nullopt;
    }

    /** The track's AURORA effects, in chain order. */
    juce::Array<te::Plugin*> effectsOf (te::AudioTrack& track)
    {
        juce::Array<te::Plugin*> result;
        for (auto* p : track.pluginList)
            if (effectKindOf (*p))
                result.add (p);
        return result;
    }

    te::Plugin* findEffect (te::AudioTrack* track, EffectId id)
    {
        if (track == nullptr || id == 0)
            return nullptr;
        for (auto* p : effectsOf (*track))
            if (p->itemID.getRawID() == id)
                return p;
        return nullptr;
    }

    /** Index in the track's plugin list where the effect at chain position
        `index` goes: before the effect now there, or after the last effect
        (and the synth), before the fader. */
    int pluginIndexForEffect (te::AudioTrack& track, int index)
    {
        const auto effects = effectsOf (track);
        if (index >= 0 && index < effects.size())
            return track.pluginList.indexOf (effects[index]);
        if (! effects.isEmpty())
            return track.pluginList.indexOf (effects.getLast()) + 1;
        if (auto* vol = track.getVolumePlugin())
            return track.pluginList.indexOf (vol);
        return track.pluginList.size();
    }

    constexpr const char* delayLengthId = "length";
    constexpr float minDelayMs = 10.0f, maxDelayMs = 2000.0f, defaultDelayMs = 150.0f;

    EffectInfo describeEffect (te::Plugin& plugin)
    {
        EffectInfo info;
        info.effectId = plugin.itemID.getRawID();
        info.kind = *effectKindOf (plugin);
        info.name = getEffectKindName (info.kind);
        info.enabled = plugin.isEnabled();

        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (&plugin))
        {
            info.name = ext->desc.name.toStdString();
            info.manufacturer = ext->desc.manufacturerName.toStdString();
            info.pluginId = ext->desc.createIdentifierString().toStdString();
            info.available = ext->getAudioPluginInstance() != nullptr;
        }

        for (auto* param : plugin.getAutomatableParameters())
        {
            EffectParameterInfo p;
            p.id = param->paramID.toStdString();
            p.name = param->getParameterName().toStdString();
            p.value = param->getCurrentValue();
            p.minValue = param->getValueRange().getStart();
            p.maxValue = param->getValueRange().getEnd();
            p.defaultValue = param->getDefaultValue().value_or (p.minValue);
            p.valueText = param->valueToString (p.value).toStdString();
            info.parameters.push_back (std::move (p));
        }

        if (auto* delay = dynamic_cast<te::DelayPlugin*> (&plugin))
        {
            EffectParameterInfo p;
            p.id = delayLengthId;
            p.name = "Length";
            p.value = (float) delay->lengthMs.get();
            p.minValue = minDelayMs;
            p.maxValue = maxDelayMs;
            p.defaultValue = defaultDelayMs;
            p.valueText = juce::String (juce::roundToInt (p.value)).toStdString() + " ms";
            info.parameters.insert (info.parameters.begin(), std::move (p));
        }
        return info;
    }
}

std::vector<EffectInfo> EditSession::getTrackEffects (TrackId trackId) const
{
    std::vector<EffectInfo> result;
    if (auto* track = findAudioTrack (*impl->edit, trackId))
        for (auto* p : effectsOf (*track))
            result.push_back (describeEffect (*p));
    return result;
}

Result EditSession::insertEffect (TrackId trackId, EffectKind kind, int index, EffectId& newEffectId)
{
    auto& edit = *impl->edit;
    auto* track = findAudioTrack (edit, trackId);
    if (track == nullptr)
        return Result::fail ("The track no longer exists");
    if (effectsOf (*track).size() >= maxEffectsPerTrack)
        return Result::fail ("A track can have at most 8 effects");

    if (kind == EffectKind::external)
        return Result::fail ("Use insertPluginEffect for plug-ins");

    auto plugin = edit.getPluginCache().createNewPlugin (effectXmlType (kind), {});
    if (plugin == nullptr)
        return Result::fail ("Could not create the effect");

    track->pluginList.insertPlugin (plugin, pluginIndexForEffect (*track, index), nullptr);
    impl->clearEngineUndoHistory();

    if (findEffect (track, plugin->itemID.getRawID()) == nullptr)
        return Result::fail ("Could not add the effect");

    newEffectId = plugin->itemID.getRawID();
    return Result::ok();
}

std::optional<PluginInfo> EditSession::findKnownPlugin (const std::string& pluginId) const
{
    for (const auto& d : impl->engine.getPluginManager().knownPluginList.getTypes())
        if (d.pluginFormatName == "VST3" && d.createIdentifierString().toStdString() == pluginId)
        {
            PluginInfo info;
            info.id = pluginId;
            info.name = d.name.toStdString();
            info.manufacturer = d.manufacturerName.toStdString();
            info.format = d.pluginFormatName.toStdString();
            info.file = d.fileOrIdentifier.toStdString();
            info.isInstrument = d.isInstrument;
            return info;
        }
    return std::nullopt;
}

Result EditSession::insertPluginEffect (TrackId trackId, const std::string& pluginId, int index, EffectId& newEffectId)
{
    auto& edit = *impl->edit;
    auto* track = findAudioTrack (edit, trackId);
    if (track == nullptr)
        return Result::fail ("The track no longer exists");
    if (effectsOf (*track).size() >= maxEffectsPerTrack)
        return Result::fail ("A track can have at most 8 effects");

    auto& list = impl->engine.getPluginManager().knownPluginList;
    auto desc = list.getTypeForIdentifierString (pluginId);
    if (desc == nullptr || desc->pluginFormatName != "VST3")
        return Result::fail ("Unknown plug-in (scan for plug-ins first)");
    if (desc->isInstrument)
        return Result::fail ("Instrument plug-ins are not supported yet");

    auto plugin = edit.getPluginCache().createNewPlugin (te::ExternalPlugin::create (impl->engine, *desc));
    auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get());
    if (ext == nullptr || ext->getAudioPluginInstance() == nullptr)
    {
        const auto error = ext != nullptr ? ext->getLoadError() : juce::String();
        return Result::fail ("Could not load the plug-in" + (error.isNotEmpty() ? ": " + error.toStdString() : std::string()));
    }

    track->pluginList.insertPlugin (plugin, pluginIndexForEffect (*track, index), nullptr);
    impl->clearEngineUndoHistory();

    if (findEffect (track, plugin->itemID.getRawID()) == nullptr)
        return Result::fail ("Could not add the plug-in");

    newEffectId = plugin->itemID.getRawID();
    return Result::ok();
}

Result EditSession::showEffectWindow (TrackId trackId, EffectId effectId)
{
    auto* ext = dynamic_cast<te::ExternalPlugin*> (findEffect (findAudioTrack (*impl->edit, trackId), effectId));
    if (ext == nullptr)
        return Result::fail ("Only plug-ins have their own window");
    if (ext->getAudioPluginInstance() == nullptr)
        return Result::fail ("The plug-in is not installed on this computer");

    ext->showWindowExplicitly();
    return ext->windowState->isWindowShowing() ? Result::ok() : Result::fail ("The plug-in has no window");
}

bool EditSession::isEffectWindowShowing (TrackId trackId, EffectId effectId) const
{
    auto* plugin = findEffect (findAudioTrack (*impl->edit, trackId), effectId);
    return plugin != nullptr && plugin->windowState->isWindowShowing();
}

void EditSession::closeEffectWindow (TrackId trackId, EffectId effectId)
{
    if (auto* plugin = findEffect (findAudioTrack (*impl->edit, trackId), effectId))
        plugin->windowState->closeWindowExplicitly();
}

std::string EditSession::getPluginState (TrackId trackId, EffectId effectId) const
{
    auto* ext = dynamic_cast<te::ExternalPlugin*> (findEffect (findAudioTrack (*impl->edit, trackId), effectId));
    auto* instance = ext != nullptr ? ext->getAudioPluginInstance() : nullptr;
    if (instance == nullptr)
        return {};

    // Asked straight from the plug-in (not flushPluginStateToValueTree, which pauses the audio).
    juce::MemoryBlock chunk;
    instance->getStateInformation (chunk);
    return chunk.toBase64Encoding().toStdString();
}

Result EditSession::setPluginState (TrackId trackId, EffectId effectId, const std::string& pluginState)
{
    auto* ext = dynamic_cast<te::ExternalPlugin*> (findEffect (findAudioTrack (*impl->edit, trackId), effectId));
    if (ext == nullptr)
        return Result::fail ("The plug-in no longer exists");
    if (ext->getAudioPluginInstance() == nullptr)
        return Result::fail ("The plug-in is not installed on this computer");
    if (pluginState.empty())
        return Result::fail ("No plug-in settings to put back");

    auto copy = ext->state.createCopy();
    copy.setProperty (te::IDs::state, juce::String (pluginState), nullptr);
    ext->restorePluginStateFromValueTree (copy);
    // Tracktion's copies of the parameter values (the knobs, automation) follow the
    // plug-in only when it reports a change; take the restored values now.
    // (Tracktion names a plug-in parameter by its JUCE ID, or by its index without one.)
    const auto& pluginParams = ext->getAudioPluginInstance()->getParameters();
    for (int i = 0; i < pluginParams.size(); ++i)
    {
        auto* pluginParam = pluginParams.getUnchecked (i);
        auto id = juce::String (i);
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (pluginParam))
            id = withId->paramID;
        if (auto param = ext->getAutomatableParameterByID (id))
            if (param->getCurrentValue() != pluginParam->getValue())
                param->setParameter (pluginParam->getValue(), juce::sendNotificationSync);
    }
    ext->flushPluginStateToValueTree();   // the Edit (and so the saved project) follows
    impl->clearEngineUndoHistory();
    return getPluginState (trackId, effectId) == pluginState ? Result::ok() : Result::fail ("The plug-in did not take the settings");
}

EditItemSnapshot EditSession::snapshotEffect (TrackId trackId, EffectId effectId) const
{
    EditItemSnapshot snapshot;
    auto* track = findAudioTrack (*impl->edit, trackId);
    if (auto* plugin = findEffect (track, effectId))
    {
        impl->edit->flushState();
        auto data = std::make_shared<EditItemSnapshot::Data>();
        data->state = plugin->state.createCopy();
        data->isEffect = true;
        data->trackIndex = effectsOf (*track).indexOf (plugin);
        data->trackId = track->itemID;
        snapshot.data = std::move (data);
    }
    return snapshot;
}

bool EditSession::removeEffect (TrackId trackId, EffectId effectId)
{
    auto* plugin = findEffect (findAudioTrack (*impl->edit, trackId), effectId);
    if (plugin == nullptr)
        return false;

    plugin->deleteFromParent();
    impl->clearEngineUndoHistory();
    return true;
}

Result EditSession::restoreEffect (const EditItemSnapshot& snapshot)
{
    if (snapshot.isEmpty() || ! snapshot.data->isEffect)
        return Result::fail ("Nothing to restore");

    auto& edit = *impl->edit;
    auto* track = findAudioTrack (edit, snapshot.data->trackId.getRawID());
    if (track == nullptr)
        return Result::fail ("The track no longer exists");

    const auto id = te::EditItemID::fromID (snapshot.data->state);
    if (findEffect (track, id.getRawID()) != nullptr)
        return Result::fail ("The effect already exists");

    // As for tracks and clips: if Tracktion still holds the deleted effect's
    // object, put back that object's own state tree, brought up to the snapshot.
    juce::ValueTree state;
    if (auto live = edit.getPluginCache().getPluginFor (id); live != nullptr && ! live->state.getParent().isValid())
    {
        state = live->state;
        state.copyPropertiesAndChildrenFrom (snapshot.data->state, nullptr);
        live->restorePluginStateFromValueTree (state);
    }
    else
    {
        state = snapshot.data->state.createCopy();
    }

    auto restored = track->pluginList.insertPlugin (state, pluginIndexForEffect (*track, snapshot.data->trackIndex));
    impl->clearEngineUndoHistory();

    refreshAutomationStreams (edit);
    auto* found = findEffect (track, id.getRawID());
    return restored != nullptr && found != nullptr && found->state == state
               ? Result::ok() : Result::fail ("Could not put the effect back");
}

Result EditSession::setEffectParameter (TrackId trackId, EffectId effectId, const std::string& parameterId, float value)
{
    auto* plugin = findEffect (findAudioTrack (*impl->edit, trackId), effectId);
    if (plugin == nullptr)
        return Result::fail ("The effect no longer exists");
    if (! std::isfinite (value))
        return Result::fail ("Invalid value");

    if (auto* delay = dynamic_cast<te::DelayPlugin*> (plugin); delay != nullptr && parameterId == delayLengthId)
    {
        if (value < minDelayMs || value > maxDelayMs)
            return Result::fail ("Delay length must be between 10 ms and 2000 ms");
        if (isRecording())
            return Result::fail ("Stop recording first");

        // The delay sizes its buffer when the playback graph is built; a longer
        // length while the graph runs would allocate on the audio thread. So the
        // graph is released first (the audio thread then no longer uses the
        // plugin) and rebuilt by the next play(); playback resumes from here.
        auto& transport = impl->edit->getTransport();
        const auto wasPlaying = transport.isPlaying();
        // The transport's own position follows the playhead only on a timer;
        // the playback context knows exactly where playback is.
        auto position = transport.getPosition();
        if (auto* context = transport.getCurrentPlaybackContext(); context != nullptr && wasPlaying)
            position = context->getPosition();
        stopNotePreview();
        if (wasPlaying)
            transport.stop (false, false);
        transport.freePlaybackContext();

        delay->lengthMs = juce::roundToInt (value);
        impl->clearEngineUndoHistory();

        if (wasPlaying)
        {
            transport.setPosition (position);
            play();
        }
        // M3f: the MIDI keyboard plays through the playback context, also
        // while stopped; build it again (with the new delay) and route the input.
        impl->applyLiveMidiRouting();
        return Result::ok();
    }

    for (auto* param : plugin->getAutomatableParameters())
    {
        if (param->paramID.toStdString() != parameterId)
            continue;

        const auto range = param->getValueRange();
        if (value < range.getStart() || value > range.getEnd())
            return Result::fail ("Value out of range");

        param->setParameter (value, juce::sendNotificationSync);
        impl->clearEngineUndoHistory();
        return Result::ok();
    }
    return Result::fail ("The effect has no such parameter");
}

Result EditSession::setEffectEnabled (TrackId trackId, EffectId effectId, bool enabled)
{
    auto* plugin = findEffect (findAudioTrack (*impl->edit, trackId), effectId);
    if (plugin == nullptr)
        return Result::fail ("The effect no longer exists");

    plugin->setEnabled (enabled);
    impl->clearEngineUndoHistory();
    return Result::ok();
}

//==============================================================================
// Automation (M4c)

bool AutomationPoint::operator== (const AutomationPoint& o) const
{
    // Values pass through the parameter's own conversion (e.g. dB -> gain -> dB),
    // which rounds a little differently per compiler: 0.001 units (dB, pan) is "the same".
    return std::abs (seconds - o.seconds) < 1.0e-6 && std::abs (value - o.value) < 1.0e-3f;
}

namespace
{
    /** The Tracktion parameter behind (effect, id), and whether its curve
        stores fader positions (the volume) instead of the value itself. */
    struct AutomationTarget
    {
        te::AutomatableParameter* param = nullptr;
        bool isVolume = false;
    };

    AutomationTarget findAutomationTarget (te::AudioTrack* track, EffectId effectId, const std::string& id)
    {
        if (track == nullptr)
            return {};

        if (effectId == 0)
        {
            auto* vol = track->getVolumePlugin();
            if (vol == nullptr)
                return {};
            if (id == "volume")
                return { vol->volParam.get(), true };
            if (id == "pan")
                return { vol->panParam.get(), false };
            return {};
        }

        if (auto* plugin = findEffect (track, effectId))
            for (auto* p : plugin->getAutomatableParameters())
                if (p->paramID.toStdString() == id)
                    return { p, false };
        return {};
    }

    float toCurveValue (const AutomationTarget& t, float value)
    {
        return t.isVolume ? te::decibelsToVolumeFaderPosition (value) : value;
    }

    float fromCurveValue (const AutomationTarget& t, float value)
    {
        return t.isVolume ? te::volumeFaderPositionToDB (value) : value;
    }
}

std::vector<AutomationParameterInfo> EditSession::getAutomatableParameters (TrackId trackId) const
{
    std::vector<AutomationParameterInfo> result;
    auto* track = findAudioTrack (*impl->edit, trackId);
    if (track == nullptr || track->getVolumePlugin() == nullptr)
        return result;

    result.push_back ({ 0, "volume", "Volume", minTrackVolumeDb, maxTrackVolumeDb, 0.0f });
    result.push_back ({ 0, "pan", "Pan", -1.0f, 1.0f, 0.0f });

    for (const auto& fx : getTrackEffects (trackId))
        for (const auto& p : fx.parameters)
            if (findAutomationTarget (track, fx.effectId, p.id).param != nullptr)   // not the delay length
                result.push_back ({ fx.effectId, p.id, fx.name + ": " + p.name, p.minValue, p.maxValue, p.defaultValue });
    return result;
}

std::vector<AutomationPoint> EditSession::getAutomation (TrackId trackId, EffectId effectId, const std::string& id) const
{
    std::vector<AutomationPoint> result;
    const auto target = findAutomationTarget (findAudioTrack (*impl->edit, trackId), effectId, id);
    if (target.param == nullptr)
        return result;

    auto& curve = target.param->getCurve();
    for (int i = 0; i < curve.getNumPoints(); ++i)
        result.push_back ({ curve.getPointTime (i).inSeconds(), fromCurveValue (target, curve.getPointValue (i)) });
    return result;
}

Result EditSession::setAutomation (TrackId trackId, EffectId effectId, const std::string& id, const std::vector<AutomationPoint>& points)
{
    const auto target = findAutomationTarget (findAudioTrack (*impl->edit, trackId), effectId, id);
    if (target.param == nullptr)
        return Result::fail ("There is no such parameter to automate");
    if ((int) points.size() > maxAutomationPoints)
        return Result::fail ("Too many automation points");

    float low = 0.0f, high = 0.0f;
    for (const auto& info : getAutomatableParameters (trackId))
        if (info.effectId == effectId && info.id == id)
            std::tie (low, high) = std::make_pair (info.minValue, info.maxValue);

    for (size_t i = 0; i < points.size(); ++i)
    {
        const auto& p = points[i];
        if (! std::isfinite (p.seconds) || p.seconds < 0.0 || ! std::isfinite (p.value))
            return Result::fail ("Invalid automation point");
        if (p.value < low - 1.0e-4f || p.value > high + 1.0e-4f)
            return Result::fail ("Automation value out of range");
        if (i > 0 && p.seconds < points[i - 1].seconds)
            return Result::fail ("Automation points must be in time order");
    }

    auto& curve = target.param->getCurve();
    curve.clear();
    for (const auto& p : points)
        curve.addPoint (te::TimePosition::fromSeconds (p.seconds),
                        toCurveValue (target, juce::jlimit (low, high, p.value)), 0.0f);
    target.param->updateStream();
    impl->clearEngineUndoHistory();
    return Result::ok();
}

std::vector<MeterLevel> EditSession::getMeterLevels()
{
    auto& edit = *impl->edit;
    std::map<juce::uint64, te::LevelMeasurer*> wanted;

    for (auto* t : te::getAudioTracks (edit))
        if (auto* meter = t->getLevelMeterPlugin())
            wanted[t->itemID.getRawID()] = &meter->measurer;

    if (auto* context = edit.getTransport().getCurrentPlaybackContext())
        wanted[0] = &context->masterLevels;

    // Drop clients whose measurer went away or changed; add missing ones.
    for (auto it = impl->meters.begin(); it != impl->meters.end();)
    {
        auto found = wanted.find (it->first);
        auto* current = it->second->measurer.get();
        if (found == wanted.end() || current != found->second)
        {
            if (current != nullptr)
                current->removeClient (it->second->client);
            it = impl->meters.erase (it);
        }
        else
        {
            ++it;
        }
    }

    for (auto& [id, measurer] : wanted)
    {
        if (impl->meters.count (id) == 0)
        {
            auto meter = std::make_unique<Impl::Meter>();
            meter->measurer = measurer;
            measurer->addClient (meter->client);
            impl->meters[id] = std::move (meter);
        }
    }

    std::vector<MeterLevel> levels;
    auto read = [&levels, this] (juce::uint64 id)
    {
        MeterLevel level;
        level.trackId = id;
        if (auto it = impl->meters.find (id); it != impl->meters.end())
        {
            level.leftDb = it->second->client.getAndClearAudioLevel (0).dB;
            level.rightDb = it->second->client.getAndClearAudioLevel (1).dB;
        }
        levels.push_back (level);
    };

    for (auto* t : te::getAudioTracks (edit))
        read (t->itemID.getRawID());
    read (0);
    return levels;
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

    juce::File written;
    {
        const bool clickWasEnabled = edit.clickTrackEnabled;
        edit.clickTrackEnabled = false; // Click is a monitoring aid, never part of a bounce.
        struct RestoreClick
        {
            te::Edit& edit;
            bool enabled;
            ~RestoreClick() { edit.clickTrackEnabled = enabled; }
        } restore { edit, clickWasEnabled };
        written = te::Renderer::renderToFile ("AURORA export", params);
    }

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

    const auto finishCountInSetup = [&]
    {
        edit.setCountInMode (te::Edit::CountIn::none);
        impl->countInActive = false;
        edit.setClickTrackRange ({});
        impl->applyMetronomeSettings();
    };

    impl->countInActive = impl->metronome.countInOneBar;
    edit.setCountInMode (impl->countInActive ? te::Edit::CountIn::oneBar : te::Edit::CountIn::none);
    edit.setClickTrackRange ({});
    if (impl->countInActive && ! impl->metronome.enabled)
    {
        edit.clickTrackEnabled = true;
        edit.clickTrackRecordingOnly = false;

        // Restrict the temporary click to the one-bar pre-roll. Tracktion's
        // CountIn advances through the preceding bar before recording starts;
        // the end of this audible range is the current record position.
        const auto signature = getTimeSignature();
        const auto beatsPerBar = signature.numerator * 4.0 / std::max (1, signature.denominator);
        const auto countInEnd = getPositionSeconds();
        const auto countInEndBeat = edit.tempoSequence.toBeats (te::TimePosition::fromSeconds (countInEnd)).inBeats();
        const auto countInStart = edit.tempoSequence.toTime (
            te::BeatPosition::fromBeats (countInEndBeat - beatsPerBar)).inSeconds();
        edit.setClickTrackRange ({ te::TimePosition::fromSeconds (countInStart),
                                   te::TimePosition::fromSeconds (countInEnd) });
    }

    auto* context = transport.getCurrentPlaybackContext();
    te::InputDeviceInstance* instance = nullptr;
    if (context != nullptr)
        for (auto* i : context->getAllInputs())
            if (&i->owner == input)
                instance = i;

    if (instance == nullptr)
    {
        finishCountInSetup();
        return Result::fail ("The audio input " + input->getName().toStdString() + " is not available");
    }

    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getTopLevelTracks (edit).getLast()), nullptr);
    if (track == nullptr)
    {
        finishCountInSetup();
        return Result::fail ("Could not create a track to record on");
    }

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
        finishCountInSetup();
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
        finishCountInSetup();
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
    edit.setCountInMode (te::Edit::CountIn::none);
    impl->countInActive = false;
    edit.setClickTrackRange ({});
    impl->applyMetronomeSettings();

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
