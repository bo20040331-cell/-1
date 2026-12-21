// SPDX-License-Identifier: AGPL-3.0-only
#include "AutomationLane.h"

#include "Theme.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace aurora::desktop
{

namespace
{
    const juce::Colour curveColour = theme::accent;
    constexpr float pointRadius = 4.5f;
    constexpr float margin = 8.0f;   // top and bottom of the curve area
}

bool AutomationContent::Parameter::operator== (const Parameter& o) const
{
    return key == o.key && name == o.name && juce::approximatelyEqual (minValue, o.minValue)
        && juce::approximatelyEqual (maxValue, o.maxValue) && juce::approximatelyEqual (defaultValue, o.defaultValue);
}

bool AutomationContent::Point::operator== (const Point& o) const
{
    return std::abs (seconds - o.seconds) < 1.0e-6 && juce::approximatelyEqual (value, o.value);
}

bool AutomationContent::operator== (const AutomationContent& o) const
{
    return trackId == o.trackId && trackName == o.trackName && parameters == o.parameters
        && parameterKey == o.parameterKey && points == o.points;
}

//==============================================================================
class AutomationLane::Curve final : public juce::Component
{
public:
    explicit Curve (AutomationLane& o) : owner (o) {}

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::background.brighter (0.03f));
        const auto* param = owner.currentParameter();
        if (param == nullptr)
            return;

        // Default value line.
        g.setColour (theme::outline);
        g.drawHorizontalLine ((int) owner.valueToY (param->defaultValue), 0.0f, (float) getWidth());

        const auto& points = shownPoints();
        g.setColour (curveColour);
        if (points.empty())
        {
            g.setColour (theme::dimText);
            g.setFont (juce::FontOptions (12.0f));
            g.drawText ("Click to add automation points for " + param->name + ". Drag to move, double-click to delete.",
                        getLocalBounds().reduced (10), juce::Justification::centredLeft, true);
            return;
        }

        juce::Path path;
        path.startNewSubPath (0.0f, owner.valueToY (points.front().value));
        for (const auto& p : points)
            path.lineTo (owner.timeToX (p.seconds), owner.valueToY (p.value));
        path.lineTo ((float) getWidth(), owner.valueToY (points.back().value));
        g.strokePath (path, juce::PathStrokeType (2.0f));

        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto c = juce::Point<float> (owner.timeToX (points[i].seconds), owner.valueToY (points[i].value));
            g.setColour (drag && drag->index == i ? theme::text : curveColour);
            g.fillEllipse (juce::Rectangle<float> (pointRadius * 2.0f, pointRadius * 2.0f).withCentre (c));
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag.reset();
        if (owner.currentParameter() == nullptr)
            return;

        const auto hit = hitPoint (e.position);
        if (hit && (e.mods.isPopupMenu() || e.getNumberOfClicks() > 1))
        {
            auto points = owner.content.points;
            points.erase (points.begin() + (long) *hit);
            report (std::move (points), "Delete Automation Point");
            return;
        }
        if (e.mods.isPopupMenu())
            return;

        drag = Drag { hit.value_or (owner.content.points.size()), owner.content.points, hit.has_value() };
        if (! hit)
        {
            // A new point: inserted now, reported on release.
            AutomationContent::Point p { std::max (0.0, owner.xToTime (e.position.x)), owner.yToValue (e.position.y) };
            auto& pts = drag->preview;
            const auto at = std::upper_bound (pts.begin(), pts.end(), p.seconds,
                                              [] (double t, const AutomationContent::Point& x) { return t < x.seconds; });
            drag->index = (size_t) (at - pts.begin());
            pts.insert (at, p);
        }
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag || (drag->existing && ! drag->moved && e.getDistanceFromDragStart() < 3))
            return;

        drag->moved = true;
        auto& pts = drag->preview;
        auto& p = pts[drag->index];
        // In time, a point stays between its neighbours (the order never changes).
        const auto low = drag->index > 0 ? pts[drag->index - 1].seconds : 0.0;
        const auto high = drag->index + 1 < pts.size() ? pts[drag->index + 1].seconds : 1.0e9;
        p.seconds = juce::jlimit (low, high, std::max (0.0, owner.xToTime (e.position.x)));
        p.value = owner.yToValue (e.position.y);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (! drag)
            return;
        const auto finished = *drag;
        drag.reset();
        repaint();

        if (finished.existing && ! finished.moved)
            return;   // a click on a point without moving it
        report (finished.preview, finished.existing ? "Move Automation Point" : "Add Automation Point");
    }

