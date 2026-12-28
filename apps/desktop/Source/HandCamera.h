// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/hand/HandDetector.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace aurora::desktop
{
/** Looks at camera pictures on its own thread and hands over the poses on the
    message thread. Always the newest picture: when the computer is busy, older
    ones are skipped. Pictures stay in memory and are never stored or sent. */
class HandWatcher final : private juce::Thread,
                          private juce::AsyncUpdater
{
public:
    explicit HandWatcher (std::unique_ptr<hand::HandDetector>);
    ~HandWatcher() override;

    /** Any thread. The picture must not change afterwards. */
    void newPicture (const juce::Image&);

    /** Message thread. */
    std::function<void (const hand::HandPair&)> onHands;

    /** The detector with AURORA's built-in models and the runtime library next to
        the program; null, and why, if that library is missing. */
    static std::unique_ptr<hand::HandDetector> createDetector (juce::String& error);

    static hand::HandPair look (hand::HandDetector&, const juce::Image&, double time);

private:
    void run() override;
    void handleAsyncUpdate() override;

    std::unique_ptr<hand::HandDetector> detector;
    juce::CriticalSection lock;
    juce::Image newest;
    hand::HandPair hands;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HandWatcher)
};

/** The camera for hand control: open while this object lives. Message thread. */
class HandCamera
{
public:
    virtual ~HandCamera() = default;

    /** False where AURORA cannot use a camera yet (all but Windows). */
    static bool isSupported();

    /** Opens the first camera. @return null, and why (Chinese, for the user) */
    static std::unique_ptr<HandCamera> open (std::function<void (const hand::HandPair&)> onHands, juce::String& error);

    /** Seconds since the last picture (or since opening). */
    virtual double getSilence() const = 0;
};
} // namespace aurora::desktop
