// SPDX-License-Identifier: AGPL-3.0-only
#include "AssistantPanel.h"

#include "aurora/agent/CloudModel.h"

#include "Theme.h"

#include <utility>

namespace aurora::desktop
{

namespace
{
    constexpr int margin = 24;
    constexpr int rowHeight = 32;
}

AssistantPanel::AssistantPanel()
{
    const auto zh = [] (const char* utf8) { return juce::String::fromUTF8 (utf8); };
    nameLabel.setText (zh ("名字"), juce::dontSendNotification);
    aiLabel.setText (zh ("放上去的 AI"), juce::dontSendNotification);
    for (auto* l : { &nameLabel, &aiLabel })
        l->setColour (juce::Label::textColourId, theme::dimText);
    nameBox.setFont (juce::FontOptions (15.0f));
    nameBox.setIndents (8, 6);
    nameBox.setInputRestrictions (24);
    nameBox.setTitle (zh ("星球的名字"));
    nameBox.onReturnKey = [this] { nameEdited(); };
    nameBox.onFocusLost = [this] { nameEdited(); };
    aiBox.setTitle (zh ("放上去的 AI"));
    aiBox.onChange = [this]
    {
        const auto i = (size_t) juce::jmax (0, aiBox.getSelectedItemIndex());
        if (i < choices.size() && choices[i].ai != shown.ai && onPlanetAiChosen)
            onPlanetAiChosen (shown.id, juce::String (choices[i].ai));
    };
    removeButton.onClick = [this] { if (onPlanetRemoved) onPlanetRemoved (juce::String (shown.id)); };

    hint.setFont (juce::FontOptions (14.0f));
    hint.setColour (juce::Label::textColourId, theme::dimText);

    message.setFont (juce::FontOptions (14.0f));
    message.setJustificationType (juce::Justification::centredLeft);

    mcpToggle.setColour (juce::ToggleButton::textColourId, theme::text);
    mcpToggle.setTooltip ("Lets AI apps that support MCP (Claude Desktop, OpenCode, ...) read this project and propose changes. "
                          "Every change waits for your Apply, unless you let them act by themselves.");
    mcpToggle.onClick = [this] { if (onMcpToggled) onMcpToggled (mcpToggle.getToggleState()); };
    autoApplyToggle.setColour (juce::ToggleButton::textColourId, theme::text);
    autoApplyToggle.setTooltip (zh ("AI 应用可以直接改这个专案、播放和停止，每一步都能撤销。开新档、开旧档、存档和汇出还是会先问你。"));
    autoApplyToggle.onClick = [this] { if (onAutoApplyToggled) onAutoApplyToggled (autoApplyToggle.getToggleState()); };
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

    for (auto* c : std::initializer_list<juce::Component*> { &nameLabel, &nameBox, &aiLabel, &aiBox, &removeButton, &hint, &message, &mcpToggle, &autoApplyToggle, &copySetupButton, &mcpStatus,
                                                             &localModelStatus, &localModelButton,
                                                             &cloudToggle, &cloudKey, &cloudModel, &cloudLimit, &cloudLimitLabel, &cloudStatus })
        addAndMakeVisible (c);

    clearPreview();
    setUndoEnabled (false);
    updateVisibility();
}

void AssistantPanel::showPlanet (const AgentInfo& planet, const std::vector<AiChoice>& ais, const juce::String& givenName)
{
    const bool samePlanet = shown.id == planet.id;
    if (! samePlanet)
        message.setText ({}, juce::dontSendNotification);
    shown = planet;
    choices = ais;

    if (! (samePlanet && nameBox.hasKeyboardFocus (true)))   // never under the user's fingers
        nameBox.setText (givenName, juce::dontSendNotification);
    nameBox.setTextToShowWhenEmpty (juce::String::fromUTF8 ("取个名字"), theme::dimText);

    aiBox.clear (juce::dontSendNotification);
    for (size_t i = 0; i < choices.size(); ++i)
    {
        aiBox.addItem (choices[i].name, (int) i + 1);
        if (choices[i].ai == shown.ai)
            aiBox.setSelectedItemIndex ((int) i, juce::dontSendNotification);
    }

    const auto* text = shown.ai.isEmpty() ? "先选一个 AI 放上去，再给它取名字。接上以后，它也会出现在首页。"
                     : shown.ai == "brain" ? "大脑是你电脑上的另一个程序。先开 AURORA，再开大脑，它会自己接上。声音只在这台电脑里传。"
                     : shown.ai == "local" ? "在这台电脑上跑，不用网络，也不花钱。"
                     : shown.ai == "cloud" ? "用你自己的 API key，按用量付费。只送出文字和轨道资讯，不送声音。"
                     : "支援 MCP 的 AI 都能接，例如 Claude Desktop、Codex、OpenCode。打开开关，复制设定，贴到那个 AI 的 MCP 设定里。";
    hint.setText (juce::String::fromUTF8 (text), juce::dontSendNotification);
    updateVisibility();
    resized();
}

void AssistantPanel::nameEdited()
{
    if (onPlanetNamed && shown.id.isNotEmpty())
        onPlanetNamed (juce::String (shown.id), nameBox.getText());
}

void AssistantPanel::enterName (const juce::String& name)
{
    nameBox.setText (name, juce::dontSendNotification);
    nameEdited();
}

void AssistantPanel::chooseAi (const juce::String& ai)
{
    for (size_t i = 0; i < choices.size(); ++i)
        if (choices[i].ai == ai)
        {
            aiBox.setSelectedItemIndex ((int) i, juce::sendNotificationSync);
            return;
        }
}

void AssistantPanel::updateVisibility()
{
    const bool local = shown.ai == "local", cloud = shown.ai == "cloud", apps = shown.ai.startsWith ("app");
    for (auto* c : std::initializer_list<juce::Component*> { &mcpToggle, &autoApplyToggle, &copySetupButton, &mcpStatus })
        c->setVisible (apps);
    for (auto* c : std::initializer_list<juce::Component*> { &cloudToggle, &cloudKey, &cloudModel, &cloudLimit, &cloudLimitLabel, &cloudStatus })
        c->setVisible (cloud);
    localModelStatus.setVisible (local);
    localModelButton.setVisible (local && localModelButton.getButtonText().isNotEmpty());
}

void AssistantPanel::triggerSuggestedCommand()
{
    if (hasSuggestedCommand())
    {
        requestText = answerCommand;
        requestPreview();
    }
}

void AssistantPanel::requestPreview()
{
    answerCommand = {};
    lastAnswer.clear();
    if (onPreview)
        onPreview (requestText.trim());
}

void AssistantPanel::showPreview (const AssistantPreview& p)
{
    preview = p;
    thinking = false;
    lastAnswer.clear();
    answerCommand = {};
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
    showMessage (juce::String::fromUTF8 ("回答完成。"), false);
}

void AssistantPanel::clearPreview()
{
    preview = {};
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
    stateChanged();
}

void AssistantPanel::setUndoEnabled (bool enabled)
{
    if (std::exchange (undoEnabled, enabled) != enabled)
        stateChanged();
}

void AssistantPanel::setRequestText (const juce::String& text)
{
    requestText = text;
}

void AssistantPanel::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
}