private:
    struct Drag
    {
        size_t index = 0;
        std::vector<AutomationContent::Point> preview;
        bool existing = false, moved = false;
    };

    const std::vector<AutomationContent::Point>& shownPoints() const
    {
        return drag ? drag->preview : owner.content.points;
    }

    std::optional<size_t> hitPoint (juce::Point<float> pos) const
    {
        const auto& pts = owner.content.points;
        for (size_t i = pts.size(); i-- > 0;)
        {
            const auto c = juce::Point<float> (owner.timeToX (pts[i].seconds), owner.valueToY (pts[i].value));
            if (c.getDistanceFrom (pos) <= pointRadius + 3.0f)
                return i;
        }
        return std::nullopt;
    }

    void report (std::vector<AutomationContent::Point> points, const juce::String& description)
    {
        if (owner.onSetPoints)
            owner.onSetPoints (owner.content.trackId, owner.content.parameterKey, std::move (points), description);
    }

    AutomationLane& owner;
    std::optional<Drag> drag;
};

//==============================================================================
AutomationLane::AutomationLane (std::function<float (double)> t2x, std::function<double (float)> x2t)
    : timeToX (std::move (t2x)), xToTime (std::move (x2t))
{
    titleLabel.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    titleLabel.setColour (juce::Label::textColourId, theme::text);
    addAndMakeVisible (titleLabel);

    parameterBox.setTooltip ("Which setting of this track to automate");
    parameterBox.onChange = [this]
    {
        const auto index = parameterBox.getSelectedItemIndex();
        if (index >= 0 && index < (int) content.parameters.size() && onChooseParameter)
            onChooseParameter (content.parameters[(size_t) index].key);
    };
    addAndMakeVisible (parameterBox);

    for (auto* b : { &clearButton, &closeButton })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }
    clearButton.setTooltip ("Remove all points of this curve (Ctrl+Z brings them back)");
    clearButton.onClick = [this]
    {
        if (! content.points.empty() && onSetPoints)
            onSetPoints (content.trackId, content.parameterKey, {}, "Clear Automation");
    };
    closeButton.setTooltip ("Close the automation editor");
    closeButton.onClick = [this] { if (onClose) onClose(); };

    curve = std::make_unique<Curve> (*this);
    addAndMakeVisible (*curve);
}

AutomationLane::~AutomationLane() = default;

juce::Component& AutomationLane::getCurveComponent() noexcept   { return *curve; }

const AutomationContent::Parameter* AutomationLane::currentParameter() const
{
    for (const auto& p : content.parameters)
        if (p.key == content.parameterKey)
            return &p;
    return nullptr;
}

float AutomationLane::valueToY (float value) const
{
    const auto* p = currentParameter();
    const auto h = (float) curve->getHeight() - 2.0f * margin;
    if (p == nullptr || p->maxValue <= p->minValue)
        return margin + h * 0.5f;
    return margin + h * (1.0f - (value - p->minValue) / (p->maxValue - p->minValue));
}

float AutomationLane::yToValue (float y) const
{
    const auto* p = currentParameter();
    const auto h = std::max (1.0f, (float) curve->getHeight() - 2.0f * margin);
    if (p == nullptr)
        return 0.0f;
    const auto fraction = juce::jlimit (0.0f, 1.0f, 1.0f - (y - margin) / h);
    return p->minValue + fraction * (p->maxValue - p->minValue);
}

void AutomationLane::setContent (const AutomationContent& newContent)
{
    if (newContent == content)
        return;
    const bool parametersChanged = newContent.parameters != content.parameters;
    content = newContent;

    titleLabel.setText ("Automation: " + content.trackName, juce::dontSendNotification);
    if (parametersChanged)
    {
        parameterBox.clear (juce::dontSendNotification);
        for (size_t i = 0; i < content.parameters.size(); ++i)
            parameterBox.addItem (content.parameters[i].name, (int) i + 1);
    }
    for (size_t i = 0; i < content.parameters.size(); ++i)
        if (content.parameters[i].key == content.parameterKey)
            parameterBox.setSelectedItemIndex ((int) i, juce::dontSendNotification);
    clearButton.setEnabled (! content.points.empty());
    repaint();
    curve->repaint();
}

void AutomationLane::resized()
{
    auto area = getLocalBounds();
    area.removeFromTop (1);
    auto controls = area.removeFromLeft (controlsWidth).reduced (8, 6);
    auto top = controls.removeFromTop (22);
    closeButton.setBounds (top.removeFromRight (22));
    titleLabel.setBounds (top);
    controls.removeFromTop (6);
    parameterBox.setBounds (controls.removeFromTop (24));
    controls.removeFromTop (6);
    clearButton.setBounds (controls.removeFromTop (24).removeFromLeft (70));
    curve->setBounds (area);
}

void AutomationLane::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::outline);
    g.drawHorizontalLine (0, 0.0f, (float) getWidth());
    g.drawVerticalLine (controlsWidth - 1, 0.0f, (float) getHeight());
}

} // namespace aurora::desktop
