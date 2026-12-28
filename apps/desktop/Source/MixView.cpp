// SPDX-License-Identifier: AGPL-3.0-only
#include "MixView.h"

#include "Theme.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace aurora::desktop
{

namespace
{
    constexpr int scanItem = 50;            ///< "+ FX" menu: Scan for Plug-ins
    constexpr int pluginItemBase = 1000;    ///< "+ FX" menu: plug-in i
}

bool MixContent::Strip::Effect::Parameter::operator== (const Parameter& o) const
{
    return id == o.id && name == o.name && valueText == o.valueText && juce::approximatelyEqual (value, o.value)
        && juce::approximatelyEqual (minValue, o.minValue) && juce::approximatelyEqual (maxValue, o.maxValue)
        && juce::approximatelyEqual (defaultValue, o.defaultValue);
}

bool MixContent::Strip::Effect::operator== (const Effect& o) const
{
    return effectId == o.effectId && name == o.name && enabled == o.enabled && parameters == o.parameters
        && isPlugin == o.isPlugin && available == o.available;
}

bool MixContent::Plugin::operator== (const Plugin& o) const
{
    return id == o.id && name == o.name && manufacturer == o.manufacturer;
}

bool MixContent::operator== (const MixContent& o) const
{
    auto same = [] (const Strip& a, const Strip& b)
    {
        return a.trackId == b.trackId && a.name == b.name && a.instrument == b.instrument
            && juce::approximatelyEqual (a.volumeDb, b.volumeDb) && juce::approximatelyEqual (a.pan, b.pan)
            && a.muted == b.muted && a.solo == b.solo && a.effects == b.effects && a.bus == b.bus && a.output == b.output;
    };
    return juce::approximatelyEqual (masterDb, o.masterDb)
        && std::equal (strips.begin(), strips.end(), o.strips.begin(), o.strips.end(), same) && plugins == o.plugins && scanning == o.scanning;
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
            muteButton.setColour (juce::TextButton::buttonOnColourId, theme::muteActive);
            soloButton.setColour (juce::TextButton::buttonOnColourId, theme::soloActive);
            muteButton.setColour (juce::TextButton::textColourOnId, theme::background);
            soloButton.setColour (juce::TextButton::textColourOnId, theme::background);
            muteButton.onClick = [this] { if (owner.onSetMute) owner.onSetMute (strip.trackId, ! strip.muted); };
            soloButton.onClick = [this] { if (owner.onSetSolo) owner.onSetSolo (strip.trackId, ! strip.solo); };

            addFxButton.setWantsKeyboardFocus (false);
            addFxButton.setTooltip (juce::String::fromUTF8 ("给这一轨加效果器，也可以用你装的外挂"));
            addFxButton.onClick = [this]
            {
                juce::PopupMenu menu;
                const auto zh = [] (const char* utf8) { return juce::String::fromUTF8 (utf8); };
                menu.addSectionHeader (zh ("内建"));
                menu.addItem (1, zh ("EQ 均衡"));
                menu.addItem (2, zh ("Compressor 压缩"));
                menu.addItem (3, zh ("Reverb 混响"));
                menu.addItem (4, zh ("Delay 延迟"));
                menu.addSectionHeader (zh ("你装的外挂"));

                // M4d: VST3 effect plug-ins, by manufacturer.
                const auto plugins = owner.content.plugins;
                std::map<juce::String, juce::PopupMenu> byMaker;
                for (size_t i = 0; i < plugins.size(); ++i)
                    byMaker[plugins[i].manufacturer.isEmpty() ? zh ("其他") : plugins[i].manufacturer]
                        .addItem (pluginItemBase + (int) i, plugins[i].name);
                for (auto& [maker, sub] : byMaker)
                    menu.addSubMenu (maker, sub);
                if (owner.content.scanning)
                    menu.addItem (-1, zh ("正在找……"), false);
                else
                {
                    if (plugins.empty())
                        menu.addItem (-1, zh ("还没找到 VST3 效果器"), false);
                    menu.addItem (scanItem, zh ("再找一次"));
                }

                const auto track = strip.trackId;
                juce::Component::SafePointer<MixView> view (&owner);
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addFxButton), [view, track, plugins] (int result)
                {
                    if (view == nullptr || result <= 0)
                        return;
                    if (result == scanItem)
                    {
                        if (view->onScanPlugins)
                            view->onScanPlugins();
                    }
                    else if (result >= pluginItemBase)
                    {
                        const auto index = (size_t) (result - pluginItemBase);
                        if (index < plugins.size() && view->onAddPlugin)
                            view->onAddPlugin (track, plugins[index].id);
                    }
                    else if (result <= 4 && view->onAddEffect)
                    {
                        view->onAddEffect (track, result - 1);
                    }
                });
            };
            addAndMakeVisible (addFxButton);

            outputBox.setWantsKeyboardFocus (false);
            outputBox.setTooltip ("Output: where this track's sound goes (the master or a bus)");
            outputBox.onChange = [this]
            {
                const auto index = outputBox.getSelectedId() - 1;
                if (updating || index < 0 || index >= (int) outputChoices.size())
                    return;
                if (outputChoices[(size_t) index] != strip.output && owner.onSetOutput)
                    owner.onSetOutput (strip.trackId, outputChoices[(size_t) index]);
            };
            addAndMakeVisible (outputBox);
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
        updateOutputBox();
        updateEffectButtons();
        repaint();
    }

    /** "-> Master" and every other bus. */
    void updateOutputBox()
    {
        if (master)
            return;
        std::vector<juce::uint64> choices { 0 };
        juce::StringArray names { "Master" };
        for (const auto& other : owner.content.strips)
            if (other.bus && other.trackId != strip.trackId)
            {
                choices.push_back (other.trackId);
                names.add (other.name);
            }

        if (choices != outputChoices || names != outputNames)
        {
            outputBox.clear (juce::dontSendNotification);
            for (int i = 0; i < names.size(); ++i)
                outputBox.addItem (names[i], i + 1);
            outputChoices = choices;
            outputNames = names;
        }
        const auto it = std::find (outputChoices.begin(), outputChoices.end(), strip.output);
        outputBox.setSelectedId (it == outputChoices.end() ? 1 : (int) (it - outputChoices.begin()) + 1, juce::dontSendNotification);
    }

    /** One button per effect: click selects it for the settings panel,
        right-click opens Bypass / Remove. */
    void updateEffectButtons()
    {
        if (master)
            return;

        while (effectButtons.size() > strip.effects.size())
            effectButtons.pop_back();
        while (effectButtons.size() < strip.effects.size())
        {
            auto b = std::make_unique<EffectButton>();
            b->setWantsKeyboardFocus (false);
            b->setColour (juce::TextButton::buttonOnColourId, theme::accent);
            b->setColour (juce::TextButton::textColourOnId, theme::background);
            addAndMakeVisible (*b);
            effectButtons.push_back (std::move (b));
        }

        const auto [selTrack, selEffect] = owner.getSelectedEffect();
        for (size_t i = 0; i < effectButtons.size(); ++i)
        {
            const auto& fx = strip.effects[i];
            auto& b = *effectButtons[i];
            b.setButtonText (fx.name);
            b.setToggleState (selTrack == strip.trackId && selEffect == fx.effectId, juce::dontSendNotification);
            b.setAlpha (fx.enabled ? 1.0f : 0.45f);
            b.setTooltip (fx.enabled ? fx.name + " (right-click: bypass or remove)" : fx.name + " (bypassed)");
            const auto track = strip.trackId;
            const auto id = fx.effectId;
            b.onClick = [this, track, id] { owner.selectEffect (track, id); };
            b.onRightClick = [this, i]
            {
                if (i < strip.effects.size())
                    owner.showEffectMenu (strip.trackId, strip.effects[i]);
            };
        }
        addFxButton.setEnabled (strip.effects.size() < 8);
        resized();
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
        g.fillAll (master ? theme::panelRaised : strip.bus ? theme::panel.brighter (0.06f) : theme::panel);
        g.setColour (theme::outline);
        g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());

        if (! master)
        {
            g.setColour (theme::trackColour (strip.trackId));
            g.fillRect (getLocalBounds().removeFromBottom (4));
        }

        // The track selected in the arrangement: same colour, so the eye finds it.
        if (! master && owner.highlightedTrack == strip.trackId)
        {
            const auto colour = theme::trackColour (strip.trackId);
            g.fillAll (colour.withAlpha (0.14f));
            g.setColour (colour);
            g.drawRect (getLocalBounds(), 2);
        }

        g.setColour (strip.muted ? theme::dimText : theme::text);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText (strip.name, nameArea, juce::Justification::centred, true);
        if (strip.instrument)
        {
            g.setColour (theme::midiNote);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("SYNTH", nameArea.translated (0, 14), juce::Justification::centred, false);
        }
        if (strip.bus)
        {
            g.setColour (theme::soloActive);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("BUS", nameArea.translated (0, 14), juce::Justification::centred, false);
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
            g.setColour (meter[c] > 0.0f ? theme::error : meter[c] > -6.0f ? theme::soloActive : theme::playing);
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
        if (getHeight() < compactHeight)
        {
            // A low panel: everything else left, so that the fader keeps its length.
            valueArea = area.removeFromBottom (18);
            if (! master)
            {
                outputBox.setBounds (area.removeFromBottom (22).reduced (1, 0));
                area.removeFromBottom (4);
                auto left = area.removeFromLeft (46);
                pan.setBounds (left.removeFromTop (34).withSizeKeepingCentre (34, 34));
                left.removeFromTop (12);
                auto buttons = left.removeFromTop (20);
                muteButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (1, 0));
                soloButton.setBounds (buttons.reduced (1, 0));
                left.removeFromTop (4);
                for (auto& b : effectButtons)
                    b->setBounds (left.removeFromTop (18).reduced (1, 1));
                addFxButton.setBounds (left.removeFromTop (18).reduced (1, 1));
            }
            meterArea = area.removeFromRight (12);
            fader.setBounds (area);
            return;
        }
        if (! master)
        {
            pan.setBounds (area.removeFromTop (44).withSizeKeepingCentre (44, 44));
            area.removeFromTop (14);
            auto buttons = area.removeFromTop (24);
            muteButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (2, 0));
            soloButton.setBounds (buttons.reduced (2, 0));
            area.removeFromTop (6);
            for (auto& b : effectButtons)
                b->setBounds (area.removeFromTop (20).reduced (2, 1));
            addFxButton.setBounds (area.removeFromTop (20).reduced (2, 1));
            area.removeFromTop (6);
            outputBox.setBounds (area.removeFromBottom (22).reduced (1, 0));
            area.removeFromBottom (4);
        }
        else
        {
            area.removeFromTop (88 + 26);
        }
        valueArea = area.removeFromBottom (18);
        meterArea = area.removeFromRight (16);
        fader.setBounds (area);
    }

    static constexpr int compactHeight = 380;
    juce::Slider fader, pan;
    juce::TextButton muteButton { "M" }, soloButton { "S" };
    juce::ComboBox outputBox;

