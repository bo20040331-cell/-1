// SPDX-License-Identifier: AGPL-3.0-only

#include "../../apps/desktop/Source/Theme.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>

using aurora::desktop::theme::trackColour;
namespace theme = aurora::desktop::theme;

namespace
{
    double linearChannel (juce::uint8 channel)
    {
        const auto value = channel / 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow ((value + 0.055) / 1.055, 2.4);
    }

    double luminance (juce::Colour colour)
    {
        return 0.2126 * linearChannel (colour.getRed()) + 0.7152 * linearChannel (colour.getGreen())
             + 0.0722 * linearChannel (colour.getBlue());
    }

    double contrast (juce::Colour a, juce::Colour b)
    {
        const auto light = std::max (luminance (a), luminance (b));
        const auto dark = std::min (luminance (a), luminance (b));
        return (light + 0.05) / (dark + 0.05);
    }

}

TEST_CASE ("Track palette assignment is stable and wraps after ten colours", "[ui][theme]")
{
    CHECK (trackColour (17) == trackColour (17));
    CHECK (trackColour (0) != trackColour (1));
    CHECK (trackColour (10) == trackColour (0));
}

TEST_CASE ("Track clip palette gives light audio and dark MIDI fills with readable details", "[ui][theme]")
{
    for (std::size_t i = 0; i < std::size (theme::trackPalette); ++i)
    {
        const auto audio = theme::clipFill (i, false);
        const auto midi = theme::clipFill (i, true);
        INFO ("track " << i << " audio #" << audio.toString().toStdString()
              << " MIDI #" << midi.toString().toStdString());
        CHECK (audio.getAlpha() == 255);
        CHECK (midi.getAlpha() == 255);
        CHECK (std::abs (audio.getLightness() - 0.66f) < 0.02f);
        CHECK (std::abs (midi.getLightness() - 0.29f) < 0.02f);
        CHECK (luminance (audio) / luminance (midi) >= 2.0);
        CHECK (contrast (theme::clipText (i, false), audio) >= 4.5);
        CHECK (contrast (theme::clipDetail (i, false), audio) >= 3.0);
        CHECK (contrast (theme::clipText (i, true), midi) >= 4.5);
        CHECK (contrast (theme::clipDetail (i, true), midi) >= 3.0);
        CHECK (contrast (theme::clipBorder (i, true), theme::lane) >= 2.0);
        CHECK (contrast (theme::clipBorder (i, true), theme::laneAlternate) >= 2.0);
        CHECK (luminance (theme::clipBorder (i, false)) > luminance (audio));
        CHECK (audio != theme::clipFill (i + 1, false));
        CHECK (midi != theme::clipFill (i + 1, true));
    }
    const auto fifthAudio = theme::clipFill (4, false);
    const auto tenthAudio = theme::clipFill (9, false);
    const auto redDelta = (int) fifthAudio.getRed() - (int) tenthAudio.getRed();
    const auto greenDelta = (int) fifthAudio.getGreen() - (int) tenthAudio.getGreen();
    const auto blueDelta = (int) fifthAudio.getBlue() - (int) tenthAudio.getBlue();
    CHECK (std::sqrt (redDelta * redDelta + greenDelta * greenDelta + blueDelta * blueDelta) >= 20.0);
}

TEST_CASE ("Button backgrounds preserve semantic on-colours and show default states", "[ui][theme]")
{
    const auto semanticOn = theme::muteActive;
    CHECK (theme::buttonBackground (semanticOn, false, false) == semanticOn);
    CHECK (theme::buttonBackground (semanticOn, false, true) != theme::buttonPressed);
    CHECK (theme::buttonBackground (theme::button, false, false) == theme::button);
    CHECK (theme::buttonBackground (theme::button, true, false) == theme::buttonHover);
    CHECK (theme::buttonBackground (theme::button, false, true) == theme::buttonPressed);
    CHECK (theme::buttonBackground (theme::buttonPressed, true, false) == theme::buttonPressed);
    CHECK (theme::buttonBackground (theme::wine, false, false) == theme::wine);
    CHECK (theme::buttonBackground (theme::wine, true, false) == theme::wine.brighter (0.12f));
    CHECK (theme::buttonBackground (theme::wine, false, true) == theme::buttonPressed);
    CHECK (theme::buttonBackground (theme::button, false, false, false).getAlpha() < theme::button.getAlpha());
}

