// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "BrainCaller.h"
#include "aurora/voice/Speech.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <memory>

namespace aurora::desktop
{

/** Talking instead of typing: listens until you stop speaking, hands over your
    words, reads the answer aloud and listens again.

    Hearing and speaking are done by a program of the user's on this computer
    (aurora-voice.json, docs/AI_AGENT.md). Sound goes only there, is kept in memory
    only, and is never written to a file or sent anywhere else. The microphone is the
    one the system calls its default; it is open only while Aurora listens.
    Message thread only, but for the microphone's callback. */
class VoiceChat final : private juce::Timer,
                        private juce::AudioIODeviceCallback
{
public:
    enum class State { off, waking, listening, hearing, thinking, speaking };

    /** @param loudspeaker what the audio thread plays; its rate comes with getOutputRate */
    explicit VoiceChat (voice::SampleRing& loudspeaker);
    ~VoiceChat() override;

    core::Result load (const juce::File& setupFile)   { return program.load (setupFile); }
    juce::File findSetup() const                      { return program.findSetup(); }
    bool isThere() const noexcept                     { return program.isThere(); }

    State getState() const noexcept                   { return state; }
    bool isOn() const noexcept                        { return state != State::off; }
    /** 0..1, how loud the microphone is right now. */
    float getLevel() const noexcept                   { return state == State::listening ? cutter.getLevel() : 0.0f; }
    /** One line about what it is doing; empty while off with nothing to tell. */
    juce::String getStatus() const                    { return status; }

    void start();
    void stop (const juce::String& why = {});
    /** The microphone button: start; done speaking; do not read on; or stop. */
    void press();

    /** The answer to what onSaid handed over; read aloud, then it listens again. */
    void answer (const juce::String& words);

    /** The user's words. */
    std::function<void (const juce::String&)> onSaid;
    /** State, status or level changed. */
    std::function<void()> onChanged;
    /** Words that help the ear: the tracks' names. */
    std::function<juce::StringArray()> getWords;
    /** True while AURORA plays: music from the loudspeaker is not the user talking. */
    std::function<bool()> isMusicPlaying;
    std::function<double()> getOutputRate;

    /** For tests: sound as if it came from the microphone, and no real one is opened. */
    void useMadeUpMicrophone (double rate)            { madeUpRate = rate; }
    void hearMadeUp (const std::vector<float>&);

private:
    void timerCallback() override;
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}

    void change (State, const juce::String& newStatus);
    void listen();
    bool openMicrophone();
    void closeMicrophone();
    void sentenceIsOver();
    void drop();   ///< whatever is on its way is no longer wanted

    BrainCaller program { "语音", "aurora-voice.json" };
    voice::SampleRing& loudspeaker;
    State state = State::off;
    juce::String status;

    std::unique_ptr<juce::AudioDeviceManager> microphone;
    voice::SampleRing fromMicrophone;
    voice::SentenceCutter cutter;
    double microphoneRate = 48000.0, madeUpRate = 0.0;

    std::vector<float> speech;      ///< still to be handed to the loudspeaker
    std::size_t spoken = 0;
    juce::uint32 speechEndsMs = 0, offSinceMs = 0;
    int serial = 0;
    std::shared_ptr<std::atomic<bool>> cancel;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    juce::ThreadPool worker { juce::ThreadPoolOptions{}.withThreadName ("AURORA voice").withNumberOfThreads (1) };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceChat)
};

} // namespace aurora::desktop
