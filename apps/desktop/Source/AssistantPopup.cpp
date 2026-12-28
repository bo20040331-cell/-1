// SPDX-License-Identifier: AGPL-3.0-only
#include "AssistantPopup.h"
#include "Theme.h"

namespace aurora::desktop
{
namespace { juce::String zh (const char* utf8) { return juce::String::fromUTF8 (utf8); } }

AssistantPopup::AssistantPopup (AssistantPanel& p) : panel (p)
{
    asked.setFont (juce::FontOptions (15.0f));
    asked.setColour (juce::Label::textColourId, theme::text);
    asked.setColour (juce::Label::backgroundColourId, theme::buttonPressed);
    asked.setMinimumHorizontalScale (1.0f);

    reply.setMultiLine (true, true);
    reply.setReadOnly (true);
    reply.setCaretVisible (false);
    reply.setFont (juce::FontOptions (15.0f));
    reply.setIndents (10, 8);
    reply.setColour (juce::TextEditor::backgroundColourId, theme::button);
    reply.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    reply.setColour (juce::TextEditor::textColourId, theme::text);

    input.setFont (juce::FontOptions (15.0f));
    input.setIndents (8, 8);
    input.setTextToShowWhenEmpty (zh ("想做什么，或想问什么"), theme::dimText);
    input.setTitle (zh ("跟 AURORA 说"));
    input.onReturnKey = [this] { submit (input.getText()); };
    input.onEscapeKey = [this] { if (onClose) onClose(); };

    applyButton.setButtonText (zh ("套用"));
    applyButton.setColour (juce::TextButton::buttonColourId, theme::wine);
    applyButton.onClick = [this] { if (panel.onApply) panel.onApply(); };
    notNowButton.onClick = [this] { if (panel.onCancel) panel.onCancel(); };
    doItButton.setButtonText (zh ("帮我做"));
    doItButton.onClick = [this] { panel.triggerSuggestedCommand(); };
    sourceButton.setButtonText (zh ("用浏览器打开出处"));
    sourceButton.onClick = [this] { juce::URL (panel.getSource()).launchInDefaultBrowser(); };
    undoButton.setButtonText (zh ("撤销 AI 修改"));
    undoButton.onClick = [this] { if (panel.onUndo) panel.onUndo(); };
    sendButton.setButtonText (zh ("发送"));
    sendButton.onClick = [this] { submit (input.getText()); };
    micButton.setTitle (zh ("用说的"));
    micButton.onClick = [this] { if (onMicrophone) onMicrophone(); };
    setVoice (false, false, 0.0f, {});
    closeButton.setButtonText (zh ("×"));
    closeButton.setTitle (zh ("关闭"));
    closeButton.onClick = [this] { if (onClose) onClose(); };

    for (auto* c : std::initializer_list<juce::Component*> { &asked, &reply, &input, &sendButton, &closeButton, &micButton })
        addAndMakeVisible (c);
    addChildComponent (applyButton);
    addChildComponent (notNowButton);
    addChildComponent (doItButton);
    addChildComponent (sourceButton);
    addChildComponent (undoButton);
    refresh();
}

void AssistantPopup::open()
{
    refresh();
    setVisible (true);
    toFront (false);
    if (isShowing())
        input.grabKeyboardFocus();
}

void AssistantPopup::submit (const juce::String& request)
{
    const auto text = request.trim();
    if (text.isEmpty() || panel.isThinking())
        return;

    asked.setText (text, juce::dontSendNotification);
    input.clear();
    fresh = false;
    panel.setRequestText (text);
    panel.submit();
}

void AssistantPopup::setStatus (const juce::String& words)
{
    if (status == words)
        return;
    status = words;
    repaint();
}

void AssistantPopup::setWho (const juce::String& name)
{
    if (std::exchange (who, name) != name)
        repaint();
}

void AssistantPopup::startOver()
{
    asked.setText ({}, juce::dontSendNotification);
    fresh = true;
    refresh();
}

void AssistantPopup::setAsked (const juce::String& words)
{
    asked.setText (words, juce::dontSendNotification);
    fresh = false;
    refresh();
}

void AssistantPopup::setVoice (bool possible, bool on, float level, const juce::String& doing)
{
    const bool moved = voiceOn != on || voiceLine.isEmpty() != doing.isEmpty();
    micButton.setButtonText (zh (on ? "停" : "用说的"));
    micButton.setAlpha (possible ? 1.0f : 0.5f);
    micButton.setColour (juce::TextButton::buttonColourId, on ? theme::wine : theme::button);
    voiceOn = on;
    voiceLevel = level;
    voiceLine = doing;
    if (moved)
    {
        resized();
        repaint();
    }
    repaint (voiceArea);
}

void AssistantPopup::visibilityChanged()
{
    if (! isVisible() && onClosed)
        onClosed();
}

void AssistantPopup::refresh()
{
    juce::String text;
    if (panel.isThinking())
    {
        text = panel.getMessage().isNotEmpty() ? panel.getMessage() : zh ("让我想一下……");
    }
    else if (panel.hasPreview())
    {
        const auto& from = panel.getPreview().from;
        text = from.isNotEmpty() ? from + zh (" 想这样做：") : zh ("我打算这样做：");
        int number = 0;
        for (const auto& step : panel.getPreview().steps)
        {
            text << "\n" << ++number << ". " << step.text;
            if (step.explanation.isNotEmpty())
                text << zh ("（") << step.explanation << zh ("）");
        }
        if (panel.getPreview().plain.isNotEmpty())   // Aurora's own part: nine technical steps, said in plain words
            text = panel.getPreview().plain;
        text << zh ("\n要套用吗？");
    }
    else
    {
        text = fresh ? juce::String() : panel.getLastAnswer().isNotEmpty() ? panel.getLastAnswer() : panel.getMessage();
        if (text.isEmpty())
            text = zh ("我在。可以问我怎么用，也可以直接叫我改，改之前会先问你。");
    }
    if (reply.getText() != text)
        reply.setText (text, juce::dontSendNotification);

    asked.setVisible (asked.getText().isNotEmpty());
    applyButton.setVisible (panel.hasPreview() && ! panel.isThinking());
    notNowButton.setVisible (panel.hasPreview() || panel.isThinking());
    notNowButton.setButtonText (zh (panel.isThinking() ? "停下" : "先不要"));
    const bool idle = ! panel.hasPreview() && ! panel.isThinking();
    doItButton.setVisible (idle && panel.hasSuggestedCommand());
    doItButton.setButtonText (zh (panel.suggestsLookup() ? "上网查" : "帮我做"));
    sourceButton.setVisible (idle && panel.getSource().isNotEmpty());
    undoButton.setVisible (idle && panel.isUndoEnabled());
    sendButton.setEnabled (! panel.isThinking());
    resized();
}

bool AssistantPopup::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey)
        return false;
    if (onClose)
        onClose();
    return true;
}

