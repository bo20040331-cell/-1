// SPDX-License-Identifier: AGPL-3.0-only
#include "AIStudioView.h"

#include "Theme.h"

#include <algorithm>

namespace aurora::desktop
{

using analysis::AnalysisStatus;
using analysis::ClipAnalysisState;

namespace
{
    constexpr int rowHeight = 34;
    constexpr double minProjectBpm = 20.0;    // ProjectSettings' tempo range
    constexpr double maxProjectBpm = 999.0;

    juce::String whyNot (AnalysisStatus s, const char* what)
    {
        switch (s)
        {
            case AnalysisStatus::ok:            return {};
            case AnalysisStatus::tooShort:      return "Too short";
            case AnalysisStatus::silent:        return "Silent";
            case AnalysisStatus::noClearResult: return juce::String ("No clear ") + what;
            case AnalysisStatus::cancelled:     return "Cancelled";
            case AnalysisStatus::invalidInput:  return "Unreadable audio";
        }
        return {};
    }

    juce::String formatLength (double seconds)
    {
        const auto total = juce::roundToInt (seconds);
        return juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
    }
}

juce::String describeTempo (const analysis::ClipAnalysis& a)
{
    switch (a.state)
    {
        case ClipAnalysisState::notAnalysed: return "-";
        case ClipAnalysisState::analysing:   return "Analysing...";
        case ClipAnalysisState::failed:      return "Failed";
        case ClipAnalysisState::done:        break;
    }
    if (a.tempo.status != AnalysisStatus::ok)
        return whyNot (a.tempo.status, "beat");
    return juce::String (a.tempo.bpm, 1) + " BPM";
}

juce::String describeKey (const analysis::ClipAnalysis& a)
{
    switch (a.state)
    {
        case ClipAnalysisState::notAnalysed: return "-";
        case ClipAnalysisState::analysing:   return "Analysing...";
        case ClipAnalysisState::failed:      return juce::String::fromUTF8 (a.error.c_str());
        case ClipAnalysisState::done:        break;
    }
    if (a.key.status != AnalysisStatus::ok)
        return whyNot (a.key.status, "key");
    return juce::String::fromUTF8 (a.key.name().c_str());
}

std::vector<double> AnalysisPanel::tempoChoices (const analysis::ClipAnalysis& a)
{
    std::vector<double> out;
    if (a.state != ClipAnalysisState::done || a.tempo.status != AnalysisStatus::ok)
        return out;

    // One decimal, as shown: the project gets exactly the number the user saw.
    for (const double factor : { 1.0, 2.0, 0.5 })
        if (const double bpm = std::round (a.tempo.bpm * factor * 10.0) / 10.0; bpm >= minProjectBpm && bpm <= maxProjectBpm)
            out.push_back (bpm);
    return out;
}

//==============================================================================
class AnalysisPanel::Row final : public juce::Component
{
public:
    Row (AnalysisPanel& p, const AnalysisRow& r, bool selected)
        : panel (p), row (r), isSelected (selected)
    {
        addAndMakeVisible (analyseButton);
        addAndMakeVisible (useTempoButton);

        analyseButton.setButtonText (row.analysis.state == ClipAnalysisState::notAnalysed ? "Analyse" : "Again");
        analyseButton.setEnabled (row.analysis.state != ClipAnalysisState::analysing);
        // Deferred: starting an analysis refreshes the panel, which rebuilds (deletes) this row.
        analyseButton.onClick = [safe = juce::Component::SafePointer<AnalysisPanel> (&panel), clip = row.clipId]
        {
            juce::MessageManager::callAsync ([safe, clip] { if (safe != nullptr && safe->onAnalyse) safe->onAnalyse (clip); });
        };

        useTempoButton.setEnabled (! tempoChoices (row.analysis).empty());
        useTempoButton.onClick = [this] { showTempoMenu(); };
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (isSelected ? theme::panelRaised.brighter (0.08f) : theme::panelRaised);
        g.fillRoundedRectangle (getLocalBounds().reduced (0, 2).toFloat(), 4.0f);

        auto area = getLocalBounds().reduced (10, 0);
        area.removeFromRight (190);   // buttons

        g.setFont (juce::FontOptions (14.0f));
        g.setColour (theme::text);
        g.drawText (row.clipName, area.removeFromLeft (220), juce::Justification::centredLeft, true);
        g.setColour (theme::dimText);
        g.drawText (row.trackName + "  " + formatLength (row.lengthSeconds), area.removeFromLeft (160),
                    juce::Justification::centredLeft, true);

        const bool failed = row.analysis.state == ClipAnalysisState::failed;
        g.setColour (failed ? theme::error : theme::accent);
        g.drawText (describeTempo (row.analysis), area.removeFromLeft (130), juce::Justification::centredLeft, true);
        g.drawText (describeKey (row.analysis), area, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (6, 6);
        useTempoButton.setBounds (area.removeFromRight (100));
        area.removeFromRight (6);
        analyseButton.setBounds (area.removeFromRight (76));
    }

    void showTempoMenu()
    {
        const auto choices = tempoChoices (row.analysis);
        juce::PopupMenu menu;
        const char* labels[] = { "", "  (double)", "  (half)" };
        int id = 1;
        for (const double factor : { 1.0, 2.0, 0.5 })
        {
            const double bpm = std::round (row.analysis.tempo.bpm * factor * 10.0) / 10.0;
            const bool allowed = std::find (choices.begin(), choices.end(), bpm) != choices.end();
            menu.addItem (id, "Set project tempo to " + juce::String (bpm, 1) + " BPM" + labels[id - 1], allowed);
            ++id;
        }

        juce::Component::SafePointer<AnalysisPanel> safe (&panel);
        const double detected = row.analysis.tempo.bpm;
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&useTempoButton), [safe, detected] (int chosen)
        {
            if (chosen <= 0 || safe == nullptr || ! safe->onUseTempo)
                return;
            const double factor = chosen == 1 ? 1.0 : chosen == 2 ? 2.0 : 0.5;
            safe->onUseTempo (std::round (detected * factor * 10.0) / 10.0);
        });
    }

private:
    AnalysisPanel& panel;
    AnalysisRow row;
    bool isSelected;
    juce::TextButton analyseButton, useTempoButton { "Use Tempo" };
};

