// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AgentPlanets.h"
#include "AssistantPanel.h"
#include "DrummerStrip.h"
#include "aurora/analysis/ClipAnalysisStore.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace aurora::desktop
{

/** One audio clip as the analysis panel shows it. */
struct AnalysisRow
{
    juce::uint64 clipId = 0;
    juce::String clipName;
    juce::String trackName;
    double lengthSeconds = 0.0;
    analysis::ClipAnalysis analysis;
};

struct AnalysisContent
{
    std::vector<AnalysisRow> rows;   ///< every audio clip, in track order
    double projectTempoBpm = 120.0;
    juce::uint64 selectedClipId = 0; ///< highlighted (the clip selected in Arrange)
};

/** Text for a tempo / key result, e.g. "128.0 BPM", "A minor", "No clear beat". */
juce::String describeTempo (const analysis::ClipAnalysis&);
juce::String describeKey (const analysis::ClipAnalysis&);

/** AI Studio's "Music Analysis" panel (M5b): every audio clip with its tempo
    and key, an Analyse button per clip and Analyse All, and "Use Tempo",
    which offers the detected tempo, its double and its half as the project
    tempo. Only shows content; the callbacks go to AppController, which runs
    the analysis in the background and changes the tempo with a command. */
class AnalysisPanel final : public juce::Component
{
public:
    AnalysisPanel();
    ~AnalysisPanel() override;

    void setContent (AnalysisContent);
    const AnalysisContent& getContent() const noexcept   { return content; }

    std::function<void (juce::uint64 clipId)> onAnalyse;
    std::function<void()> onAnalyseAll;
    std::function<void (double bpm)> onUseTempo;

    /** The tempos "Use Tempo" offers for a result: detected, x2, /2 (those
        inside the project's 20-999 BPM range). Empty without a tempo. */
    static std::vector<double> tempoChoices (const analysis::ClipAnalysis&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class Row;
    void rebuildRows();

    AnalysisContent content;
    juce::TextButton analyseAllButton { "Analyse All" };
    juce::Viewport viewport;
    juce::Component rowHolder;
    std::vector<std::unique_ptr<Row>> rows;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AnalysisPanel)
};

/** The AI Studio workspace: a sky where every AI is a planet, the settings of
    the planet the user picked, then the drummer and the analysis panel. */
class AIStudioView final : public juce::Component
{
public:
    AIStudioView();

    AnalysisPanel& getAnalysisPanel() noexcept   { return analysisPanel; }
    DrummerStrip& getDrummerStrip() noexcept     { return drummerStrip; }

    AgentSky& getSky() noexcept                  { return sky; }

    /** The settings of the picked AI; hidden while none is picked. */
    void setSettingsPanel (std::unique_ptr<AssistantPanel>);
    /** Picks a planet by id and shows its settings; an empty id closes them. */
    void pickAgent (const juce::String& id);

    /** The planets, and which AIs can be put on one. `givenName` tells what the
        user typed for a planet (empty: nothing). */
    void setAgents (std::vector<AgentInfo>, std::vector<AssistantPanel::AiChoice>, std::function<juce::String (const juce::String& id)> givenName);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    DrummerStrip drummerStrip;
    AnalysisPanel analysisPanel;
    AgentSky sky;
    std::unique_ptr<AssistantPanel> settings;
    juce::String pickedAgent;
    std::vector<AgentInfo> agents;
    std::vector<AssistantPanel::AiChoice> choices;
    std::function<juce::String (const juce::String&)> givenName;
    void showPicked();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AIStudioView)
};

} // namespace aurora::desktop
