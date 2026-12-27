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

    void open();
    /** Sends a request as if it had been typed here. */
    void submit (const juce::String& request);
    /** Shows the panel's current state; called when the panel changes. */
    void refresh();

    /** A few words beside the title, e.g. that Aurora is still waking up; empty: none. */
    void setStatus (const juce::String&);
    juce::String getStatus() const { return status; }

    juce::String getReplyText() const { return reply.getText(); }
    bool isOfferingChange() const { return applyButton.isVisible(); }
    void clickApply()    { applyButton.onClick(); }
    void clickNotNow()   { notNowButton.onClick(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    AssistantPanel& panel;
    juce::String status;
    juce::Label asked;
    juce::TextEditor reply, input;
    juce::TextButton applyButton, notNowButton, sendButton, closeButton, doItButton, sourceButton, undoButton;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantPopup)
};
} // namespace aurora::desktop
