// SPDX-License-Identifier: AGPL-3.0-only
#include "MixView.h"

#include "Theme.h"

#include <cmath>
#include <tuple>

namespace aurora::desktop
{

bool MixContent::operator== (const MixContent& o) const
{
    auto same = [] (const Strip& a, const Strip& b)
    {
        return a.trackId == b.trackId && a.name == b.name && a.instrument == b.instrument
            && juce::approximatelyEqual (a.volumeDb, b.volumeDb) && juce::approximatelyEqual (a.pan, b.pan)
            && a.muted == b.muted && a.solo == b.solo;
    };
    return juce::approximatelyEqual (masterDb, o.masterDb)
        && std::equal (strips.begin(), strips.end(), o.strips.begin(), o.strips.end(), same);
}

//==============================================================================
/** One channel strip: name, pan, M/S, fader with its meter and value. */
class MixView::StripComponent final : public juce::Component
{
public:
    StripComponent (MixView& o, bool isMaster) : owner (o), master (isMaster)
    {
        fader.setSliderStyle (juce::Slider::LinearVertical);
        fader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        fader.setRange (-60.0, 6.0, 0.1);
        fader.setSkewFactorFromMidPoint (-12.0);
        fader.setDoubleClickReturnValue (true, 0.0);
        fader.setWantsKeyboardFocus (false);
        fader.onDragStart = [this] { if (owner.onDragStarted) owner.onDragStarted (strip.trackId, false); };
        fader.onValueChange = [this]
        {
            if (! updating && owner.onVolumeChanged)
                owner.onVolumeChanged (strip.trackId, (float) fader.getValue());
            repaint();
        };
        fader.onDragEnd = [this] { if (owner.onDragEnded) owner.onDragEnded(); };
        addAndMakeVisible (fader);

        if (! master)
        {
            pan.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            pan.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            pan.setRange (-1.0, 1.0, 0.01);
            pan.setDoubleClickReturnValue (true, 0.0);
            pan.setWantsKeyboardFocus (false);
            pan.setTooltip ("Pan (double-click: centre)");
            pan.onDragStart = [this] { if (owner.onDragStarted) owner.onDragStarted (strip.trackId, true); };
            pan.onValueChange = [this]
            {
                if (! updating && owner.onPanChanged)
                    owner.onPanChanged (strip.trackId, (float) pan.getValue());
                repaint();
            };
            pan.onDragEnd = [this] { if (owner.onDragEnded) owner.onDragEnded(); };
            addAndMakeVisible (pan);

            for (auto* b : { &muteButton, &soloButton })
            {
                b->setWantsKeyboardFocus (false);
                addAndMakeVisible (*b);
            }
            muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd9883b));
            soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffc9b23c));
            muteButton.onClick = [this] { if (owner.onSetMute) owner.onSetMute (strip.trackId, ! strip.muted); };
            soloButton.onClick = [this] { if (owner.onSetSolo) owner.onSetSolo (strip.trackId, ! strip.solo); };
        }
        fader.setTooltip ("Volume (double-click: 0 dB)");
    }

    void setStrip (const MixContent::Strip& s)
    {
        strip = s;
        const juce::ScopedValueSetter<bool> guard (updating, true);
        if (! fader.isMouseButtonDown())
            fader.setValue (s.volumeDb, juce::dontSendNotification);
        if (! pan.isMouseButtonDown())
            pan.setValue (s.pan, juce::dontSendNotification);
        muteButton.setToggleState (s.muted, juce::dontSendNotification);
        soloButton.setToggleState (s.solo, juce::dontSendNotification);
        repaint();
    }

    juce::uint64 getTrackId() const noexcept   { return strip.trackId; }

    void setLevels (float left, float right)
    {
        // Falls back slowly, jumps up at once.
        meter[0] = std::max (left, meter[0] - 1.5f);
        meter[1] = std::max (right, meter[1] - 1.5f);
        repaint (meterArea);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (master ? theme::panelRaised : theme::panel);
        g.setColour (theme::outline);
        g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());

        g.setColour (strip.muted ? theme::dimText : theme::text);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText (strip.name, nameArea, juce::Justification::centred, true);
        if (strip.instrument)
        {
            g.setColour (juce::Colour (0xffb9bdf5));
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("SYNTH", nameArea.translated (0, 14), juce::Justification::centred, false);
        }

        if (! master)
        {
            g.setColour (theme::dimText);
            g.setFont (juce::FontOptions (10.0f));
            const auto p = pan.getValue();
            g.drawText (std::abs (p) < 0.005 ? juce::String ("C") : (p < 0 ? "L" : "R") + juce::String (juce::roundToInt (std::abs (p) * 100.0)),
                        pan.getBounds().translated (0, pan.getHeight() - 2).withHeight (12), juce::Justification::centred, false);
        }

        // Meter: two bars, green to yellow to red.
        for (int c = 0; c < 2; ++c)
        {
            auto bar = meterArea.toFloat().withWidth (5.0f).translated ((float) c * 7.0f, 0.0f);
            g.setColour (theme::background);
            g.fillRect (bar);
            const auto fraction = juce::jlimit (0.0f, 1.0f, (meter[c] + 60.0f) / 66.0f);
            const auto lit = bar.removeFromBottom (bar.getHeight() * fraction);
            g.setColour (meter[c] > 0.0f ? theme::error : meter[c] > -6.0f ? juce::Colour (0xffe0c45c) : theme::playing);
            g.fillRect (lit);
        }

        g.setColour (theme::text);
        g.setFont (juce::FontOptions (12.0f));
        const auto db = fader.getValue();
        g.drawText ((db > 0 ? "+" : "") + juce::String (db, 1) + " dB", valueArea, juce::Justification::centred, false);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (6);
        nameArea = area.removeFromTop (18);
        area.removeFromTop (16);
        if (! master)
        {
            pan.setBounds (area.removeFromTop (44).withSizeKeepingCentre (44, 44));
            area.removeFromTop (14);
            auto buttons = area.removeFromTop (24);
            muteButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (2, 0));
            soloButton.setBounds (buttons.reduced (2, 0));
            area.removeFromTop (6);
        }
        else
        {
            area.removeFromTop (88);
        }
        valueArea = area.removeFromBottom (18);
        meterArea = area.removeFromRight (16);
        fader.setBounds (area);
    }

    juce::Slider fader, pan;
    juce::TextButton muteButton { "M" }, soloButton { "S" };

