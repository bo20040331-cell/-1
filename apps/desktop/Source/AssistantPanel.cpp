// SPDX-License-Identifier: AGPL-3.0-only
#include "AssistantPanel.h"

#include "aurora/agent/CloudModel.h"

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
    title.setText (juce::String::fromUTF8 ("AI 助手"), juce::dontSendNotification);
    title.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    title.setColour (juce::Label::textColourId, theme::text);

    hint.setText (juce::String::fromUTF8 ("输入要做的事或想问的问题，按 Enter。改动要你按「确认执行」才生效，可一键撤销。"),
                  juce::dontSendNotification);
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
    conversation.setMultiLine (true, true);
    conversation.setReadOnly (true);
    conversation.setScrollbarsShown (true);
    conversation.setFont (juce::FontOptions (14.0f));
    conversation.setColour (juce::TextEditor::backgroundColourId, theme::panel);
    conversation.setColour (juce::TextEditor::textColourId, theme::text);
    conversation.setText (juce::String::fromUTF8 ("助手：可以问我怎么使用 AURORA，也可以输入要执行的指令。"), juce::dontSendNotification);

    previewButton.onClick = [this] { requestPreview(); };
    applyButton.onClick = [this] { if (onApply) onApply(); };
    cancelButton.onClick = [this] { if (onCancel) onCancel(); };
    undoButton.onClick = [this] { if (onUndo) onUndo(); };
    answerCommandButton.onClick = [this]
    {
        if (answerCommand.isNotEmpty())
        {
            input.setText (answerCommand, juce::dontSendNotification);
            requestPreview();
        }
    };

    applyButton.setColour (juce::TextButton::buttonColourId, theme::wine);

    mcpToggle.setColour (juce::ToggleButton::textColourId, theme::text);
    mcpToggle.setTooltip ("Lets AI apps that support MCP (Claude Desktop, OpenCode, ...) read this project and propose changes. "
                          "Every change still waits for your Apply here.");
    mcpToggle.onClick = [this] { if (onMcpToggled) onMcpToggled (mcpToggle.getToggleState()); };
    copySetupButton.setTooltip ("Copies the settings to paste into the AI app's MCP configuration");
    copySetupButton.onClick = [this] { if (onCopyMcpSetup) onCopyMcpSetup(); };
    localModelStatus.setFont (juce::FontOptions (13.0f));
    localModelStatus.setColour (juce::Label::textColourId, theme::dimText);
    localModelButton.onClick = [this] { if (onLocalModelButton) onLocalModelButton(); };
    cloudToggle.setColour (juce::ToggleButton::textColourId, theme::text);
    cloudToggle.setTooltip ("When neither the built-in rules nor the local model understand, ask a cloud model (Claude) "
                            "with your own API key. Sends only the sentence, the tool list and the project summary "
                            "(tempo, track names); never audio. You still see every step before Apply.");
    cloudToggle.onClick = [this] { cloudEdited(); };
    cloudKey.setPasswordCharacter ((juce::juce_wchar) 0x2022);
    cloudKey.setFont (juce::FontOptions (14.0f));
    cloudKey.setIndents (6, 5);
    cloudKey.setTitle ("Anthropic API key");
    cloudKey.onReturnKey = [this] { cloudEdited(); };
    cloudKey.onFocusLost = [this] { if (cloudKey.getText().isNotEmpty()) cloudEdited(); };
    cloudLimit.setInputRestrictions (5, "0123456789");
    cloudLimit.setFont (juce::FontOptions (14.0f));
    cloudLimit.setIndents (6, 5);
    cloudLimit.setJustification (juce::Justification::centredRight);
    cloudLimit.setTitle ("Cloud requests per month");
    cloudLimit.setTooltip ("Most cloud requests per calendar month; 0 stops them");
    cloudLimit.onReturnKey = [this] { cloudEdited(); };
    cloudLimit.onFocusLost = [this] { cloudEdited(); };
    {
        int id = 1;
        for (const auto& m : agent::cloud::selectableModels())
            cloudModel.addItem (juce::String::fromUTF8 (m.c_str()), id++);
    }
    cloudModel.setTitle ("Cloud model");
    cloudModel.setTooltip ("Which Claude model answers (your own key pays for it; smaller models cost less)");
    cloudModel.onChange = [this] { cloudEdited(); };
    cloudLimitLabel.setText ("/ month", juce::dontSendNotification);
    cloudLimitLabel.setFont (juce::FontOptions (13.0f));
    cloudLimitLabel.setColour (juce::Label::textColourId, theme::dimText);
    cloudStatus.setFont (juce::FontOptions (13.0f));
    cloudStatus.setColour (juce::Label::textColourId, theme::dimText);
    mcpStatus.setFont (juce::FontOptions (13.0f));
    mcpStatus.setColour (juce::Label::textColourId, theme::dimText);

    advancedButton.setButtonText (juce::String::fromUTF8 ("高级设置 \xe2\x96\xb8"));
    advancedButton.setTooltip ("Local model, cloud model and AI apps (MCP)");
    advancedButton.onClick = [this]
    {
        advancedOpen = ! advancedOpen;
        advancedButton.setButtonText (juce::String::fromUTF8 (advancedOpen ? "高级设置 \xe2\x96\xbe" : "高级设置 \xe2\x96\xb8"));
        updateVisibility();
        resized();
    };

    for (auto* c : std::initializer_list<juce::Component*> { &title, &hint, &examples, &message, &input, &conversation, &advancedButton,
                                                             &previewButton, &applyButton, &cancelButton, &undoButton, &answerCommandButton,
                                                             &mcpToggle, &copySetupButton, &mcpStatus,
                                                             &localModelStatus, &localModelButton,
                                                             &cloudToggle, &cloudKey, &cloudModel, &cloudLimit, &cloudLimitLabel, &cloudStatus })
        addAndMakeVisible (c);

    clearPreview();
    setUndoEnabled (false);
    updateVisibility();
}

