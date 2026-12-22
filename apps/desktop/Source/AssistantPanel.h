// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace aurora::desktop
{

/** What the assistant proposes, as the panel shows it. */
struct AssistantPreview
{
    struct Step
    {
        juce::String text;                ///< what really runs (the command), always shown
        bool checkedWhenRun = false;   ///< depends on an earlier step; checked when it runs
        juce::String explanation;         ///< the plan's own words, shown after it, dimmed
    };

    juce::String summary;
    std::vector<Step> steps;
};

/** The AI assistant (M6b): type a sentence, see the steps, Apply or Cancel,
    and undo the last AI change. Only shows things and reports clicks; the
    AppController turns them into Agent calls, so every change still goes
    through the Command API (AGENTS.md §6).

    A self-contained Component, so it can sit in the AI Studio tab now and in
    a region of the full AI Studio view later. */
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
    /** "Copy setup" was pressed. */
    std::function<void()> onCopyMcpSetup;

    /** M6d: the local model row. An empty button text hides the button;
        an empty status hides the whole row (built without local model support). */
    void setLocalModelState (const juce::String& status, const juce::String& buttonText);
    std::function<void()> onLocalModelButton;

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
    void showAnswer (const juce::String& question, const juce::String& answer, const juce::String& suggestedCommand);
    /** The answer to the last request, empty when that was no question. */
    const juce::String& getLastAnswer() const noexcept     { return lastAnswer; }
    juce::String getMessage() const                        { return message.getText(); }

    void setUndoEnabled (bool);
    bool isUndoEnabled() const                             { return undoButton.isEnabled(); }
    /** Example sentences, one line each (at most two lines fit). */
    void setExamples (const juce::StringArray& lines);

    /** The typed request (the smoke test types through this). */
    void setRequestText (const juce::String&);
    /** Sends the typed request, like the button and Enter. */
    void submit()                                          { requestPreview(); }
    juce::String getRequestText() const                    { return input.getText(); }
    void triggerSuggestedCommand()                          { if (answerCommandButton.onClick) answerCommandButton.onClick(); }   // synchronous, for the smoke test

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void requestPreview();
    void updateVisibility();   // simple view by default; settings only under 高级设置

    juce::TextButton advancedButton;
    bool advancedOpen = false;

    juce::Label title, hint, examples, message, mcpStatus;
    juce::ToggleButton mcpToggle { "Allow AI apps (MCP)" };
    juce::TextButton copySetupButton { "Copy setup" };
    void cloudEdited();
    juce::ToggleButton cloudToggle { "Cloud model" };
    juce::TextEditor cloudKey, cloudLimit;
    juce::ComboBox cloudModel;
    juce::Label cloudLimitLabel, cloudStatus;
    juce::Label localModelStatus;
    juce::TextButton localModelButton;
    bool thinking = false;
    juce::TextEditor input;
    juce::TextEditor conversation;
    juce::TextButton previewButton { juce::String::fromUTF8 ("发送") }, applyButton { juce::String::fromUTF8 ("确认执行") },
                     cancelButton { juce::String::fromUTF8 ("取消") }, undoButton { juce::String::fromUTF8 ("撤销 AI 修改") },
                     answerCommandButton { juce::String::fromUTF8 ("帮我做") };
    juce::String answerCommand, lastAnswer;
    void stateChanged()                                    { if (onStateChanged) onStateChanged(); }
    AssistantPreview preview;
    juce::Rectangle<int> stepsArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantPanel)
};

} // namespace aurora::desktop
