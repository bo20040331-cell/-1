// SPDX-License-Identifier: AGPL-3.0-only
// The playhead counts the samples the sound device asks for. A device that asks
// without waiting for its loudspeaker makes the project race through in silence.

#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include "aurora/engine/AudioClipCommands.h"
#include "aurora/commands/CommandBus.h"
#include "aurora/engine/EditSession.h"
#include "../../core/engine/src/SoundPace.h"

#include <atomic>

// JUCE has this on every platform, but shows it only when modal loops are allowed.
namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }

using namespace aurora;

namespace
{
/** Waits the way JUCE's Windows Audio device does (juce_WASAPI_windows.cpp, run()
    and WASAPIOutputDevice::copyBuffers()): with an output chosen, only the output
    waits, and it does not when it has no channel or Windows calls it inactive. */
class WindowsLikeDevice final : public juce::AudioIODevice, private juce::Thread
{
public:
    explicit WindowsLikeDevice (std::atomic<bool>& active) : AudioIODevice ("SSL", "Windows-like"), Thread ("sound"), outputActive (active) {}
    ~WindowsLikeDevice() override                               { close(); }

    juce::StringArray getOutputChannelNames() override          { return { "1", "2" }; }
    juce::StringArray getInputChannelNames() override           { return { "1", "2" }; }
    juce::Array<double> getAvailableSampleRates() override      { return { 44100.0, 48000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override         { return { 480 }; }
    int getDefaultBufferSize() override                         { return 480; }
    juce::String open (const juce::BigInteger& in, const juce::BigInteger& out, double r, int) override
    {
        close();
        ins = in; outs = out; rate = r > 0 ? r : 48000.0;
        isOpened = true;
        startThread();
        return {};
    }
    void close() override                                       { stop(); stopThread (2000); isOpened = false; }
    bool isOpen() override                                      { return isOpened; }
    void start (juce::AudioIODeviceCallback* c) override
    {
        c->audioDeviceAboutToStart (this);
        const juce::ScopedLock sl (lock);
        callback = c;
    }
    void stop() override
    {
        juce::AudioIODeviceCallback* c = nullptr;
        { const juce::ScopedLock sl (lock); c = std::exchange (callback, nullptr); }
        if (c != nullptr)
            c->audioDeviceStopped();
    }
    bool isPlaying() override                                   { return callback != nullptr; }
    juce::String getLastError() override                        { return {}; }
    int getCurrentBufferSizeSamples() override                  { return 480; }
    double getCurrentSampleRate() override                      { return rate; }
    int getCurrentBitDepth() override                           { return 32; }
    juce::BigInteger getActiveOutputChannels() const override   { return outs; }
    juce::BigInteger getActiveInputChannels() const override    { return ins; }
    int getOutputLatencyInSamples() override                    { return 480; }
    int getInputLatencyInSamples() override                     { return 480; }

    static inline std::atomic<float> loudest { 0.0f };

private:
    void run() override
    {
        juce::AudioBuffer<float> in (2, 480), out (2, 480);
        in.clear();
        auto next = juce::Time::getMillisecondCounterHiRes();
        while (! threadShouldExit())
        {
            {
                const juce::ScopedLock sl (lock);
                if (callback != nullptr)
                    callback->audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), ins.countNumberOfSetBits(), out.getArrayOfWritePointers(), outs.countNumberOfSetBits(), 480, {});
            }
            if (outputActive && ! outs.isZero())
            {
                loudest = std::max (loudest.load(), out.getMagnitude (0, 480));
                next = std::max (next + 480000.0 / rate, juce::Time::getMillisecondCounterHiRes() - 100.0);
                if (const auto wait = next - juce::Time::getMillisecondCounterHiRes(); wait > 0.0)
                    juce::Thread::sleep ((int) wait);
            }
        }
    }

    std::atomic<bool>& outputActive;
    juce::BigInteger ins, outs;
    double rate = 48000.0;
    bool isOpened = false;
    juce::CriticalSection lock;
    juce::AudioIODeviceCallback* callback = nullptr;
};

struct WindowsLikeType final : juce::AudioIODeviceType
{
    explicit WindowsLikeType (std::atomic<bool>& a) : AudioIODeviceType ("Windows-like"), active (a) {}
    void scanForDevices() override                                          {}
    juce::StringArray getDeviceNames (bool) const override                  { return { "SSL" }; }
    int getDefaultDeviceIndex (bool) const override                         { return 0; }
    int getIndexOfDevice (juce::AudioIODevice* d, bool) const override      { return d != nullptr ? 0 : -1; }
    bool hasSeparateInputsAndOutputs() const override                       { return true; }
    juce::AudioIODevice* createDevice (const juce::String&, const juce::String&) override   { return new WindowsLikeDevice (active); }
    std::atomic<bool>& active;
};

/** 247 s at 124 BPM in the project, played on such a device. */
struct Desk
{
    Desk() : host (tests::getEngineHost()), devices (host.getAudioDeviceManager()), session (host)
    {
        auto t = std::make_unique<WindowsLikeType> (outputActive);
        type = t.get();
        devices.addAudioDeviceType (std::move (t));
        devices.setCurrentAudioDeviceType ("Windows-like", true);
        WindowsLikeDevice::loudest = 0.0f;
    }
    ~Desk()
    {
        session.stop();
        devices.closeAudioDevice();
        devices.removeAudioDeviceType (type);
    }
    void open (double rate, bool outputs)
    {
        juce::AudioDeviceManager::AudioDeviceSetup s;
        s.inputDeviceName = s.outputDeviceName = "SSL";
        s.sampleRate = rate;
        s.bufferSize = 480;
        s.useDefaultInputChannels = s.useDefaultOutputChannels = false;
        s.inputChannels.setRange (0, 1, true);
        s.outputChannels.setRange (0, outputs ? 2 : 0, true);
        REQUIRE (devices.setAudioDeviceSetup (s, true).isEmpty());
    }
    void wait (int ms)  { 
        for (const auto until = juce::Time::getMillisecondCounterHiRes() + ms; juce::Time::getMillisecondCounterHiRes() < until;)
            if (! juce::detail::dispatchNextMessageOnSystemQueue (true))
                juce::Thread::sleep (1);
    }
    /** As the app does it: the engine drops a play that comes while the device is being opened. */
    void play()
    {
        session.play();
        for (int i = 0; i < 40; ++i)
        {
            wait (25);
            if (session.wasCutOff())
                session.play();
        }
    }
    double ran (int ms)
    {
        const auto from = session.getPositionSeconds(), t = juce::Time::getMillisecondCounterHiRes();
        wait (ms);
        return (session.getPositionSeconds() - from) / ((juce::Time::getMillisecondCounterHiRes() - t) / 1000.0);
    }