TEST_CASE ("Theme text meets WCAG AA on every interface surface", "[ui][theme]")
{
    const juce::Colour surfaces[] { theme::background, theme::lane, theme::laneAlternate, theme::ruler,
                                    theme::trackHeaderTop, theme::trackHeaderBottom, theme::controlStrip,
                                    theme::controlStripBottom, theme::panel };
    for (const auto surface : surfaces)
    {
        INFO ("surface #" << surface.toString().toStdString());
        CHECK (contrast (theme::text, surface) >= 4.5);
        CHECK (contrast (theme::dimText, surface) >= 4.5);
    }
    const juce::Colour buttonSurfaces[] { theme::button, theme::buttonHover, theme::buttonPressed };
    for (const auto surface : buttonSurfaces)
    {
        INFO ("button #" << surface.toString().toStdString());
        CHECK (contrast (theme::text, surface) >= 4.5);
    }
}

TEST_CASE ("Button on-state labels meet their contrast targets", "[ui][theme]")
{
    CHECK (contrast (theme::background, theme::muteActive) >= 4.5);
    CHECK (contrast (theme::background, theme::soloActive) >= 4.5);
    CHECK (contrast (theme::background, theme::accent) >= 4.5);
    CHECK (contrast (theme::text, theme::recordActive) >= 4.5);
    CHECK (contrast (theme::text, theme::playing.darker (0.75f)) >= 4.5);
}

TEST_CASE ("Theme uses approved base and wine colours", "[ui][theme]")
{
    CHECK (theme::background == juce::Colour (0xff1c1a22));
    CHECK (theme::lane == juce::Colour (0xff221f29));
    CHECK (theme::laneAlternate == juce::Colour (0xff25222d));
    CHECK (theme::ruler == juce::Colour (0xff27232f));
    CHECK (theme::trackHeaderTop == juce::Colour (0xff2e2a37));
    CHECK (theme::trackHeaderBottom == juce::Colour (0xff2a2632));
    CHECK (theme::controlStrip == juce::Colour (0xff332d3e));
    CHECK (theme::controlStripBottom == juce::Colour (0xff2c2736));
    CHECK (theme::panel == juce::Colour (0xff2e2a37));
    CHECK (theme::button == juce::Colour (0xff3a3446));
    CHECK (theme::buttonHover == juce::Colour (0xff453e54));
    CHECK (theme::buttonPressed == juce::Colour (0xff524866));
    CHECK (theme::accent == juce::Colour (0xffb9a3e3));
    CHECK (theme::wine == juce::Colour (0xff8e3b54));
    CHECK (theme::wineSoft == juce::Colour (0xffc98a9e));
    CHECK (contrast (theme::text, theme::wine) >= 4.5);
    CHECK (contrast (theme::wineSoft, theme::panel) >= 4.5);
    CHECK (contrast (theme::tabFrontText, theme::panel) >= 4.5);
    CHECK (theme::wine != theme::record);
    CHECK (theme::wine != theme::recordActive);
}

TEST_CASE ("Theme area colours are distinct", "[ui][theme]")
{
    const juce::Colour surfaces[] { theme::background, theme::statusBar, theme::lane, theme::laneAlternate,
                                    theme::panel, theme::panelRaised, theme::controlStrip, theme::button,
                                    theme::buttonHover, theme::outline };
    for (size_t i = 0; i < std::size (surfaces); ++i)
        for (size_t j = i + 1; j < std::size (surfaces); ++j)
            if ((i != 0 || j != 1) && (i != 4 || j != 5)) // statusBar/background and panel/panelRaised intentionally match
                CHECK (surfaces[i] != surfaces[j]);
}
