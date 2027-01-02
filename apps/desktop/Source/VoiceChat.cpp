// SPDX-License-Identifier: AGPL-3.0-only
#include "VoiceChat.h"

#include "aurora/agent/BrainClient.h"

#include <utility>

namespace aurora::desktop
{
namespace
{
    juce::String zh (const char* utf8) { return juce::String::fromUTF8 (utf8); }
    constexpr double earRate = 16000.0, patience = 60.0, deadAfter = 4.0;
    constexpr juce::uint32 sleepAfterMs = 60000;   // it holds memory that others need
    constexpr std::size_t longestSpeech = 12 * 1024 * 1024;
}

VoiceChat::VoiceChat (voice::SampleRing& out) : loudspeaker (out) {}

VoiceChat::~VoiceChat()
{
    stopTimer();
    drop();
    closeMicrophone();
}

void VoiceChat::change (State s, const juce::String& newStatus)
{
    if (std::exchange (state, s) != State::off && s == State::off)
        offSinceMs = juce::Time::getMillisecondCounter();
    status = newStatus;
    startTimer (s == State::off ? 1000 : 30);
    if (onChanged)
        onChanged();
}

void VoiceChat::drop()
{
    ++serial;
    if (cancel != nullptr)
        *cancel = true;
    cancel = nullptr;
    speech.clear();
    spoken = 0;
    loudspeaker.clear();
}

void VoiceChat::start()
{
    if (isOn())
        return;
    if (! isThere())
        return change (State::off, zh ("这台电脑还没装好语音，先用打字的"));
    if (! openMicrophone())   // before the program: no memory is taken for nothing
        return change (State::off, zh ("麦克风打不开，可能没插好，或被别的程式用着"));
    closeMicrophone();

    change (State::waking, zh ("正在准备，等我一下……"));
    const auto mine = ++serial;
    program.whenAwake ([this, mine, here = std::weak_ptr<bool> (alive)] (const agent::brain::Hello& hello)
    {
        if (here.expired() || mine != serial)
            return;
        if (! hello.error.empty())
            return change (State::off, juce::String::fromUTF8 (hello.error.c_str()));
        listen();
    });
}

void VoiceChat::stop (const juce::String& why)
{
    if (! isOn())
        return;
    drop();
    closeMicrophone();
    change (State::off, why);
}

void VoiceChat::press()
{
    switch (state)
    {
        case State::off:       return start();
        case State::listening: return cutter.isSpeaking() ? sentenceIsOver() : stop();
        case State::speaking:  drop(); return listen();
        case State::waking:
        case State::hearing:
        case State::thinking:  return stop();
    }
}

//==============================================================================
bool VoiceChat::openMicrophone()
{
    if (madeUpRate > 0.0)
    {
        microphoneRate = madeUpRate;
        return true;
    }
    microphone = std::make_unique<juce::AudioDeviceManager>();
    // One input, no output, no saved choice: the system's default microphone.
    if (microphone->initialise (1, 0, nullptr, true).isNotEmpty() || microphone->getCurrentAudioDevice() == nullptr
        || microphone->getCurrentAudioDevice()->getActiveInputChannels().isZero())
    {
        microphone = nullptr;
        return false;
    }
    microphoneRate = microphone->getCurrentAudioDevice()->getCurrentSampleRate();
    microphone->addAudioCallback (this);
    return true;
}

void VoiceChat::closeMicrophone()
{
    if (microphone != nullptr)
        microphone->removeAudioCallback (this);
    microphone = nullptr;
    fromMicrophone.clear();
}

void VoiceChat::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int count, const juce::AudioIODeviceCallbackContext&)
{
    if (numIn > 0 && in[0] != nullptr)
        fromMicrophone.push (in[0], static_cast<std::size_t> (count));
    for (int c = 0; c < numOut; ++c)
        if (out[c] != nullptr)
            juce::FloatVectorOperations::clear (out[c], count);
}

void VoiceChat::hearMadeUp (const std::vector<float>& s)
{
    fromMicrophone.push (s.data(), s.size());
}

void VoiceChat::listen()
{
    closeMicrophone();
    if (! openMicrophone())
        return stop (zh ("麦克风打不开，可能没插好，或被别的程式用着"));
    cutter.start (microphoneRate);
    change (State::listening, zh ("你说，我在听"));
}

