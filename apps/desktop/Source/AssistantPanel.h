// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AgentPlanets.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace aurora::desktop
{

/** What the assistant proposes, as the orb's conversation shows it. */
struct AssistantPreview
{
    struct Step
    {
        juce::String text;                ///< what really runs (the command), always shown
        bool checkedWhenRun = false;   ///< depends on an earlier step; checked when it runs
        juce::String explanation;         ///< the plan's own words, shown after it, dimmed
    };

    juce::String plain;                  ///< the same in plain words, for the small popup (Aurora's own parts only)
    juce::String from;      ///< the AI app that proposes it; empty: the user asked for it here
    juce::String summary;
    std::vector<Step> steps;
};

/** The AI assistant's state (M6b) and the settings of the AIs. The conversation
    itself is the AssistantPopup above the orb; it sends through this class and
    follows it. What shows here, in AI Studio, is only the settings of the
    planet the user picked. The AppController turns the callbacks into Agent
    calls, so every change still goes through the Command API (AGENTS.md §6). */
class AssistantPanel final : public juce::Component
{
public:
    AssistantPanel();

    std::function<void (const juce::String& request)> onPreview;
    std::function<void()> onApply;
    std::function<void()> onCancel;
    std::function<void()> onUndo;
    /** The preview, message, answer or thinking state changed (AssistantPopup follows it). */
    std::function<void()> onStateChanged;
    /** "Allow AI apps (MCP)" was switched (by the user). */
    std::function<void (bool)> onMcpToggled;
    /** "Act by themselves" was switched (by the user). */
    std::function<void (bool)> onAutoApplyToggled;
    void setAutoApplyState (bool on)                       { autoApplyToggle.setToggleState (on, juce::dontSendNotification); }
    bool isAutoApplyOn() const                             { return autoApplyToggle.getToggleState(); }
    /** "Copy setup" was pressed. */
    std::function<void()> onCopyMcpSetup;

    /** M6e: the cloud model row. The stored key is never shown; `hasKey`
        only changes the hint in the key box. */
    void setCloudState (bool enabled, bool hasKey, int monthlyRequestLimit, const juce::String& status,
                        const juce::String& model = {});
    /** The user changed the cloud switch, typed a key (empty = keep the stored
        one) or changed the monthly limit. */
    std::function<void (bool enabled, const juce::String& newApiKey, int monthlyRequestLimit, const juce::String& model)> onCloudChanged;
    juce::String getCloudModel() const                     { return cloudModel.getText(); }
    /** Picks a model in the list as the user would (sends onCloudChanged). */
    void chooseCloudModel (const juce::String& model);
    bool isCloudEnabled() const                            { return cloudToggle.getToggleState(); }
    juce::String getCloudStatus() const                    { return cloudStatus.getText(); }

    /** While a language model works on a request: Cancel stays enabled, Preview is disabled. */
    void setThinking (bool);
    bool isThinking() const noexcept                       { return thinking; }

    /** Shows whether MCP clients may connect, and a short status line. */
    void setMcpState (bool enabled, const juce::String& status);
    bool isMcpEnabled() const                              { return mcpToggle.getToggleState(); }

    /** Shows the steps and enables Apply / Cancel. */
    void showPreview (const AssistantPreview&);
    /** Removes the steps and disables Apply / Cancel. */
    void clearPreview();
    bool hasPreview() const noexcept                       { return ! preview.steps.empty(); }
    const AssistantPreview& getPreview() const noexcept    { return preview; }

    /** One line under the steps: a result (accent colour) or an error (red). */
    void showMessage (const juce::String&, bool isError);
    void showAnswer (const juce::String& question, const juce::String& answer);
    /** `source`: the web page the answer comes from; opened only when the user presses its button. */
    void showAnswer (const juce::String& question, const juce::String& answer, const juce::String& suggestedCommand,
                     const juce::String& source = {});
    const juce::String& getSource() const noexcept         { return answerSource; }
    /** The answer to the last request, empty when that was no question. */
    const juce::String& getLastAnswer() const noexcept     { return lastAnswer; }
    juce::String getMessage() const                        { return message.getText(); }

    void setUndoEnabled (bool);
    bool isUndoEnabled() const noexcept                    { return undoEnabled; }

    /** The typed request (the smoke test types through this). */
    void setRequestText (const juce::String&);
    /** Sends the typed request, like the button and Enter. */
    void submit()                                          { requestPreview(); }
    juce::String getRequestText() const                    { return requestText; }
    /** The command that would do what the last answer explains, if any. */
    bool hasSuggestedCommand() const                       { return answerCommand.isNotEmpty(); }
    /** ... and that command would go online. */
    bool suggestsLookup() const                            { return answerCommand.startsWith (juce::String::fromUTF8 ("上网查：")); }
    void triggerSuggestedCommand();

    /** An AI that can be put on a planet: its key (PlanetList) and name. */
    struct AiChoice { juce::String ai, name; };
    /** Shows one planet: its name, the AI on it, and that AI's settings. */
    void showPlanet (const AgentInfo&, const std::vector<AiChoice>&, const juce::String& givenName);
    const AgentInfo& getShownPlanet() const noexcept       { return shown; }
    std::function<void (const juce::String& planet, const juce::String& name)> onPlanetNamed;
    std::function<void (const juce::String& planet, const juce::String& ai)> onPlanetAiChosen;
    std::function<void (const juce::String& planet)> onPlanetRemoved;
    /** Do what the user would do in the name box and the list. */
    void enterName (const juce::String&);
    void chooseAi (const juce::String& ai);
    static constexpr int settingsHeight = 176;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void requestPreview();
    void updateVisibility();

    void nameEdited();
    AgentInfo shown;
    std::vector<AiChoice> choices;
    juce::TextEditor nameBox;
    juce::ComboBox aiBox;
    juce::TextButton removeButton { juce::String::fromUTF8 ("移除星球") };
    juce::String requestText;
    bool undoEnabled = false;
    juce::Label nameLabel, aiLabel, hint, message, mcpStatus;
    juce::ToggleButton mcpToggle { "Allow AI apps (MCP)" };
    juce::ToggleButton autoApplyToggle { juce::String::fromUTF8 ("让它直接动手，不用每次问我") };
    juce::TextButton copySetupButton { "Copy setup" };
    void cloudEdited();
    juce::ToggleButton cloudToggle { "Cloud model" };
    juce::TextEditor cloudKey, cloudLimit;
    juce::ComboBox cloudModel;
    juce::Label cloudLimitLabel, cloudStatus;
    bool thinking = false;
    juce::String answerCommand, answerSource, lastAnswer;
    void stateChanged()                                    { if (onStateChanged) onStateChanged(); }
    AssistantPreview preview;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantPanel)
};

} // namespace aurora::desktop