private:
    /** A TextButton that also reports right-clicks. */
    struct EffectButton final : public juce::TextButton
    {
        std::function<void()> onRightClick;
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() && onRightClick)
                onRightClick();
            else
                juce::TextButton::mouseDown (e);
        }
    };

    std::vector<std::unique_ptr<EffectButton>> effectButtons;
    std::vector<juce::uint64> outputChoices;
    juce::StringArray outputNames;
    juce::TextButton addFxButton { "+ FX" };
    MixView& owner;
    bool master;
    MixContent::Strip strip;
    bool updating = false;
    float meter[2] = { -100.0f, -100.0f };
    juce::Rectangle<int> nameArea, meterArea, valueArea;
};

//==============================================================================
/** Settings of the selected effect: a knob per parameter, On, Remove. */
class MixView::EffectPanel final : public juce::Component
{
public:
    explicit EffectPanel (MixView& o) : owner (o)
    {
        title.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        title.setColour (juce::Label::textColourId, theme::text);
        addAndMakeVisible (title);

        for (auto* b : { &onButton, &removeButton, &closeButton })
        {
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (*b);
        }
        windowButton.setWantsKeyboardFocus (false);
        windowButton.setTooltip ("Open the plug-in's own window (all its settings)");
        windowButton.onClick = [this]
        {
            if (owner.onOpenPluginWindow)
                owner.onOpenPluginWindow (trackId, effect.effectId);
        };
        addChildComponent (windowButton);
        note.setFont (juce::FontOptions (12.0f));
        note.setColour (juce::Label::textColourId, theme::dimText);
        addChildComponent (note);
        onButton.setClickingTogglesState (false);
        onButton.setColour (juce::TextButton::buttonOnColourId, theme::playingOn);
        onButton.setColour (juce::TextButton::textColourOnId, theme::text);
        onButton.setTooltip ("Effect on (click to bypass)");
        onButton.onClick = [this]
        {
            if (owner.onSetEffectEnabled)
                owner.onSetEffectEnabled (trackId, effect.effectId, ! effect.enabled);
        };
        removeButton.onClick = [this]
        {
            if (owner.onRemoveEffect)
                owner.onRemoveEffect (trackId, effect.effectId);
        };
        closeButton.setTooltip ("Close");
        closeButton.onClick = [this] { owner.selectEffect (0, 0); };
    }