void VoiceChat::sentenceIsOver()
{
    (void) cutter.finish();
    auto sound = cutter.take();
    closeMicrophone();   // it is open only while Aurora listens
    change (State::hearing, zh ("听听看……"));

    const auto mine = ++serial;
    auto words = agent::Json::array();
    if (getWords)
        for (const auto& w : getWords())
            words.push_back (w.toStdString());
    program.whenAwake ([this, mine, here = std::weak_ptr<bool> (alive), sound = std::move (sound), words, from = microphoneRate] (const agent::brain::Hello& hello)
    {
        if (here.expired() || mine != serial)
            return;
        if (! hello.error.empty())
            return stop (juce::String::fromUTF8 (hello.error.c_str()));
        cancel = std::make_shared<std::atomic<bool>> (false);
        worker.addJob ([this, mine, here, sound, words, from, hello, flag = cancel]
        {
            const auto wav = voice::toWav (voice::resample (sound, from, earRate), static_cast<int> (earRate));
            const agent::Json request { { "token", hello.token }, { "op", "hear" }, { "tracks", words },
                                        { "wav", juce::Base64::toBase64 (wav.data(), wav.size()).toStdString() } };
            std::string line;
            const auto r = agent::brain::ask (hello.port, request.dump(), 45000, flag.get(), line);
            const auto got = r.wasOk() ? agent::Json::parse (line, nullptr, false) : agent::Json();
            juce::MessageManager::callAsync ([this, mine, here, got]
            {
                if (here.expired() || mine != serial)
                    return;
                if (! got.is_object())
                {
                    program.sleep();   // one that hangs is ended; it starts afresh next time
                    return stop (zh ("耳朵没有反应，再按一次麦克风试试"));
                }
                const auto said = got.contains ("said") && got.at ("said").is_string() ? juce::String::fromUTF8 (voice::asMusician (got.at ("said").get<std::string>()).c_str()).trim() : juce::String();
                if (said.isEmpty())
                {
                    listen();
                    return change (State::listening, zh ("没听清楚，再说一次？"));
                }
                change (State::thinking, zh ("让我想一下……"));
                if (onSaid)
                    onSaid (said);
            });
        });
    });
}

void VoiceChat::answer (const juce::String& words)
{
    if (state != State::thinking)
        return;
    const auto mine = ++serial;
    program.whenAwake ([this, mine, here = std::weak_ptr<bool> (alive), words, to = getOutputRate ? getOutputRate() : 48000.0] (const agent::brain::Hello& hello)
    {
        if (here.expired() || mine != serial)
            return;
        if (! hello.error.empty() || words.trim().isEmpty())
            return listen();
        cancel = std::make_shared<std::atomic<bool>> (false);
        worker.addJob ([this, mine, here, words, to, hello, flag = cancel]
        {
            const agent::Json request { { "token", hello.token }, { "op", "speak" }, { "text", words.toStdString() } };
            std::string line;
            std::vector<float> samples;
            double rate = 0.0;
            if (agent::brain::ask (hello.port, request.dump(), 30000, flag.get(), line, longestSpeech).wasOk())
            {
                const auto got = agent::Json::parse (line, nullptr, false);
                juce::MemoryOutputStream wav;
                if (got.is_object() && got.contains ("wav") && got.at ("wav").is_string() && juce::Base64::convertFromBase64 (wav, juce::String (got.at ("wav").get<std::string>()))
                    && voice::fromWav (std::string (static_cast<const char*> (wav.getData()), wav.getDataSize()), samples, rate).wasOk())
                    samples = voice::resample (samples, rate, to);
            }
            juce::MessageManager::callAsync ([this, mine, here, to, samples = std::move (samples)]() mutable
            {
                if (here.expired() || mine != serial)
                    return;
                if (samples.empty())   // it is on the screen; not hearing it is no reason to stop
                    return listen();
                speechEndsMs = juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (1000.0 * static_cast<double> (samples.size()) / to) + 1500;
                speech = std::move (samples);
                spoken = 0;
                change (State::speaking, zh ("我在说，按麦克风可以打断"));
            });
        });
    });
}

void VoiceChat::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    if (state == State::off)
    {
        if (now - offSinceMs > sleepAfterMs)
        {
            program.sleep();
            stopTimer();
        }
        return;
    }

    if (state == State::speaking)
    {
        spoken += loudspeaker.push (speech.data() + spoken, speech.size() - spoken);
        // Without a working output nothing is taken: it does not wait for ever.
        if ((spoken == speech.size() && loudspeaker.waiting() == 0) || static_cast<int> (now - speechEndsMs) > 0)
        {
            drop();
            listen();
        }
        return;
    }

    if (state != State::listening)
        return;

    std::array<float, 4096> block;
    const bool music = isMusicPlaying && isMusicPlaying();
    while (const auto count = fromMicrophone.pop (block.data(), block.size()))
    {
        if (music)
            continue;
        const auto event = cutter.push (block.data(), count);
        if (event == voice::SentenceCutter::Event::finished)
            return sentenceIsOver();
        if (event == voice::SentenceCutter::Event::started)
            status = zh ("嗯，我听着，说完停一下就好");
    }
    if (music)
    {
        cutter.start (microphoneRate);
        status = zh ("正在放音乐，先不听。要说话就按「停」");
    }
    else if (status == zh ("正在放音乐，先不听。要说话就按「停」"))
        status = zh ("你说，我在听");
    if (! cutter.isSpeaking() && cutter.getSecondsWaited() > deadAfter && cutter.isDead())
        status = zh ("麦克风完全没有声音。用 Steam 连的话，看看那边的麦克风有没有打开");
    if (! cutter.isSpeaking() && cutter.getSecondsWaited() > patience)
        return stop (zh ("我先不听了，要聊再按麦克风"));
    if (onChanged)
        onChanged();   // the level moves
}

} // namespace aurora::desktop
