// SPDX-License-Identifier: AGPL-3.0-only
#include "EngineHostImpl.h"
#include "SoundPace.h"
#include "StudioInstrument.h"

#include <tracktion_engine/tracktion_engine.h>

#include <algorithm>
#include <atomic>

namespace aurora::engine
{

namespace
{
    /** Tracktion asks the UI to run long jobs (offline render, tempo detection)
        "with a progress bar"; the default does nothing. Until AURORA has a
        progress window, run the job (offline render: Export WAV, tests) to completion on
        the calling thread. Never called from the audio thread. */
    class AuroraUIBehaviour final : public tracktion::UIBehaviour
    {
    public:
        void runTaskWithProgressBar (tracktion::ThreadPoolJobWithProgress& job) override
        {
            while (job.runJob() == juce::ThreadPoolJob::jobNeedsRunningAgain)
            {
            }
        }

        /** M4d: the window of an external plug-in's own editor. Tracktion
            creates it from Plugin::showWindowExplicitly() and deletes it when
            the plug-in is removed or its Edit closes. */
        std::unique_ptr<juce::Component> createPluginWindow (tracktion::PluginWindowState& state) override
        {
            auto* windowState = dynamic_cast<tracktion::Plugin::WindowState*> (&state);
            if (windowState == nullptr)
                return {};
            auto* external = dynamic_cast<tracktion::ExternalPlugin*> (&windowState->plugin);
            if (external == nullptr || external->getAudioPluginInstance() == nullptr)
                return {};

            auto window = std::make_unique<PluginWindow> (*external);
            if (! window->hasEditor())
                return {};
            window->setVisible (true);
            window->toFront (false);
            return window;
        }

    private:
        class PluginWindow final : public juce::DocumentWindow
        {
        public:
            explicit PluginWindow (tracktion::ExternalPlugin& p)
                : DocumentWindow (p.getName(), juce::Colours::black, DocumentWindow::closeButton, true),
                  plugin (p)
            {
                setUsingNativeTitleBar (true);
                editor = plugin.createEditor();
                if (editor == nullptr)
                    return;
                setContentNonOwned (editor.get(), true);
                setResizable (false, false);
                const auto position = plugin.windowState->choosePositionForPluginWindow();
                setTopLeftPosition (position.x, position.y);
            }

            ~PluginWindow() override
            {
                plugin.edit.flushPluginStateIfNeeded (plugin);
                clearContentComponent();
                editor.reset();
            }

            bool hasEditor() const noexcept   { return editor != nullptr; }

            void closeButtonPressed() override
            {
                plugin.windowState->closeWindowExplicitly();   // deletes this window
            }

            void moved() override
            {
                plugin.windowState->lastWindowBounds = getBounds();
            }

        private:
            tracktion::ExternalPlugin& plugin;
            std::unique_ptr<tracktion::Plugin::EditorComponent> editor;
        };
    };

    class AuroraEngineBehaviour final : public tracktion::EngineBehaviour
    {
    public:
        explicit AuroraEngineBehaviour (bool separateProcess) : scanOutOfProcess (separateProcess) {}
        bool canScanPluginsOutOfProcess() override   { return scanOutOfProcess; }

    private:
        const bool scanOutOfProcess;
    };

    juce::AudioPluginFormat* findVST3Format (tracktion::Engine& engine)
    {
        for (auto* format : engine.getPluginManager().pluginFormatManager.getFormats())
            if (format->getName() == "VST3")
                return format;
        return nullptr;
    }

    PluginInfo toPluginInfo (const juce::PluginDescription& d)
    {
        PluginInfo info;
        info.id = d.createIdentifierString().toStdString();
        info.name = d.name.toStdString();
        info.manufacturer = d.manufacturerName.toStdString();
        info.format = d.pluginFormatName.toStdString();
        info.file = d.fileOrIdentifier.toStdString();
        info.isInstrument = d.isInstrument;
        return info;
    }
}

namespace
{
    /** Copies the finished mix into the history on the audio thread; changes nothing. */
    class OutputTap final : public juce::AudioProcessor
    {
    public:
        OutputTap (analysis::OutputHistory& h, std::atomic<bool>& g, std::atomic<bool>& a, tracktion::DeviceManager& d)
            : history (h), guard (g), away (a), devices (d) {}

