// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AssistantPanel.h"

namespace aurora::desktop
{
/** The small conversation above the corner orb. It is a second view of the
    AssistantPanel: what is typed here goes through the panel, and its preview,
    Apply and Cancel are the panel's, so there is one assistant, not two. */
class AssistantPopup final : public juce::Component
{
public:
    explicit AssistantPopup (AssistantPanel&);

    std::function<void()> onClose;
    /** It went away, however that happened. */
    std::function<void()> onClosed;
    /** The microphone button. */
    std::function<void()> onMicrophone;

    void open();
    /** Sends a request as if it had been typed here. */
    void submit (const juce::String& request);
    /** Shows the panel's current state; called when the panel changes. */
    void refresh();

    /** A few words beside the title, e.g. that Aurora is still waking up; empty: none. */
    void setStatus (const juce::String&);
    juce::String getStatus() const { return status; }
    /** Whom the user is talking to: the title. */
    void setWho (const juce::String&);
    juce::String getWho() const { return who; }
    /** Another conversation: nothing asked yet, nothing answered. */
    void startOver();
    /** Asked somewhere else (the studio): shown above the answer like what is typed here. */
    void setAsked (const juce::String& words);
    /** @param level 0..1, how loud the microphone is; `doing`: one line about what it does */
    void setVoice (bool possible, bool on, float level, const juce::String& doing);
    juce::Button& getMicrophoneButton() noexcept { return micButton; }
    juce::String getVoiceLine() const { return voiceLine; }

    juce::String getReplyText() const { return reply.getText(); }
    bool isOfferingChange() const { return applyButton.isVisible(); }
    void clickApply()    { applyButton.onClick(); }
    void clickNotNow()   { notNowButton.onClick(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void visibilityChanged() override;

private:
    AssistantPanel& panel;
    juce::String status, who { "AURORA" }, voiceLine;
    bool fresh = false, voiceOn = false;
    float voiceLevel = 0.0f;
    juce::Rectangle<int> voiceArea;
    juce::Label asked;
    juce::TextEditor reply, input;
    juce::TextButton applyButton, notNowButton, sendButton, closeButton, doItButton, sourceButton, undoButton, micButton;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantPopup)
};
} // namespace aurora::desktop