void AssistantPopup::paint (juce::Graphics& g)
{
    const auto box = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (theme::panelRaised);
    g.fillRoundedRectangle (box, 14.0f);
    g.setColour (theme::outline);
    g.drawRoundedRectangle (box, 14.0f, 1.0f);

    g.setColour (theme::dimText);
    g.setFont (juce::FontOptions (14.0f));
    g.drawFittedText (status.isEmpty() ? who : who + zh (" · ") + status, getLocalBounds().removeFromTop (36).withTrimmedLeft (16).withTrimmedRight (44), juce::Justification::centredLeft, 1, 0.8f);

    if (voiceLine.isNotEmpty())
    {
        auto line = voiceArea;
        if (voiceOn)
        {
            const auto bar = line.removeFromBottom (6).toFloat();
            g.setColour (theme::button);
            g.fillRoundedRectangle (bar, 3.0f);
            g.setColour (theme::accent);
            g.fillRoundedRectangle (bar.withWidth (juce::jmax (6.0f, bar.getWidth() * juce::jlimit (0.0f, 1.0f, voiceLevel))), 3.0f);
        }
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (14.0f));
        g.drawFittedText (voiceLine, line, juce::Justification::centredLeft, 2, 0.8f);
    }
}

void AssistantPopup::resized()
{
    auto area = getLocalBounds().reduced (12);
    closeButton.setBounds (area.removeFromTop (24).removeFromRight (28));
    area.removeFromTop (6);

    auto inputRow = area.removeFromBottom (36);
    sendButton.setBounds (inputRow.removeFromRight (56));
    inputRow.removeFromRight (6);
    micButton.setBounds (inputRow.removeFromRight (72));
    inputRow.removeFromRight (6);
    input.setBounds (inputRow);
    area.removeFromBottom (8);
    voiceArea = voiceLine.isEmpty() ? juce::Rectangle<int>() : area.removeFromBottom (voiceOn ? 40 : 34);
    if (! voiceArea.isEmpty())
        area.removeFromBottom (6);

    if (applyButton.isVisible() || notNowButton.isVisible() || doItButton.isVisible() || sourceButton.isVisible() || undoButton.isVisible())
    {
        auto buttons = area.removeFromBottom (36);
        if (applyButton.isVisible())
        {
            applyButton.setBounds (buttons.removeFromLeft (100));
            buttons.removeFromLeft (8);
        }
        if (notNowButton.isVisible())
            notNowButton.setBounds (buttons.removeFromLeft (100));
        if (doItButton.isVisible())
            doItButton.setBounds (buttons.removeFromLeft (100));
        if (sourceButton.isVisible())
            sourceButton.setBounds (buttons.removeFromLeft (150));
        if (undoButton.isVisible())
            undoButton.setBounds (buttons.removeFromRight (120));
        area.removeFromBottom (8);
    }
    if (asked.isVisible())
    {
        asked.setBounds (area.removeFromTop (32).withTrimmedLeft (36));
        area.removeFromTop (8);
    }
    reply.setBounds (area);
}
} // namespace aurora::desktop
