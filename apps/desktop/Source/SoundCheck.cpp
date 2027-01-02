// SPDX-License-Identifier: AGPL-3.0-only
#include "SoundCheck.h"

#include "aurora/analysis/Listen.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/project/ProjectCommands.h"

#include <cmath>

namespace aurora::desktop
{
namespace
{
    constexpr double bpm = 124.0;
    constexpr double toneSeconds = 14.0;
    constexpr double settle = 0.5;                  // the device begins, the graph is built
    double now()                                    { return juce::Time::getMillisecondCounterHiRes() / 1000.0; }
    double rounded (double v)                       { return std::round (v * 1000.0) / 1000.0; }
    juce::String valueOf (const juce::StringArray& arguments, const juce::String& name)
    {
        for (const auto& a : arguments)
            if (a.startsWith (name + "="))
                return a.fromFirstOccurrenceOf ("=", false, false).unquoted();
        return {};
    }
}

bool SoundCheck::isRequested (const juce::StringArray& arguments)   { return valueOf (arguments, "--sound-check").isNotEmpty(); }

void SoundCheck::copySettings()
{
    const auto home = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
    const auto from = home.getChildFile ("AURORA/Settings.xml"), to = home.getChildFile (juce::String (applicationName) + "/Settings.xml");
    if (from.existsAsFile() && to.getParentDirectory().createDirectory().wasOk())
        (void) from.copyFileTo (to);
}

juce::File SoundCheck::writeTone (const juce::File& folder, double sampleRate, double seconds)
{
    // 440 Hz, quiet (-20 dB), and a little louder on every beat.
    juce::AudioBuffer<float> sound (2, (int) (sampleRate * seconds));
    for (int i = 0; i < sound.getNumSamples(); ++i)
    {
        const auto t = i / sampleRate;
        const auto v = (float) ((0.1 + 0.1 * std::exp (-20.0 * std::fmod (t, 60.0 / bpm))) * std::sin (juce::MathConstants<double>::twoPi * 440.0 * t));
        sound.setSample (0, i, v);
        sound.setSample (1, i, v);
    }
    const auto file = folder.getChildFile ("tone-" + juce::String (juce::roundToInt (sampleRate)) + ".wav");
    juce::WavAudioFormat wav;
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return {};
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sampleRate, 2, 16, {}, 0));
    if (writer == nullptr)
        return {};
    stream.release();   // owned by the writer
    return writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()) ? file : juce::File();
}

SoundCheck::SoundCheck (const juce::StringArray& arguments, AppController& c, engine::EngineHost& h, engine::EditSession& s, project::ProjectDocument& d, juce::File f,
                        std::function<void (bool)> done)
    : controller (c), host (h), session (s), document (d), folder (std::move (f)), onFinished (std::move (done))
{
    report = juce::File::getCurrentWorkingDirectory().getChildFile (valueOf (arguments, "--sound-check"));
    watch = juce::jlimit (0.0, 300.0, valueOf (arguments, "--watch").getDoubleValue());
    guarded = ! arguments.contains ("--no-guard");
    host.setSoundGuard (guarded);
    rates = watch > 0.0 ? juce::Array<double> { 44100.0 } : juce::Array<double> { 44100.0, 48000.0 };
    startTimer (1500);                              // the window is there, the device has started
}

void SoundCheck::note (const juce::String& what, bool ok, juce::DynamicObject::Ptr o)
{
    o->setProperty ("what", what);
    o->setProperty ("ok", ok);
    results.add (juce::var (o.get()));
    failed += ok ? 0 : 1;
}

/** Another device rate and another file rate, a fresh project. */
bool SoundCheck::prepareNextRound()
{
    session.stop();
    if (++round >= rates.size())
        return false;
    controller.startNewProject();
    const auto rate = rates[round];
    auto& devices = host.getAudioDeviceManager();
    juce::DynamicObject::Ptr o (new juce::DynamicObject());
    o->setProperty ("asked_rate", rate);
    if (watch <= 0.0)
    {
        auto setup = devices.getAudioDeviceSetup();
        setup.sampleRate = rate;
        o->setProperty ("device_says", devices.setAudioDeviceSetup (setup, false));
    }
    auto* device = devices.getCurrentAudioDevice();
    if (device != nullptr)
    {
        o->setProperty ("output", devices.getAudioDeviceSetup().outputDeviceName);
        o->setProperty ("input", devices.getAudioDeviceSetup().inputDeviceName);
        o->setProperty ("system", devices.getCurrentAudioDeviceType());
        o->setProperty ("device_rate", device->getCurrentSampleRate());   // Windows may allow only its own
        o->setProperty ("buffer", device->getCurrentBufferSizeSamples());
        o->setProperty ("outputs_open", device->getActiveOutputChannels().countNumberOfSetBits());
        o->setProperty ("inputs_open", device->getActiveInputChannels().countNumberOfSetBits());
    }
    const auto tempo = document.execute (std::make_unique<project::SetTempoCommand> (document.getSettingsForCommands(), bpm));
    const auto tone = writeTone (folder, rate, watch > 0.0 ? watch + 5.0 : toneSeconds);
    const auto clip = document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, tone));
    o->setProperty ("file_rate", rate);
    note ("the device and the tone", device != nullptr && tempo.wasOk() && clip.wasOk(), o);
    step = -1;
    return device != nullptr && clip.wasOk();
}