    void setEffect (juce::uint64 track, const juce::String& trackName, const MixContent::Strip::Effect& e)
    {
        const bool sameLayout = track == trackId && e.effectId == effect.effectId && e.parameters.size() == effect.parameters.size()
                             && e.available == effect.available;
        trackId = track;
        effect = e;
        title.setText (trackName + "  /  " + e.name, juce::dontSendNotification);
        onButton.setButtonText (e.enabled ? "On" : "Bypassed");
        onButton.setToggleState (e.enabled, juce::dontSendNotification);

        windowButton.setVisible (e.isPlugin && e.available);
        const auto shown = e.isPlugin ? std::min (e.parameters.size(), (size_t) maxPluginKnobs) : e.parameters.size();
        if (e.isPlugin && ! e.available)
            note.setText ("This plug-in is not installed on this computer. The sound passes through unchanged; "
                          "its settings are kept in the project.", juce::dontSendNotification);
        else if (shown < e.parameters.size())
            note.setText ("+" + juce::String ((int) (e.parameters.size() - shown)) + " more in the plug-in window",
                          juce::dontSendNotification);
        else
            note.setText ({}, juce::dontSendNotification);
        note.setVisible (note.getText().isNotEmpty());

        if (! sameLayout)
        {
            knobs.clear();
            const auto numKnobs = e.isPlugin ? (e.available ? std::min (e.parameters.size(), (size_t) maxPluginKnobs) : 0)
                                             : e.parameters.size();
            for (size_t index = 0; index < numKnobs; ++index)
            {
                const auto& p = e.parameters[index];
                auto k = std::make_unique<Knob>();
                k->id = p.id;
                auto& s = k->slider;
                s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                s.setWantsKeyboardFocus (false);
                s.setRange (p.minValue, p.maxValue);
                if (p.minValue > 0.0f && p.maxValue / p.minValue > 100.0f)
                    s.setSkewFactorFromMidPoint (std::sqrt ((double) p.minValue * p.maxValue));
                s.setDoubleClickReturnValue (true, p.defaultValue);
                s.setTooltip (p.name + " (double-click: default)");
                // The delay length rebuilds playback when it changes: only on release.
                s.setChangeNotificationOnlyOnRelease (p.id == "length");
                const auto id = p.id;
                s.onDragStart = [this] { if (owner.onEffectDragStarted) owner.onEffectDragStarted (trackId, effect.effectId); };
                s.onValueChange = [this, id, &s]
                {
                    if (! updating && owner.onEffectParameterChanged)
                        owner.onEffectParameterChanged (trackId, effect.effectId, id, (float) s.getValue());
                };
                s.onDragEnd = [this] { if (owner.onDragEnded) owner.onDragEnded(); };
                addAndMakeVisible (s);
                k->name.setText (p.name, juce::dontSendNotification);
                k->value.setJustificationType (juce::Justification::centred);
                k->name.setJustificationType (juce::Justification::centred);
                k->name.setFont (juce::FontOptions (11.0f));
                k->value.setFont (juce::FontOptions (11.0f));
                k->value.setColour (juce::Label::textColourId, theme::dimText);
                addAndMakeVisible (k->name);
                addAndMakeVisible (k->value);
                knobs.push_back (std::move (k));
            }
            resized();
        }

        const juce::ScopedValueSetter<bool> guard (updating, true);
        for (size_t i = 0; i < knobs.size() && i < e.parameters.size(); ++i)
        {
            if (! knobs[i]->slider.isMouseButtonDown())
                knobs[i]->slider.setValue (e.parameters[i].value, juce::dontSendNotification);
            knobs[i]->value.setText (e.parameters[i].valueText, juce::dontSendNotification);
        }
        repaint();
    }

