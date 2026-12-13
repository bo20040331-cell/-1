// SPDX-License-Identifier: AGPL-3.0-only
#include "AssistantPanel.h"

#include "Theme.h"

namespace aurora::desktop
{

namespace
{
    constexpr int margin = 24;
    constexpr int rowHeight = 32;
    constexpr int stepHeight = 26;
}

AssistantPanel::AssistantPanel()
{
    title.setText ("AI Assistant", juce::dontSendNotification);
    title.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    title.setColour (juce::Label::textColourId, theme::text);

    hint.setText ("Type what AURORA should do. You see every step first; nothing changes until you press Apply, "
                  "and one Undo takes the whole change back.", juce::dontSendNotification);
    hint.setFont (juce::FontOptions (14.0f));
    hint.setColour (juce::Label::textColourId, theme::dimText);

    examples.setFont (juce::FontOptions (13.0f));
    examples.setJustificationType (juce::Justification::topLeft);
    examples.setColour (juce::Label::textColourId, theme::dimText);

    message.setFont (juce::FontOptions (14.0f));
    message.setJustificationType (juce::Justification::centredLeft);

    input.setTextToShowWhenEmpty (juce::String::fromUTF8 ("e.g. 把第二轨静音，然后把速度设为 90  /  mute track 2 and set the tempo to 90"), theme::dimText);
    input.setFont (juce::FontOptions (16.0f));
    input.setIndents (8, 7);
    input.onReturnKey = [this] { requestPreview(); };
    input.setTitle ("Assistant request");

    previewButton.onClick = [this] { requestPreview(); };
    applyButton.onClick = [this] { if (onApply) onApply(); };
    cancelButton.onClick = [this] { if (onCancel) onCancel(); };
    undoButton.onClick = [this] { if (onUndo) onUndo(); };

    applyButton.setColour (juce::TextButton::buttonColourId, theme::accent.withAlpha (0.35f));

    mcpToggle.setColour (juce::ToggleButton::textColourId, theme::text);
    mcpToggle.setTooltip ("Lets AI apps that support MCP (Claude Desktop, OpenCode, ...) read this project and propose changes. "
                          "Every change still waits for your Apply here.");
    mcpToggle.onClick = [this] { if (onMcpToggled) onMcpToggled (mcpToggle.getToggleState()); };
    copySetupButton.setTooltip ("Copies the settings to paste into the AI app's MCP configuration");
    copySetupButton.onClick = [this] { if (onCopyMcpSetup) onCopyMcpSetup(); };
    localModelStatus.setFont (juce::FontOptions (13.0f));
    localModelStatus.setColour (juce::Label::textColourId, theme::dimText);
    localModelButton.onClick = [this] { if (onLocalModelButton) onLocalModelButton(); };
    mcpStatus.setFont (juce::FontOptions (13.0f));
    mcpStatus.setColour (juce::Label::textColourId, theme::dimText);

    for (auto* c : std::initializer_list<juce::Component*> { &title, &hint, &examples, &message, &input,
                                                             &previewButton, &applyButton, &cancelButton, &undoButton,
                                                             &mcpToggle, &copySetupButton, &mcpStatus,
                                                             &localModelStatus, &localModelButton })
        addAndMakeVisible (c);

    clearPreview();
    setUndoEnabled (false);
}

void AssistantPanel::requestPreview()
{
    if (onPreview)
        onPreview (input.getText().trim());
}

void AssistantPanel::showPreview (const AssistantPreview& p)
{
    preview = p;
    thinking = false;
    previewButton.setEnabled (true);
    applyButton.setEnabled (hasPreview());
    cancelButton.setEnabled (hasPreview());
    repaint();
}

void AssistantPanel::clearPreview()
{
    preview = {};
    applyButton.setEnabled (false);
    cancelButton.setEnabled (thinking);
    repaint();
}

void AssistantPanel::showMessage (const juce::String& text, bool isError)
{
    message.setColour (juce::Label::textColourId, isError ? theme::error : theme::accent);
    message.setText (text, juce::dontSendNotification);
}

void AssistantPanel::setMcpState (bool enabled, const juce::String& status)
{
    mcpToggle.setToggleState (enabled, juce::dontSendNotification);
    copySetupButton.setEnabled (enabled);
    mcpStatus.setText (status, juce::dontSendNotification);
}

void AssistantPanel::setLocalModelState (const juce::String& status, const juce::String& buttonText)
{
    localModelStatus.setText (status, juce::dontSendNotification);
    localModelStatus.setVisible (status.isNotEmpty());
    localModelButton.setButtonText (buttonText);
    localModelButton.setVisible (status.isNotEmpty() && buttonText.isNotEmpty());
    resized();
}

void AssistantPanel::setThinking (bool isThinking)
{
    thinking = isThinking;
    previewButton.setEnabled (! thinking);
    applyButton.setEnabled (! thinking && hasPreview());
    cancelButton.setEnabled (thinking || hasPreview());
}

void AssistantPanel::setUndoEnabled (bool enabled)
{
    undoButton.setEnabled (enabled);
}

void AssistantPanel::setExamples (const juce::StringArray& lines)
{
    examples.setText (lines.joinIntoString ("\n"), juce::dontSendNotification);
}

void AssistantPanel::setRequestText (const juce::String& text)
{
    input.setText (text, juce::dontSendNotification);
}

void AssistantPanel::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    g.setColour (theme::panel);
    g.fillRoundedRectangle (stepsArea.toFloat(), 6.0f);
    g.setColour (theme::outline);
    g.drawRoundedRectangle (stepsArea.toFloat().reduced (0.5f), 6.0f, 1.0f);

