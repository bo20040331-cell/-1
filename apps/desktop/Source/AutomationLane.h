// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace aurora::desktop
{

/** What the automation editor below the Arrange timeline shows (M4c): one
    track, the parameters it can automate, and the curve of the chosen one. */
struct AutomationContent
{
    struct Parameter
    {
        juce::String key;            ///< "<effectId>:<parameterId>", e.g. "0:volume"
        juce::String name;           ///< e.g. "Volume", "Reverb: Room Size"
        float minValue = 0.0f, maxValue = 1.0f, defaultValue = 0.0f;
        bool operator== (const Parameter&) const;
    };

    struct Point
    {
        double seconds = 0.0;
        float value = 0.0f;
        bool operator== (const Point&) const;
    };

    juce::uint64 trackId = 0;        ///< 0 = the editor is closed
    juce::String trackName;
    std::vector<Parameter> parameters;
    juce::String parameterKey;       ///< the parameter shown
    std::vector<Point> points;       ///< its curve, in time order

    bool operator== (const AutomationContent&) const;
};

/** The automation editor (M4c). Left: the track, a parameter menu, Clear and
    Close. Right: the curve on the same time axis as the lanes above it.

    - Click an empty spot: add a point there.
    - Drag a point: move it in time (between its neighbours) and value.
    - Double-click or right-click a point: delete it.

    Pure view: every finished gesture reports the whole new curve once
    through onSetPoints, which AppController turns into one SetAutomationCommand. */
class AutomationLane final : public juce::Component
{
public:
    /** timeToX / xToTime map seconds to x in the curve area (the lanes' x). */
    AutomationLane (std::function<float (double)> timeToX, std::function<double (float)> xToTime);
    ~AutomationLane() override;

    std::function<void (juce::String key)> onChooseParameter;
    std::function<void (juce::uint64 trackId, juce::String key, std::vector<AutomationContent::Point>, juce::String description)> onSetPoints;
    std::function<void()> onClose;

    void setContent (const AutomationContent&);
    const AutomationContent& getContent() const noexcept   { return content; }

    /** The curve area, so the smoke test can drive it with mouse gestures. */
    juce::Component& getCurveComponent() noexcept;

    /** Curve area coordinates of a value of the shown parameter. */
    float valueToY (float value) const;
    float yToValue (float y) const;
    /** Curve area x of a time (smoke test). */
    float timeToXForTest (double seconds) const   { return timeToX (seconds); }

    static constexpr int preferredHeight = 140;
    static constexpr int controlsWidth = 200;   ///< same as the Arrange track headers

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    class Curve;

    const AutomationContent::Parameter* currentParameter() const;

    AutomationContent content;
    std::function<float (double)> timeToX;
    std::function<double (float)> xToTime;

    juce::Label titleLabel;
    juce::ComboBox parameterBox;
    juce::TextButton clearButton { "Clear" }, closeButton { "x" };
    std::unique_ptr<Curve> curve;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AutomationLane)
};

} // namespace aurora::desktop