    juce::Slider* findKnob (const juce::String& id)
    {
        for (auto& k : knobs)
            if (k->id == id)
                return &k->slider;
        return nullptr;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panelRaised);
        g.setColour (theme::outline);
        g.drawHorizontalLine (0, 0.0f, (float) getWidth());
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (8, 6);
        auto top = area.removeFromTop (24);
        closeButton.setBounds (top.removeFromRight (24));
        top.removeFromRight (6);
        removeButton.setBounds (top.removeFromRight (70));
        top.removeFromRight (6);
        onButton.setBounds (top.removeFromRight (80));
        if (windowButton.isVisible())
        {
            top.removeFromRight (6);
            windowButton.setBounds (top.removeFromRight (110));
        }
        title.setBounds (top);
        area.removeFromTop (4);
        if (note.isVisible())
            note.setBounds (knobs.empty() ? area.removeFromTop (20) : area.removeFromBottom (16).withTrimmedLeft (4));

        for (auto& k : knobs)
        {
            auto column = area.removeFromLeft (84).withTrimmedBottom (std::max (0, area.getHeight() - 110));
            k->name.setBounds (column.removeFromTop (14));
            k->value.setBounds (column.removeFromBottom (14));
            k->slider.setBounds (column.withSizeKeepingCentre (std::min (column.getWidth(), column.getHeight()), column.getHeight()));
            area.removeFromLeft (4);
        }
    }

