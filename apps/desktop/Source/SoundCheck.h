// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AppController.h"

namespace aurora::desktop
{
/** `AURORA --sound-check=report.json`: plays a made-up tone on the real sound device
    the user has chosen and compares the playhead with the clock. Ends by itself
    (about 45 s); exit code 0 when everything was right.

    `--watch=30` plays for 30 s instead and writes down the speed four times a second,
    to see what happens while the output is taken away. `--no-guard` switches the
    guard against racing off, to see the fault itself.

    Uses a project and settings of its own: the user's work is not touched. */
class SoundCheck final : private juce::Timer
{
public:
    static bool isRequested (const juce::StringArray& arguments);
    /** Before the engine is made: the user's sound settings, copied under the check's own name. */
    static void copySettings();
    static constexpr const char* applicationName = "AURORA Sound Check";

    SoundCheck (const juce::StringArray& arguments, AppController&, engine::EngineHost&, engine::EditSession&, project::ProjectDocument&, juce::File folder,
                std::function<void (bool ok)> onFinished);

private:
    struct Step { juce::String name; double fromSeconds; double forSeconds; bool plays; };

    void timerCallback() override;
    bool prepareNextRound();
    void finish();
    void note (const juce::String& what, bool ok, juce::DynamicObject::Ptr);
    static juce::File writeTone (const juce::File& folder, double sampleRate, double seconds);

    AppController& controller;
    engine::EngineHost& host;
    engine::EditSession& session;
    project::ProjectDocument& document;
    juce::File folder, report;
    std::function<void (bool)> onFinished;
    double watch = 0.0;
    bool guarded = true;

    juce::Array<double> rates;
    int round = -1, step = -1;
    double since = 0.0, settledAt = 0.0, settledPosition = 0.0, lastPosition = 0.0, lastAt = 0.0;
    juce::Array<juce::var> results;
    int failed = 0;
};
} // namespace aurora::desktop