void AssistantPanel::updateVisibility()
{
    examples.setVisible (false);   // the conversation explains what to type
    for (auto* c : std::initializer_list<juce::Component*> { &mcpToggle, &copySetupButton, &mcpStatus,
                                                             &cloudToggle, &cloudKey, &cloudModel, &cloudLimit, &cloudLimitLabel, &cloudStatus })
        c->setVisible (advancedOpen);
    const auto localStatus = localModelStatus.getText().isNotEmpty();
    localModelStatus.setVisible (advancedOpen && localStatus);
    localModelButton.setVisible (advancedOpen && localStatus && localModelButton.getButtonText().isNotEmpty());

    // Buttons appear only when they do something.
    applyButton.setVisible (applyButton.isEnabled());
    cancelButton.setVisible (cancelButton.isEnabled());
    undoButton.setVisible (undoButton.isEnabled());
}

void AssistantPanel::requestPreview()
{
    answerCommand = {};
    answerCommandButton.setVisible (false);
    conversation.moveCaretToEnd();
    conversation.setText (conversation.getText() + juce::String::fromUTF8 ("\n\n你：") + input.getText().trim(), juce::dontSendNotification);
    conversation.moveCaretToEnd();
    lastAnswer.clear();
    if (onPreview)
        onPreview (input.getText().trim());
}

void AssistantPanel::showPreview (const AssistantPreview& p)
{
    preview = p;
    juce::String entry = juce::String::fromUTF8 ("助手：步骤预览 — ") + p.summary;
    for (const auto& step : p.steps) entry += juce::String::fromUTF8 ("\n  • ") + step.text;
    conversation.setText (conversation.getText() + "\n\n" + entry, juce::dontSendNotification);
    conversation.moveCaretToEnd();
    thinking = false;
    previewButton.setEnabled (true);
    applyButton.setEnabled (hasPreview());
    cancelButton.setEnabled (hasPreview());
    lastAnswer.clear();
    updateVisibility();
    repaint();
    stateChanged();
}

void AssistantPanel::showAnswer (const juce::String& question, const juce::String& answer)
{
    showAnswer (question, answer, {});
}

void AssistantPanel::showAnswer (const juce::String& question, const juce::String& answer, const juce::String& suggestedCommand)
{
    juce::ignoreUnused (question);
    answerCommand = suggestedCommand;
    lastAnswer = answer;
    answerCommandButton.setVisible (answerCommand.isNotEmpty());
    conversation.setText (conversation.getText() + juce::String::fromUTF8 ("\n助手：") + answer, juce::dontSendNotification);
    conversation.moveCaretToEnd();
    showMessage (juce::String::fromUTF8 ("回答完成。"), false);
    resized();
}

