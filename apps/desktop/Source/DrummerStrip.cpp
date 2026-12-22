// SPDX-License-Identifier: AGPL-3.0-only
#include "DrummerStrip.h"

#include "Theme.h"

namespace aurora::desktop
{
namespace
{
    constexpr int fakeId = 1, externalId = 2;
    juce::String text (const char* utf8) { return juce::String::fromUTF8 (utf8); }
}

DrummerStrip::DrummerStrip()
{
    toggle.setButtonText (text ("跟着我打鼓"));
    toggle.setColour (juce::ToggleButton::textColourId, theme::text);
    toggle.onClick = [this]
    {
        notice.clear();
        if (onEnabled)
            onEnabled (toggle.getToggleState());
    };

    source.addItem (text ("假大脑（内建）"), fakeId);
    source.addItem (text ("外部大脑"), externalId);
    source.setSelectedId (fakeId, juce::dontSendNotification);
    source.onChange = [this]
    {
        notice.clear();
        if (onSourceChosen)
            onSourceChosen (source.getSelectedId() == externalId);
    };

    backButton.setButtonText (text ("切回假大脑"));
    backButton.setColour (juce::TextButton::buttonColourId, theme::wine);
    backButton.onClick = [this]
    {
        notice.clear();
        if (onSourceChosen)
            onSourceChosen (false);
    };

    status.setFont (juce::FontOptions (13.0f));
    status.setColour (juce::Label::textColourId, theme::dimText);

    for (auto* c : std::initializer_list<juce::Component*> { &toggle, &source, &backButton, &status })
        addAndMakeVisible (c);
    refresh();
}

void DrummerStrip::setState (const State& s)
{
    if (s == state)
        return;
    state = s;
    refresh();
}

void DrummerStrip::setNotice (const juce::String& n)
{
    notice = n;
    refresh();
}

void DrummerStrip::refresh()
{
    toggle.setToggleState (state.enabled, juce::dontSendNotification);
    source.setSelectedId (state.external ? externalId : fakeId, juce::dontSendNotification);
    backButton.setEnabled (state.external);

    status.setText (notice.isNotEmpty() ? notice
                    : ! state.enabled ? text (state.externalConnected ? "外部大脑已连上" : "请戴耳机，麦克风才不会听到鼓声")
                    : state.bpm > 0.0 ? text ("正在打鼓，每分钟 ") + juce::String (state.bpm, 1) + text (" 拍")
                                      : text ("在等大脑听出第一拍"),
                    juce::dontSendNotification);
}

void DrummerStrip::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::outline);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
}

void DrummerStrip::resized()
{
    auto area = getLocalBounds().reduced (16, 10);
    toggle.setBounds (area.removeFromLeft (130));
    area.removeFromLeft (8);
    source.setBounds (area.removeFromLeft (160));
    area.removeFromLeft (8);
    backButton.setBounds (area.removeFromLeft (110));
    area.removeFromLeft (12);
    status.setBounds (area);
}
} // namespace aurora::desktop