    std::atomic<bool> outputActive { true };
    engine::EngineHost& host;
    juce::AudioDeviceManager& devices;
    juce::AudioIODeviceType* type = nullptr;
    engine::EditSession session;
};
}

TEST_CASE ("Sound clock: without the guard, an output that is gone makes the project race", "[engine][soundclock]")
{
    // The fault itself, so that the next test is known to look at the right thing.
    for (const bool noChannel : { true, false })
    {
        Desk d;
        d.host.setSoundGuard (false);
        d.open (48000.0, ! noChannel);
        d.outputActive = noChannel;
        d.wait (200);
        d.play();
        CHECK (d.ran (500) > 20.0);
        d.host.setSoundGuard (true);
    }
}

TEST_CASE ("Sound clock: three seconds are three seconds, and a lost output stops time", "[engine][soundclock]")
{
    tests::TempFolder temp;
    for (const auto rate : { 44100.0, 48000.0 })
    {
        INFO (rate);
        Desk d;
        d.open (rate, true);
        commands::CommandBus bus;
        REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (d.session, tests::writeSineWav (temp.folder.getChildFile ("tone.wav"), 12.0))).wasOk());
        d.wait (300);
        d.session.setPositionSeconds (0.0);
        d.play();
        WindowsLikeDevice::loudest = 0.0f;
        CHECK (std::abs (d.ran (2000) - 1.0) < 0.05);
        CHECK (WindowsLikeDevice::loudest > 0.2f);
        CHECK_FALSE (d.host.isSoundRunningAway());

        // Jump, stop, again from the start.
        d.session.setPositionSeconds (8.0);
        d.wait (100);
        CHECK (std::abs (d.session.getPositionSeconds() - 8.1) < 0.1);
        d.session.stop();
        d.wait (200);
        CHECK (d.ran (200) == 0.0);

        // The loudspeaker goes: time stands still at once.
        d.session.setPositionSeconds (1.0);
        d.play();
        d.outputActive = false;
        d.wait (300);
        CHECK (d.host.isSoundRunningAway());
        CHECK (d.session.getPositionSeconds() < 3.2);
        const auto stood = d.session.getPositionSeconds();
        d.wait (1000);
        CHECK (d.session.getPositionSeconds() - stood < 0.1);

        // It comes back.
        d.outputActive = true;
        CHECK (d.host.reopenSoundDevice());
        d.wait (300);
        CHECK_FALSE (d.host.isSoundRunningAway());
        if (! d.session.isPlaying())
            d.play();
        CHECK (std::abs (d.ran (1000) - 1.0) < 0.05);
    }
}

TEST_CASE ("Sound clock: a device opened without outputs gets them when it is opened again", "[engine][soundclock]")
{
    Desk d;
    d.open (48000.0, false);
    d.wait (300);
    CHECK (d.host.isSoundRunningAway());
    CHECK (d.host.reopenSoundDevice());
    d.wait (300);
    CHECK_FALSE (d.host.isSoundRunningAway());
    CHECK (d.devices.getCurrentAudioDevice()->getActiveOutputChannels().countNumberOfSetBits() == 2);
}

TEST_CASE ("Sound clock: play pressed while the device is being opened is not forgotten", "[engine][soundclock]")
{
    Desk d;
    d.open (48000.0, true);
    d.wait (300);
    d.open (44100.0, true);
    d.session.play();                                   // the engine drops this one
    d.wait (300);
    for (int i = 0; i < 20 && d.session.wasCutOff(); ++i)
    {
        d.session.play();                               // as the app's timer does
        d.wait (50);
    }
    CHECK (d.session.isPlaying());
    CHECK (std::abs (d.ran (1000) - 1.0) < 0.1);
    d.session.stop();
    CHECK_FALSE (d.session.wasCutOff());
}

TEST_CASE ("Sound clock: hitches and devices that are a little fast are forgiven", "[engine][soundclock]")
{
    engine::SoundPace pace;
    double now = 100.0;
    const auto block = 480.0 / 48000.0;
    for (int i = 0; i < 100000; ++i)
        REQUIRE_FALSE (pace.blockDone (block, now += block / 1.1));     // tells 44.1 kHz, runs at 48
    now += 3.0;                                                         // a hitch, and it catches up
    for (int i = 0; i < 60; ++i)
        REQUIRE_FALSE (pace.blockDone (block, now));
    now += 1.0;
    int until = 0;
    while (! pace.blockDone (block, now += block / 50.0))
        REQUIRE (++until < 120);
    int back = 0;
    while (pace.blockDone (block, now += block))
        REQUIRE (++back < 400);
}
