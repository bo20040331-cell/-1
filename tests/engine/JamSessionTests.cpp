// SPDX-License-Identifier: AGPL-3.0-only
// The live jam next to Tracktion, through a virtual audio device.
#include "aurora/engine/JamSession.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "EngineTestHost.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace aurora;

TEST_CASE ("JamSession: count-in through the device starts the drums, stop silences them", "[engine][jam]")
{
    auto& host = tests::getEngineHost();
    engine::JamSession jam (host.getAudioDeviceManager());
    const auto fake = [] (double rate) { return std::make_unique<jam::FakeBeatSource> (rate); };

    {
        engine::testing::HostedAudio audio (host, 48000.0, 512, 2);
        CHECK (jam.start (fake, 7).failed());
        REQUIRE (jam.start (fake, 0).wasOk());
        CHECK (jam.isRunning());

        juce::AudioBuffer<float> buffer (2, 512);
        const auto run = [&] (int first, int last)
        {
            float loudest = 0.0f;
            for (int b = first; b < last; ++b)
            {
                buffer.clear();
                const int inBeat = (b * 512 - 24000) % 24000;   // strums at 0.5, 1.0, 1.5 and 2.0 s
                if (b * 512 >= 24000 && b * 512 < 96000 + 9600 && inBeat < 9600)
                    for (int i = 0; i < 512; ++i)
                        buffer.setSample (0, i, 0.4f * std::exp (-(float) (inBeat + i) / 4800.0f) * std::sin (0.03f * (float) (inBeat + i)));
                audio.process (buffer);
                loudest = juce::jmax (loudest, buffer.getMagnitude (0, 512));
                juce::Thread::sleep (2);   // let the brain's thread listen
            }
            return loudest;
        };

        CHECK (run (0, 220) < 0.01f);      // only the count-in so far: the guitar itself is not played back
        CHECK (run (220, 500) > 0.2f);     // drums
        CHECK (jam.getStatus().tapsHeard == 4);
        CHECK (jam.getStatus().beatsPlayed >= 4);

        jam.stop();
        CHECK_FALSE (jam.isRunning());
        CHECK (run (1000, 1010) < 0.0001f);

        REQUIRE (jam.start (fake, 0).wasOk());
    }

    // The device is gone: the session notices and stops cleanly.
    CHECK_FALSE (jam.isRunning());
    jam.stop();
}