        const juce::String getName() const override                { return "AURORA output history"; }
        void prepareToPlay (double rate, int) override             
        {
            history.prepare (rate);
            sampleRate = rate;
            pace.reset();
            setAway (false);
        }
        void releaseResources() override                           {}
        void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
        {
            if (sampleRate > 0.0 && guard.load (std::memory_order_relaxed))
                setAway (pace.blockDone (b.getNumSamples() / sampleRate, juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks())));
            else if (away.load (std::memory_order_relaxed))
                setAway (false);
            if (b.getNumChannels() > 0 && b.getNumSamples() > 0 && ! away.load (std::memory_order_relaxed))
                history.push (b.getReadPointer (0), b.getReadPointer (b.getNumChannels() > 1 ? 1 : 0), (std::size_t) b.getNumSamples());
        }
        using juce::AudioProcessor::processBlock;
        double getTailLengthSeconds() const override               { return 0.0; }
        bool acceptsMidi() const override                          { return false; }
        bool producesMidi() const override                         { return false; }
        juce::AudioProcessorEditor* createEditor() override        { return nullptr; }
        bool hasEditor() const override                            { return false; }
        int getNumPrograms() override                              { return 1; }
        int getCurrentProgram() override                           { return 0; }
        void setCurrentProgram (int) override                      {}
        const juce::String getProgramName (int) override           { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override     {}
        void setStateInformation (const void*, int) override       {}

    private:
        /** With no CPU allowed at all, Tracktion sends silence and leaves the playhead where it is.
            (It asserts a limit above 0 in debug builds; any such limit lets a block through now and then.) */
        void setAway (bool is) noexcept
        {
            if (away.exchange (is, std::memory_order_relaxed) != is)
                devices.setCpuLimitBeforeMuting (is ? -1.0 : 0.98);
        }

        analysis::OutputHistory& history;
        std::atomic<bool>& guard;
        std::atomic<bool>& away;
        tracktion::DeviceManager& devices;
        double sampleRate = 0.0;
        SoundPace pace;
    };
}

struct EngineHost::Impl
{
    analysis::OutputHistory history;   // before the engine: its audio thread writes here
    std::atomic<bool> soundGuard { true }, soundAway { false };
    std::unique_ptr<tracktion::Engine> engine;
    std::atomic<bool> scanCancelled { false };
};

tracktion::Engine& EngineHostAccess::getEngine (EngineHost& host)
{
    return *host.getImpl().engine;
}

EngineHost::EngineHost()
    : EngineHost (Options())
{
}

EngineHost::EngineHost (Options options)
    : impl (std::make_unique<Impl>())
{
    impl->engine = std::make_unique<tracktion::Engine> (options.applicationName,
                                                        std::make_unique<AuroraUIBehaviour>(),
                                                        std::make_unique<AuroraEngineBehaviour> (options.scanPluginsInSeparateProcess));
    impl->engine->getPluginManager().createBuiltInType<StudioInstrument>();
    impl->engine->getDeviceManager().setGlobalOutputAudioProcessor (std::make_unique<OutputTap> (impl->history, impl->soundGuard, impl->soundAway, impl->engine->getDeviceManager()));
}

EngineHost::~EngineHost() = default;

juce::AudioDeviceManager& EngineHost::getAudioDeviceManager() noexcept
{
    return impl->engine->getDeviceManager().deviceManager;
}

analysis::OutputHistory& EngineHost::getOutputHistory() noexcept { return impl->history; }

bool EngineHost::isSoundRunningAway() const noexcept    { return impl->soundAway.load (std::memory_order_relaxed); }
void EngineHost::setSoundGuard (bool on) noexcept       { impl->soundGuard.store (on, std::memory_order_relaxed); }

bool EngineHost::reopenSoundDevice()
{
    auto& devices = getAudioDeviceManager();
    devices.closeAudioDevice();
    devices.restartLastAudioDevice();
    auto* device = devices.getCurrentAudioDevice();
    if (device != nullptr && device->getActiveOutputChannels().isZero() && device->getOutputChannelNames().size() > 0)
    {
        // Opened for listening only: nothing would pace it.
        auto setup = devices.getAudioDeviceSetup();
        setup.useDefaultOutputChannels = false;
        setup.outputChannels.clear();
        setup.outputChannels.setRange (0, juce::jmin (2, device->getOutputChannelNames().size()), true);
        (void) devices.setAudioDeviceSetup (setup, true);
        device = devices.getCurrentAudioDevice();
    }
    return device != nullptr && device->isOpen() && ! device->getActiveOutputChannels().isZero();
}

juce::String EngineHost::describeAudioDevice() const
{
    auto* device = impl->engine->getDeviceManager().deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
        return "No audio device";

    return device->getName()
         + " @ " + juce::String (juce::roundToInt (device->getCurrentSampleRate())) + " Hz"
         + " / " + juce::String (device->getCurrentBufferSizeSamples());
}

//==============================================================================
bool EngineHost::runPluginScanProcess (const juce::String& commandLine)
{
    return tracktion::PluginManager::startChildProcessPluginScan (commandLine);
}

std::vector<juce::File> EngineHost::getDefaultPluginFolders()
{
    std::vector<juce::File> folders;
   #if JUCE_PLUGINHOST_VST3
    juce::VST3PluginFormat format;
    const auto path = format.getDefaultLocationsToSearch();
    for (int i = 0; i < path.getNumPaths(); ++i)
        folders.push_back (path[i]);
   #endif
    return folders;
}

std::vector<PluginInfo> EngineHost::getKnownPlugins() const
{
    std::vector<PluginInfo> result;
    for (const auto& d : impl->engine->getPluginManager().knownPluginList.getTypes())
        if (d.pluginFormatName == "VST3")
            result.push_back (toPluginInfo (d));
    std::sort (result.begin(), result.end(), [] (const PluginInfo& a, const PluginInfo& b)
    {
        return juce::String (a.name).compareNatural (b.name) < 0;
    });
    return result;
}

namespace
{
    /** Starts the separate scanning process once and stops it again. Tracktion
        falls back to scanning inside AURORA when it cannot start that process
        (e.g. blocked by a virus checker), where a crashing plug-in would take
        AURORA down; AURORA refuses to scan instead. */
    bool canStartScanProcess()
    {
        struct Probe final : juce::ChildProcessCoordinator
        {
            void handleMessageFromWorker (const juce::MemoryBlock&) override {}
        } probe;

        // "PluginScan" is the command-line id Tracktion's scan process answers to.
        const bool launched = probe.launchWorkerProcess (juce::File::getSpecialLocation (juce::File::currentExecutableFile),
                                                         "PluginScan", 0, 0);
        probe.killWorkerProcess();
        return launched;
    }
}

PluginScanResult EngineHost::scanForPlugins (const std::vector<juce::File>& folders,
                                             std::function<bool (float, const juce::String&)> keepGoing)
{
    PluginScanResult result;
    impl->scanCancelled = false;
    auto& engine = *impl->engine;
    auto& list = engine.getPluginManager().knownPluginList;
    auto* format = findVST3Format (engine);

    if (engine.getPluginManager().usesSeparateProcessForScanning() && ! canStartScanProcess())
    {
        result.error = "Could not start the separate plug-in scanning program "
                       "(a virus checker or firewall may block it), so nothing was scanned";
        result.numPlugins = (int) getKnownPlugins().size();
        return result;
    }

    // Forget plug-ins whose file is gone (uninstalled), so they are not offered any more.
    for (const auto& d : list.getTypes())
        if (d.pluginFormatName == "VST3" && ! juce::File::createFileWithoutCheckingPath (d.fileOrIdentifier).exists())
            list.removeType (d);

    const auto before = list.getNumTypes();
    if (format != nullptr)
    {
        juce::FileSearchPath path;
        for (const auto& f : folders)
            if (f.isDirectory())
                path.add (f);

        // If an in-process scan crashes, the "dead man's pedal" file names the
        // plug-in, and the next scan skips it (lists it as failed).
        const auto pedal = engine.getPropertyStorage().getAppPrefsFolder().getChildFile ("PluginScanInProgress.txt");
        juce::PluginDirectoryScanner scanner (list, *format, path, true, pedal, false);

        for (;;)
        {
            const auto next = scanner.getNextPluginFileThatWillBeScanned();
            if (impl->scanCancelled || (keepGoing && ! keepGoing (scanner.getProgress(), next)))
            {
                result.cancelled = true;
                break;
            }
            juce::String scanned;
            if (! scanner.scanNextFile (true, scanned))
                break;
        }

        for (const auto& failed : scanner.getFailedFiles())
            result.failedFiles.push_back (failed.toStdString());
    }

    result.numPlugins = (int) getKnownPlugins().size();
    result.numNew = juce::jmax (0, list.getNumTypes() - before);
    return result;
}

void EngineHost::cancelPluginScan()
{
    impl->scanCancelled = true;
    if (auto& abort = impl->engine->getPluginManager().abortCurrentPluginScan)
        abort();
}

void EngineHost::clearKnownPlugins()
{
    impl->engine->getPluginManager().knownPluginList.clear();
}

} // namespace aurora::engine
