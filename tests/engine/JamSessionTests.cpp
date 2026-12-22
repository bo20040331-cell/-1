// SPDX-License-Identifier: AGPL-3.0-only
// The live jam on an audio device, next to another user of the same device
// (as Tracktion is in AURORA). HostedAudio cannot be used here: its input and
// output share one buffer, which a real sound card never does.
#include "aurora/engine/JamSession.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <utility>

using namespace aurora;

namespace
{
    /** A sound card without hardware: two inputs, two outputs, driven by the test. */
    class TestDevice final : public juce::AudioIODevice
    {
    public:
        TestDevice() : AudioIODevice ("Test Card", "Test") { current = this; }
        ~TestDevice() override { current = nullptr; }

        juce::StringArray getOutputChannelNames() override       { return { "Left", "Right" }; }
        juce::StringArray getInputChannelNames() override        { return { "Input 1", "Input 2" }; }
        juce::Array<double> getAvailableSampleRates() override   { return { 48000.0 }; }
        juce::Array<int> getAvailableBufferSizes() override      { return { 512 }; }
        int getDefaultBufferSize() override                      { return 512; }
        juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int) override { opened = true; return {}; }
        void close() override                                    { stop(); opened = false; }
        bool isOpen() override                                   { return opened; }
        bool isPlaying() override                                { return callback != nullptr; }
        juce::String getLastError() override                     { return {}; }
        int getCurrentBufferSizeSamples() override               { return 512; }
        double getCurrentSampleRate() override                   { return 48000.0; }
        int getCurrentBitDepth() override                        { return 24; }
        int getOutputLatencyInSamples() override                 { return 960; }
        int getInputLatencyInSamples() override                  { return 480; }
        juce::BigInteger getActiveOutputChannels() const override { return 3; }
        juce::BigInteger getActiveInputChannels() const override  { return 3; }

        void start (juce::AudioIODeviceCallback* c) override
        {
            if (c != nullptr) c->audioDeviceAboutToStart (this);
            callback = c;
        }
        void stop() override
        {
            if (auto* old = std::exchange (callback, nullptr)) old->audioDeviceStopped();
        }
        void run (const juce::AudioBuffer<float>& in, juce::AudioBuffer<float>& out)
        {
            if (callback != nullptr)
                callback->audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), 2, out.getArrayOfWritePointers(), 2, 512, {});
        }

        static inline TestDevice* current = nullptr;

    private:
        juce::AudioIODeviceCallback* callback = nullptr;
        bool opened = false;
    };

    struct TestDeviceType final : public juce::AudioIODeviceType
    {
        TestDeviceType() : AudioIODeviceType ("Test") {}
        void scanForDevices() override                                                {}
        juce::StringArray getDeviceNames (bool) const override                        { return { "Test Card" }; }
        int getDefaultDeviceIndex (bool) const override                               { return 0; }
        int getIndexOfDevice (juce::AudioIODevice* d, bool) const override            { return d != nullptr ? 0 : -1; }
        bool hasSeparateInputsAndOutputs() const override                             { return false; }
        juce::AudioIODevice* createDevice (const juce::String&, const juce::String&) override { return new TestDevice(); }
    };

    /** Plays a constant, as if the project were playing. */
    struct Constant final : public juce::AudioIODeviceCallback
    {
        void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                               const juce::AudioIODeviceCallbackContext&) override
        {
            for (int c = 0; c < numOut; ++c)
                juce::FloatVectorOperations::fill (out[c], 0.001f, n);
        }
        void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
        void audioDeviceStopped() override {}
    };
}

TEST_CASE ("JamSession: count-in starts the drums, stop silences them, a lost device ends the jam", "[engine][jam]")
{
    juce::AudioDeviceManager manager;
    engine::JamSession jam (manager);
    const auto fake = [] (double rate) { return std::make_unique<jam::FakeBeatSource> (rate); };
    CHECK (jam.start (fake, 0).failed());   // no device yet

    manager.addAudioDeviceType (std::make_unique<TestDeviceType>());
    manager.setCurrentAudioDeviceType ("Test", true);
    REQUIRE (manager.initialise (2, 2, nullptr, true).isEmpty());
    REQUIRE (TestDevice::current != nullptr);
    Constant project;
    manager.addAudioCallback (&project);

    CHECK (jam.start (fake, 7).failed());
    REQUIRE (jam.start (fake, 1).wasOk());
    CHECK (jam.getDeviceDelay() == Catch::Approx (0.03));

    juce::AudioBuffer<float> in (2, 512), out (2, 512);
    const auto run = [&] (int first, int last)
    {
        float loudest = 0.0f;
        for (int b = first; b < last; ++b)
        {
            in.clear();
            const int at = b * 512, inBeat = (at - 24000 + 24000 * 2) % 24000;   // strums at 0.5, 1.0, 1.5 and 2.0 s
            if (at >= 23552 && at < 96000 + 9600)
                for (int i = 0; i < 512; ++i)
                    if (const int t = (inBeat + i) % 24000; t < 9600 && at + i >= 24000)
                        in.setSample (1, i, 0.4f * std::exp (-(float) t / 4800.0f) * std::sin (0.03f * (float) t));
            TestDevice::current->run (in, out);
            loudest = juce::jmax (loudest, out.getMagnitude (0, 512));
            juce::Thread::sleep (2);   // let the brain's thread listen
        }
        return loudest;
    };

    CHECK (run (0, 220) == Catch::Approx (0.001f));   // only the project: the guitar is not played back
    CHECK (run (220, 500) > 0.2f);                    // drums on top of it
    CHECK (jam.getStatus().tapsHeard == 4);
    CHECK (jam.getStatus().beatsPlayed >= 4);
    CHECK (std::abs (jam.getStatus().bpm - 120.0) < 3.0);

    jam.stop();
    CHECK_FALSE (jam.isRunning());
    CHECK (run (1000, 1010) == Catch::Approx (0.001f));

    REQUIRE (jam.start (fake, 0).wasOk());
    CHECK (jam.isRunning());
    manager.closeAudioDevice();   // unplugged
    CHECK_FALSE (jam.isRunning());
    jam.stop();
    manager.removeAudioCallback (&project);
}