void SoundCheck::timerCallback()
{
    static const std::array<Step, 6> steps { { { "3 seconds from the start", 0.0, 3.0, true },
                                               { "10 seconds from the start", 0.0, 10.0, true },
                                               { "stopped, it stays", -1.0, 1.0, false },
                                               { "jump to 8 seconds", 8.0, 2.0, true },
                                               { "jump back to 2 seconds", 2.0, 2.0, true },
                                               { "played again from the start", 0.0, 3.0, true } } };
    startTimer (20);
    const auto time = now();
    const auto position = session.getPositionSeconds();

    if (watch > 0.0)
    {
        if (round < 0)
        {
            if (! prepareNextRound())
                return finish();
            session.setPositionSeconds (0.0);
            session.play();
            since = lastAt = time;
            lastPosition = 0.0;
            return;
        }
        if (time - lastAt >= 0.25)
        {
            juce::DynamicObject::Ptr o (new juce::DynamicObject());
            o->setProperty ("at", rounded (time - since));
            o->setProperty ("position", rounded (position));
            o->setProperty ("beat", rounded (position * bpm / 60.0));
            const auto speed = (position - lastPosition) / (time - lastAt);
            o->setProperty ("times_real_time", rounded (speed));
            o->setProperty ("playing", session.isPlaying());
            o->setProperty ("device_open", host.getAudioDeviceManager().getCurrentAudioDevice() != nullptr);
            o->setProperty ("status", controller.getStatusLine());
            note ("watch", speed < 2.0, o);
            lastAt = time;
            lastPosition = position;
        }
        if (time - since > watch)
            finish();
        return;
    }

    if (step < 0)
    {
        if (round >= 0 && step == -1)
            step = 0;
        else if (! prepareNextRound())
            return finish();
        else
            step = 0;
        since = 0.0;
    }
    const auto& s = steps[(size_t) step];
    if (since <= 0.0)
    {
        session.stop();
        if (s.fromSeconds >= 0.0)
            session.setPositionSeconds (s.fromSeconds);
        if (s.plays)
            session.play();
        since = time;
        settledAt = 0.0;
        return;
    }
    if (settledAt <= 0.0)
    {
        if (time - since >= settle)
        {
            settledAt = time;
            settledPosition = position;
        }
        return;
    }
    if (time - settledAt < s.forSeconds)
        return;

    juce::DynamicObject::Ptr o (new juce::DynamicObject());
    const auto wall = time - settledAt, moved = position - settledPosition;
    const auto expected = s.plays ? wall : 0.0;
    o->setProperty ("clock_seconds", rounded (wall));
    o->setProperty ("beats", rounded (moved * bpm / 60.0));
    o->setProperty ("expected_beats", rounded (expected * bpm / 60.0));
    o->setProperty ("playing", session.isPlaying());
    o->setProperty ("status", controller.getStatusLine());
    bool ok = std::abs (moved - expected) < 0.1 && session.isPlaying() == s.plays;
    if (s.plays)
    {
        // Where it is, not only how fast: it began where it was told to.
        const auto at = s.fromSeconds + (time - since);
        o->setProperty ("position_beat", rounded (position * bpm / 60.0));
        o->setProperty ("expected_position_beat", rounded (at * bpm / 60.0));
        ok = ok && position <= at + 0.1 && position >= at - 0.5;
        const auto heard = host.getOutputHistory().read (juce::jmin (2.0, s.forSeconds));
        const auto sound = analysis::describeSound (heard.left, heard.right, heard.sampleRate);
        o->setProperty ("loudness_db", rounded (sound.loudnessDb));     // written: about -21
        o->setProperty ("peak_db", rounded (sound.peakDb));
        ok = ok && std::abs (sound.loudnessDb + 21.5) < 3.0;
        for (const auto db : sound.stepDb)
            ok = ok && db > -30.0;                                      // no hole in it
    }
    note (s.name, ok, o);
    since = 0.0;
    if (++step >= (int) steps.size())
    {
        session.stop();
        if (! prepareNextRound())
            return finish();
        step = 0;
    }
}

void SoundCheck::finish()
{
    stopTimer();
    session.stop();
    juce::DynamicObject::Ptr all (new juce::DynamicObject());
    all->setProperty ("commit", controller.getCommit());
    all->setProperty ("bpm", bpm);
    all->setProperty ("guard", guarded);
    all->setProperty ("failed", failed);
    all->setProperty ("results", results);
    (void) report.replaceWithText (juce::JSON::toString (juce::var (all.get())));
    if (auto done = std::exchange (onFinished, nullptr))
        done (failed == 0);
}
} // namespace aurora::desktop