void AssistantPanel::resized()
{
    auto area = getLocalBounds().reduced (margin, 12);
    auto top = area.removeFromTop (rowHeight);
    nameLabel.setBounds (top.removeFromLeft (44));
    nameBox.setBounds (top.removeFromLeft (180).reduced (0, 1));
    top.removeFromLeft (16);
    aiLabel.setBounds (top.removeFromLeft (90));
    aiBox.setBounds (top.removeFromLeft (200).reduced (0, 1));
    removeButton.setBounds (top.removeFromRight (90).reduced (0, 2));
    area.removeFromTop (4);
    hint.setBounds (area.removeFromTop (24));
    area.removeFromTop (6);
    auto row = area.removeFromTop (rowHeight);
    auto statusRow = area.removeFromTop (24);
    message.setBounds (area.removeFromTop (24));

    if (shown.ai == "local")
    {
        if (localModelButton.isVisible())
            localModelButton.setBounds (row.removeFromLeft (190).reduced (0, 2));
        localModelStatus.setBounds (statusRow);
    }
    else if (shown.ai == "cloud")
    {
        cloudToggle.setBounds (row.removeFromLeft (130));
        cloudKey.setBounds (row.removeFromLeft (200).reduced (0, 3));
        row.removeFromLeft (8);
        cloudModel.setBounds (row.removeFromLeft (160).reduced (0, 3));
        row.removeFromLeft (8);
        cloudLimit.setBounds (row.removeFromLeft (60).reduced (0, 3));
        cloudLimitLabel.setBounds (row.removeFromLeft (60));
        cloudStatus.setBounds (statusRow);
    }
    else
    {
        mcpToggle.setBounds (row.removeFromLeft (190));
        copySetupButton.setBounds (row.removeFromLeft (110).reduced (0, 2));
        row.removeFromLeft (12);
        autoApplyToggle.setBounds (row.removeFromLeft (260));
        mcpStatus.setBounds (statusRow);
    }
}

} // namespace aurora::desktop
