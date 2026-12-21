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

    juce::Colour composite (juce::Colour foreground, juce::Colour background)
    {
        const auto alpha = (double) foreground.getAlpha() / 255.0;
        const auto channel = [alpha] (juce::uint8 front, juce::uint8 back)
        {
            return (juce::uint8) juce::jlimit (0, 255, juce::roundToInt (front * alpha + back * (1.0 - alpha)));
        };
        return juce::Colour::fromRGB (channel (foreground.getRed(), background.getRed()),
                                      channel (foreground.getGreen(), background.getGreen()),
                                      channel (foreground.getBlue(), background.getBlue()));
    }
}

TEST_CASE ("Track palette assignment is stable and wraps after ten colours", "[ui][theme]")
{
    CHECK (trackColour (17) == trackColour (17));
    CHECK (trackColour (0) != trackColour (1));
    CHECK (trackColour (10) == trackColour (0));
}

TEST_CASE ("Clip colours identify clip type independently of track colours", "[ui][theme]")
{
    CHECK (theme::clipAudio != theme::clipMidi);
    CHECK (theme::clipMidi != theme::clipVocal);
    CHECK (theme::clipAudio != theme::clipVocal);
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
    CHECK (contrast (theme::text, theme::playing.darker (0.5f)) >= 4.5);
}

TEST_CASE ("Theme uses the approved palette and 35 percent clip fills", "[ui][theme]")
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
    CHECK (theme::clipAudio == juce::Colour (0xff5b8bd9));
    CHECK (theme::clipMidi == juce::Colour (0xff5db58a));
    CHECK (theme::clipAudio.withAlpha (0.35f).getAlpha() == 89);
    CHECK (theme::clipMidi.withAlpha (0.35f).getAlpha() == 89);
    CHECK (theme::clipAudioWave == juce::Colour (0xffa9c6f5));
    CHECK (theme::clipMidiNote == juce::Colour (0xffb5e8cd));
}

TEST_CASE ("Clip title text meets WCAG AA on 35 percent fills composited over track rows", "[ui][theme]")
{
    const juce::Colour rowSurfaces[] { theme::lane, theme::laneAlternate };
    const juce::Colour clipColours[] { theme::clipAudio, theme::clipMidi };
    for (const auto row : rowSurfaces)
        for (const auto clip : clipColours)
        {
            const auto clipBody = composite (clip.withAlpha (0.35f), row);
            const auto actualFill = composite (clip.withAlpha (theme::clipTitleOverlayAlpha), clipBody);
            INFO ("clip fill #" << actualFill.toString().toStdString());
            INFO ("text contrast " << contrast (theme::text, actualFill));
            CHECK (contrast (theme::text, actualFill) >= 4.5);
        }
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
