// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>

namespace aurora::desktop::theme
{
    inline const juce::Colour background   { 0xff1e1b24 };
    inline const juce::Colour statusBar    { 0xff18151d };
    inline const juce::Colour lane         { 0xff221e29 };
    inline const juce::Colour laneAlternate { 0xff272230 };
    inline const juce::Colour panel        { 0xff2d2836 };
    inline const juce::Colour panelRaised  { 0xff383143 };
    inline const juce::Colour controlStrip { 0xff2a2230 };
    inline const juce::Colour button       { 0xff3d3549 };
    inline const juce::Colour buttonHover  { 0xff494055 };
    inline const juce::Colour outline      { 0xff463e52 };
    inline const juce::Colour text         { 0xffece8f2 };
    inline const juce::Colour dimText      { 0xffb7b0c2 };
    inline const juce::Colour accent       { 0xffb7a3d0 };
    inline const juce::Colour playing      { 0xff62ad70 };
    inline const juce::Colour error        { 0xffe0645c };
    inline const juce::Colour banner       { 0xffa83d18 };
    inline const juce::Colour pianoWhiteRow { 0xff302b39 };
    inline const juce::Colour pianoBlackRow { 0xff282330 };
    inline const juce::Colour pianoWhiteKey { 0xffc9c1d3 };
    inline const juce::Colour pianoBlackKey { 0xff494253 };
    inline const juce::Colour noteOutline   { 0xff18151d };
    inline const juce::Colour midiNote      { 0xffb7a3d0 };
    inline const juce::Colour playhead     { 0xffffd166 };
    inline const juce::Colour muteActive   { 0xffc78a50 };
    inline const juce::Colour soloActive   { 0xffc5ae5d };
    inline const juce::Colour record       { 0xffe05050 };
    inline const juce::Colour recordActive { 0xffc03030 };
    inline const juce::Colour recordingTake { 0xffd64545 };
    inline const juce::Colour recordingText { 0xffff6b6b };

    // Track identifiers survive project reopen, so their palette assignment does too.
    inline const juce::Colour trackPalette[] {
        juce::Colour { 0xff6e9d91 }, juce::Colour { 0xff7895b3 },
        juce::Colour { 0xffa889b1 }, juce::Colour { 0xffb9827d },
        juce::Colour { 0xffb99a6a }, juce::Colour { 0xff8da873 },
        juce::Colour { 0xff719eaa }, juce::Colour { 0xffad7f96 },
        juce::Colour { 0xff8c91b4 }, juce::Colour { 0xffa39475 }
    };

    inline juce::Colour trackColour (juce::uint64 trackId)
    {
        constexpr auto paletteSize = sizeof (trackPalette) / sizeof (trackPalette[0]);
        return trackPalette[static_cast<std::size_t> (trackId % paletteSize)];
    }

    /** Dark LookAndFeel used by the whole app. */
    class AuroraLookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        AuroraLookAndFeel();
    };
}