private:
    struct Knob
    {
        juce::String id;
        juce::Slider slider;
        juce::Label name, value;
    };

    MixView& owner;
    juce::uint64 trackId = 0;
    MixContent::Strip::Effect effect;
    bool updating = false;
    juce::Label title;
    juce::TextButton onButton { "On" }, removeButton { "Remove" }, closeButton { "x" }, windowButton { "Open Window" };
    juce::Label note;
    std::vector<std::unique_ptr<Knob>> knobs;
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

    effectPanel = std::make_unique<EffectPanel> (*this);
    addChildComponent (*effectPanel);

    addBusButton.setWantsKeyboardFocus (false);
    addBusButton.setTooltip ("Add a bus: choose it at the bottom of a strip to send that track to it");
    addBusButton.onClick = [this] { if (onAddBus) onAddBus(); };
    stripHolder.addAndMakeVisible (addBusButton);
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

    // The selected effect may be gone (removed, undone, track deleted).
    if (findSelectedEffect() == nullptr)
        selectedTrack = selectedEffect = 0;
    selectEffect (selectedTrack, selectedEffect);
}

const MixContent::Strip::Effect* MixView::findSelectedEffect (juce::String* trackName) const
{
    for (const auto& strip : content.strips)
        if (strip.trackId == selectedTrack)
            for (const auto& fx : strip.effects)
                if (fx.effectId == selectedEffect)
                {
                    if (trackName != nullptr)
                        *trackName = strip.name;
                    return &fx;
                }
    return nullptr;
}