    auto area = stepsArea.reduced (14, 10);

    if (! hasPreview())
    {
        g.setColour (theme::dimText);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText ("The steps appear here before anything changes.", area, juce::Justification::centred);
        return;
    }

    g.setColour (theme::text);
    g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    g.drawText ("Plan: " + preview.summary, area.removeFromTop (stepHeight), juce::Justification::centredLeft, true);

    g.setFont (juce::FontOptions (15.0f));
    int number = 0;

    for (const auto& step : preview.steps)
    {
        if (area.getHeight() < stepHeight)
        {
            g.setColour (theme::dimText);
            g.drawText ("...", area, juce::Justification::topLeft);
            break;
        }

        auto row = area.removeFromTop (stepHeight);
        g.setColour (theme::accent);
        g.drawText (juce::String (++number) + ".", row.removeFromLeft (30), juce::Justification::centredLeft);
        g.setColour (theme::text);

        auto text = step.text;
        if (step.checkedWhenRun)
            text += "   (checked when it runs: it needs an earlier step)";

        // The command always comes first; the plan's own words only after it.
        const auto font = juce::Font (juce::FontOptions (15.0f));
        const auto textWidth = juce::jmin (row.getWidth(), juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, text)) + 4);
        g.drawText (text, row.removeFromLeft (textWidth), juce::Justification::centredLeft, true);

        if (step.explanation.isNotEmpty() && step.explanation != step.text && row.getWidth() > 40)
        {
            g.setColour (theme::dimText);
            g.drawText ("  " + step.explanation, row, juce::Justification::centredLeft, true);
        }
    }
}

void AssistantPanel::resized()
{
    auto area = getLocalBounds().reduced (margin);
    area = area.withSizeKeepingCentre (juce::jmin (area.getWidth(), 900), area.getHeight());

    title.setBounds (area.removeFromTop (34));
    hint.setBounds (area.removeFromTop (24));
    area.removeFromTop (10);

    auto inputRow = area.removeFromTop (rowHeight + 4);
    previewButton.setBounds (inputRow.removeFromRight (110));
    inputRow.removeFromRight (8);
    input.setBounds (inputRow);

    examples.setBounds (area.removeFromTop (40));
    area.removeFromTop (8);

    if (localModelStatus.isVisible())
    {
        auto modelRow = area.removeFromBottom (rowHeight);
        if (localModelButton.isVisible())
        {
            localModelButton.setBounds (modelRow.removeFromLeft (190).reduced (0, 3));
            modelRow.removeFromLeft (12);
        }
        localModelStatus.setBounds (modelRow);
        area.removeFromBottom (4);
    }

    auto mcpRow = area.removeFromBottom (rowHeight);
    mcpToggle.setBounds (mcpRow.removeFromLeft (190));
    copySetupButton.setBounds (mcpRow.removeFromLeft (110).reduced (0, 3));
    mcpRow.removeFromLeft (12);
    mcpStatus.setBounds (mcpRow);
    area.removeFromBottom (10);

    auto buttons = area.removeFromBottom (rowHeight);
    message.setBounds (area.removeFromBottom (30));
    area.removeFromBottom (6);

    applyButton.setBounds (buttons.removeFromLeft (110));
    buttons.removeFromLeft (8);
    cancelButton.setBounds (buttons.removeFromLeft (110));
    undoButton.setBounds (buttons.removeFromRight (150));

    stepsArea = area;
}

} // namespace aurora::desktop