//==============================================================================
AnalysisPanel::AnalysisPanel()
{
    addAndMakeVisible (analyseAllButton);
    analyseAllButton.onClick = [this] { if (onAnalyseAll) onAnalyseAll(); };

    viewport.setViewedComponent (&rowHolder, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
}

AnalysisPanel::~AnalysisPanel() = default;

void AnalysisPanel::setContent (AnalysisContent c)
{
    content = std::move (c);
    analyseAllButton.setEnabled (! content.rows.empty());
    rebuildRows();
    repaint();
}

void AnalysisPanel::rebuildRows()
{
    rows.clear();
    for (const auto& r : content.rows)
    {
        auto row = std::make_unique<Row> (*this, r, r.clipId == content.selectedClipId);
        rowHolder.addAndMakeVisible (*row);
        rows.push_back (std::move (row));
    }
    resized();
}

void AnalysisPanel::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    auto area = getLocalBounds().reduced (16, 12);
    auto header = area.removeFromTop (28);

    g.setColour (theme::text);
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText ("Music Analysis", header, juce::Justification::centredLeft);

    auto info = area.removeFromTop (22);
    g.setColour (theme::dimText);
    g.setFont (juce::FontOptions (13.0f));
    g.drawText ("Tempo and key of each audio clip, worked out on this computer. Project tempo: "
                  + juce::String (content.projectTempoBpm, 1) + " BPM",
                info, juce::Justification::centredLeft, true);

    if (content.rows.empty())
    {
        g.drawText ("No audio clips yet. Import or record audio in Arrange, then analyse it here.",
                    area.removeFromTop (60), juce::Justification::centred, true);
    }
}

void AnalysisPanel::resized()
{
    auto area = getLocalBounds().reduced (16, 12);
    auto header = area.removeFromTop (28);
    analyseAllButton.setBounds (header.removeFromRight (110).reduced (0, 2));
    area.removeFromTop (28);

    viewport.setBounds (area);
    const int width = juce::jmax (0, viewport.getMaximumVisibleWidth());
    rowHolder.setSize (width, (int) rows.size() * rowHeight);
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i]->setBounds (0, (int) i * rowHeight, width, rowHeight);
}

//==============================================================================
AIStudioView::AIStudioView()
{
    addAndMakeVisible (sky);
    addAndMakeVisible (drummerStrip);
    addAndMakeVisible (analysisPanel);
    sky.onSelected = [this] (const juce::String& id) { pickAgent (id == pickedAgent ? juce::String() : id); };
}

void AIStudioView::setSettingsPanel (std::unique_ptr<AssistantPanel> panel)
{
    settings = std::move (panel);
    addChildComponent (*settings);
    resized();
}

void AIStudioView::setAgents (std::vector<AgentInfo> newAgents, std::vector<AssistantPanel::AiChoice> newChoices,
                              std::function<juce::String (const juce::String&)> name)
{
    agents = std::move (newAgents);
    choices = std::move (newChoices);
    givenName = std::move (name);
    sky.setAgents (agents);
    showPicked();
}

void AIStudioView::pickAgent (const juce::String& id)
{
    pickedAgent = id;
    showPicked();
}

void AIStudioView::showPicked()
{
    const auto it = std::find_if (agents.begin(), agents.end(), [this] (const AgentInfo& a) { return a.id == pickedAgent; });
    if (it == agents.end())
        pickedAgent = {};
    sky.select (pickedAgent);
    if (settings == nullptr)
        return;
    // Only when something changed: this runs every second, maybe with the list open.
    if (it != agents.end() && (! settings->isVisible() || ! (settings->getShownPlanet() == *it)))
        settings->showPlanet (*it, choices, givenName ? givenName (it->id) : juce::String());
    if (settings->isVisible() != (it != agents.end()))
    {
        settings->setVisible (it != agents.end());
        resized();
    }
}

void AIStudioView::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
}

void AIStudioView::resized()
{
    auto area = getLocalBounds();
    // With the mixer open there is little room: the sky and the settings come first.
    const bool settingsOpen = settings != nullptr && settings->isVisible();
    const auto analysisHeight = juce::jlimit (90, 260, area.getHeight() / 4);
    analysisPanel.setVisible (area.getHeight() - DrummerStrip::height - analysisHeight
                                >= 150 + (settingsOpen ? AssistantPanel::settingsHeight : 0));
    if (analysisPanel.isVisible())
        analysisPanel.setBounds (area.removeFromBottom (analysisHeight));
    drummerStrip.setBounds (area.removeFromBottom (DrummerStrip::height));
    if (settingsOpen)
        settings->setBounds (area.removeFromBottom (AssistantPanel::settingsHeight));
    sky.setBounds (area);
}

} // namespace aurora::desktop