void MixView::setHighlightedTrack (juce::uint64 trackId)
{
    if (highlightedTrack == trackId)
        return;
    highlightedTrack = trackId;
    for (size_t i = 0; i < strips.size() && i < content.strips.size(); ++i)
    {
        strips[i]->repaint();
        if (content.strips[i].trackId == trackId && trackId != 0)
        {
            const auto x = viewport.getViewPositionX();
            const auto box = strips[i]->getBounds();
            if (box.getX() < x || box.getRight() > x + viewport.getViewWidth())
                viewport.setViewPosition (std::max (0, box.getCentreX() - viewport.getViewWidth() / 2), 0);
        }
    }
}

void MixView::selectEffect (juce::uint64 trackId, juce::uint64 effectId)
{
    selectedTrack = trackId;
    selectedEffect = effectId;
    juce::String trackName;
    const auto* fx = findSelectedEffect (&trackName);
    if (fx == nullptr)
        selectedTrack = selectedEffect = 0;
    else
        effectPanel->setEffect (trackId, trackName, *fx);
    effectPanel->setVisible (fx != nullptr);

    for (auto& s : strips)
        s->updateEffectButtons();
    resized();
    repaint();
}

juce::Slider* MixView::getEffectKnob (const juce::String& parameterId)
{
    return effectPanel->isVisible() ? effectPanel->findKnob (parameterId) : nullptr;
}

void MixView::showEffectMenu (juce::uint64 trackId, const MixContent::Strip::Effect& fx)
{
    juce::PopupMenu menu;
    menu.addItem (1, "Edit Settings");
    if (fx.isPlugin)
        menu.addItem (4, "Open Plug-in Window", fx.available);
    menu.addItem (2, fx.enabled ? "Bypass" : "Enable");
    menu.addSeparator();
    menu.addItem (3, "Remove");
    juce::Component::SafePointer<MixView> view (this);
    const auto id = fx.effectId;
    const auto enabled = fx.enabled;
    menu.showMenuAsync (juce::PopupMenu::Options(), [view, trackId, id, enabled] (int result)
    {
        if (view == nullptr)
            return;
        if (result == 1)
            view->selectEffect (trackId, id);
        else if (result == 2 && view->onSetEffectEnabled)
            view->onSetEffectEnabled (trackId, id, ! enabled);
        else if (result == 3 && view->onRemoveEffect)
            view->onRemoveEffect (trackId, id);
        else if (result == 4 && view->onOpenPluginWindow)
            view->onOpenPluginWindow (trackId, id);
    });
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

juce::ComboBox* MixView::getOutputBox (juce::uint64 trackId)
{
    for (auto& s : strips)
        if (s->getTrackId() == trackId)
            return &s->outputBox;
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
    if (effectPanel != nullptr && effectPanel->isVisible())
    {
        // Beside the strips when the panel is low, so that the faders stay in reach.
        if (area.getHeight() < 460 && area.getWidth() > 760)
            effectPanel->setBounds (area.removeFromRight (juce::jmin (560, area.getWidth() / 2)));
        else
            effectPanel->setBounds (area.removeFromBottom (effectPanelHeight));
    }
    master->setBounds (area.removeFromRight (stripWidth + 12));
    viewport.setBounds (area);
    const auto height = std::max (0, area.getHeight() - viewport.getScrollBarThickness());
    stripHolder.setSize ((int) (strips.size() + 1) * stripWidth, height);
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setBounds ((int) i * stripWidth, 0, stripWidth, height);
    addBusButton.setBounds (juce::Rectangle<int> ((int) strips.size() * stripWidth, 0, stripWidth, 34).reduced (8, 6));
    addBusButton.setVisible (! strips.empty());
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