private:
    MixView& owner;
    bool master;
    MixContent::Strip strip;
    bool updating = false;
    float meter[2] = { -100.0f, -100.0f };
    juce::Rectangle<int> nameArea, meterArea, valueArea;
};

//==============================================================================
MixView::MixView()
{
    viewport.setViewedComponent (&stripHolder, false);
    viewport.setScrollBarsShown (false, true);
    addAndMakeVisible (viewport);

    master = std::make_unique<StripComponent> (*this, true);
    MixContent::Strip m;
    m.name = "Master";
    master->setStrip (m);
    addAndMakeVisible (*master);
}

MixView::~MixView() = default;

void MixView::setContent (const MixContent& newContent)
{
    if (newContent == content && strips.size() == content.strips.size())
        return;
    content = newContent;

    while (strips.size() > content.strips.size())
        strips.pop_back();
    while (strips.size() < content.strips.size())
    {
        strips.push_back (std::make_unique<StripComponent> (*this, false));
        stripHolder.addAndMakeVisible (*strips.back());
    }
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setStrip (content.strips[i]);

    MixContent::Strip m;
    m.name = "Master";
    m.volumeDb = content.masterDb;
    master->setStrip (m);
    resized();
    repaint();
}

juce::Slider* MixView::getFader (juce::uint64 trackId)
{
    if (trackId == 0)
        return &master->fader;
    for (auto& s : strips)
        if (s->getTrackId() == trackId)
            return &s->fader;
    return nullptr;
}

juce::Slider* MixView::getPanKnob (juce::uint64 trackId)
{
    for (auto& s : strips)
        if (s->getTrackId() == trackId)
            return &s->pan;
    return nullptr;
}

void MixView::setMeterLevels (const std::vector<std::tuple<juce::uint64, float, float>>& levels)
{
    for (const auto& [id, left, right] : levels)
    {
        if (id == 0)
        {
            master->setLevels (left, right);
            continue;
        }
        for (auto& s : strips)
            if (s->getTrackId() == id)
                s->setLevels (left, right);
    }
}

void MixView::resized()
{
    auto area = getLocalBounds();
    master->setBounds (area.removeFromRight (stripWidth + 12));
    viewport.setBounds (area);
    const auto height = std::max (0, area.getHeight() - viewport.getScrollBarThickness());
    stripHolder.setSize ((int) strips.size() * stripWidth, height);
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setBounds ((int) i * stripWidth, 0, stripWidth, height);
}

void MixView::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
    if (strips.empty())
    {
        g.setColour (theme::dimText);
        g.setFont (juce::FontOptions (15.0f));
        g.drawText ("No tracks yet. Add tracks in Arrange; each one gets a channel strip here.",
                    getLocalBounds().withTrimmedRight (stripWidth + 12).reduced (20), juce::Justification::centred, true);
    }
}

} // namespace aurora::desktop