void AssistantPanel::clearPreview()
{
    preview = {};
    applyButton.setEnabled (false);
    cancelButton.setEnabled (thinking);
    updateVisibility();
    repaint();
    stateChanged();
}

void AssistantPanel::showMessage (const juce::String& text, bool isError)
{
    message.setColour (juce::Label::textColourId, isError ? theme::error : theme::accent);
    message.setText (text, juce::dontSendNotification);
    stateChanged();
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
    localModelButton.setButtonText (buttonText);
    updateVisibility();
    resized();
}

void AssistantPanel::setCloudState (bool enabled, bool hasKey, int monthlyRequestLimit, const juce::String& status,
                                    const juce::String& model)
{
    if (model.isNotEmpty())
        for (int i = 0; i < cloudModel.getNumItems(); ++i)
            if (cloudModel.getItemText (i) == model)
                cloudModel.setSelectedItemIndex (i, juce::dontSendNotification);

    cloudToggle.setToggleState (enabled, juce::dontSendNotification);
    cloudKey.setTextToShowWhenEmpty (hasKey ? "Key saved (type to replace)" : "Your Anthropic API key", theme::dimText);
    if (! cloudLimit.hasKeyboardFocus (true))
        cloudLimit.setText (juce::String (monthlyRequestLimit), juce::dontSendNotification);
    cloudStatus.setText (status, juce::dontSendNotification);
}

void AssistantPanel::chooseCloudModel (const juce::String& model)
{
    for (int i = 0; i < cloudModel.getNumItems(); ++i)
        if (cloudModel.getItemText (i) == model)
            cloudModel.setSelectedItemIndex (i, juce::sendNotificationSync);
}

void AssistantPanel::cloudEdited()
{
    const auto key = cloudKey.getText().trim();
    cloudKey.clear();   // the key is not kept on screen
    if (onCloudChanged)
        onCloudChanged (cloudToggle.getToggleState(), key, cloudLimit.getText().getIntValue(), cloudModel.getText());
}

void AssistantPanel::setThinking (bool isThinking)
{
    thinking = isThinking;
    previewButton.setEnabled (! thinking);
    applyButton.setEnabled (! thinking && hasPreview());
    cancelButton.setEnabled (thinking || hasPreview());
    updateVisibility();
    stateChanged();
}

void AssistantPanel::setUndoEnabled (bool enabled)
{
    undoButton.setEnabled (enabled);
    updateVisibility();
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

    // The scrollable transcript is a child component over this conversation area.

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

    area.removeFromTop (4);

    if (advancedOpen)
    {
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

        auto cloudRow = area.removeFromBottom (rowHeight);
        cloudToggle.setBounds (cloudRow.removeFromLeft (130));
        cloudKey.setBounds (cloudRow.removeFromLeft (200).reduced (0, 3));
        cloudRow.removeFromLeft (8);
        cloudModel.setBounds (cloudRow.removeFromLeft (160).reduced (0, 3));
        cloudRow.removeFromLeft (8);
        cloudLimit.setBounds (cloudRow.removeFromLeft (60).reduced (0, 3));
        cloudLimitLabel.setBounds (cloudRow.removeFromLeft (60));
        cloudStatus.setBounds (cloudRow);
        area.removeFromBottom (4);

        auto mcpRow = area.removeFromBottom (rowHeight);
        mcpToggle.setBounds (mcpRow.removeFromLeft (190));
        copySetupButton.setBounds (mcpRow.removeFromLeft (110).reduced (0, 3));
        mcpRow.removeFromLeft (12);
        mcpStatus.setBounds (mcpRow);
        area.removeFromBottom (6);
    }

    advancedButton.setBounds (area.removeFromBottom (rowHeight).removeFromLeft (140).reduced (0, 3));
    area.removeFromBottom (8);

    auto buttons = area.removeFromBottom (rowHeight);
    answerCommandButton.setBounds (buttons.removeFromLeft (150));
    buttons.removeFromLeft (8);
    message.setBounds (area.removeFromBottom (30));
    area.removeFromBottom (6);

    applyButton.setBounds (buttons.removeFromLeft (110));
    buttons.removeFromLeft (8);
    cancelButton.setBounds (buttons.removeFromLeft (110));
    undoButton.setBounds (buttons.removeFromRight (150));

    stepsArea = area;
    conversation.setBounds (stepsArea.reduced (2));
}

} // namespace aurora::desktop
