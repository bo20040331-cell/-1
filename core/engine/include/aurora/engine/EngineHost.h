// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/analysis/Listen.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aurora::engine
{

/** A plug-in AURORA knows about (found by a scan; M4d). */
struct PluginInfo
{
    std::string id;                  ///< stable identifier, used by AddEffectCommand and saved projects
    std::string name, manufacturer;
    std::string format;              ///< "VST3"
    std::string file;                ///< where it was found
    bool isInstrument = false;
};

/** The outcome of EngineHost::scanForPlugins. */
struct PluginScanResult
{
    int numPlugins = 0;                       ///< known plug-ins after the scan
    int numNew = 0;                           ///< found by this scan
    std::vector<std::string> failedFiles;     ///< could not be loaded (or crashed the scanner)
    bool cancelled = false;
    std::string error;                        ///< not empty: the scan did not run (e.g. no separate scan process)
};

/** Owns the single Tracktion Engine instance of the process.

    This is the only place in AURORA that creates a tracktion::Engine
    (AGENTS.md §12). The desktop app creates one EngineHost at start-up;
    the engine tests create one for the whole test run. Everything else
    reaches Tracktion through wrappers such as EditSession.

    No Tracktion type appears in this header: the engine is held behind an
    opaque Impl defined in EngineHost.cpp; EditSession reaches it through the
    private src/EngineHostImpl.h. */
class EngineHost
{
public:
    struct Options
    {
        /** Name of the settings folder (audio device, known plug-ins). The
            tests use their own, so they never touch the app's settings. */
        juce::String applicationName = "AURORA";

        /** Scan plug-ins in a child process (AURORA.exe started again with a
            special command line, see runPluginScanProcess), so a plug-in that
            crashes while being scanned does not take AURORA down. */
        bool scanPluginsInSeparateProcess = false;
    };

    EngineHost();
    explicit EngineHost (Options);
    ~EngineHost();

    EngineHost (const EngineHost&) = delete;
    EngineHost& operator= (const EngineHost&) = delete;

    /** Human-readable audio device status, e.g. "Speakers (Realtek) @ 48000 Hz / 512".
        Returns "No audio device" when none is open. */
    juce::String describeAudioDevice() const;

    /** The JUCE device manager Tracktion plays through: for the Audio Settings
        window and for listening to device changes. Tracktion saves the choice. */
    juce::AudioDeviceManager& getAudioDeviceManager() noexcept;

    /** What the project last sent to the speakers (the mix, after the master
        volume), for listening back. Not the metronome of other callbacks, not
        the microphone. Empty without an audio device. */
    analysis::OutputHistory& getOutputHistory() noexcept;

    /** The sound device no longer waits for its loudspeaker (another program took it,
        it was removed, ...). The project's playhead stands still meanwhile. Any thread. */
    bool isSoundRunningAway() const noexcept;
    /** Message thread: closes the sound device and opens it again, with its outputs.
        False when there is no output to be had now. */
    bool reopenSoundDevice();
    /** For tests and the sound check only: false shows what happens without it. */
    void setSoundGuard (bool) noexcept;

    //==============================================================================
    // External plug-ins (M4d). VST3 only for now.

    /** Call first thing in the app's initialise(): if this process was started
        as a plug-in scan child, it serves scan requests and returns true (the
        app must then open no window and keep running until the parent goes;
        the child quits by itself). Returns false for a normal start. */
    static bool runPluginScanProcess (const juce::String& commandLine);

    /** The platform's standard VST3 folders. */
    static std::vector<juce::File> getDefaultPluginFolders();

    /** Plug-ins found by earlier scans (kept in the settings between runs),
        sorted by name. */
    std::vector<PluginInfo> getKnownPlugins() const;

    /** Looks for VST3 plug-ins in the folders (and their sub-folders) and adds
        them to the known list. Blocks until done: the app calls it on a
        background thread, never on the message thread when scanning in a
        separate process. keepGoing (optional) is called before each file with
        the progress 0..1 and that file; return false to cancel. Plug-ins in
        files that no longer exist are dropped from the list. */
    PluginScanResult scanForPlugins (const std::vector<juce::File>& folders,
                                     std::function<bool (float progress, const juce::String& file)> keepGoing = {});

    /** Asks a running scanForPlugins (on another thread) to stop soon. */
    void cancelPluginScan();

    /** Forgets every known plug-in (tests, and "rescan from scratch"). */
    void clearKnownPlugins();

    /** Opaque; defined in EngineHost.cpp. */
    struct Impl;

private:
    friend struct EngineHostAccess;   // core/engine internal, src/EngineHostImpl.h
    Impl& getImpl() noexcept { return *impl; }

    std::unique_ptr<Impl> impl;
};

} // namespace aurora::engine
