// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>

namespace aurora::desktop::theme
{
    inline const juce::Colour background   { 0xff1e1e1e };
    inline const juce::Colour panel        { 0xff252525 };
    inline const juce::Colour panelRaised  { 0xff2c2c2c };
    inline const juce::Colour statusBar    { 0xff191919 };
    inline const juce::Colour outline      { 0xff383838 };
    inline const juce::Colour text         { 0xffe8ecf4 };
    inline const juce::Colour dimText      { 0xff8a93a6 };
    inline const juce::Colour accent       { 0xff6fd3c7 };
    inline const juce::Colour playing      { 0xff58c46b };
    inline const juce::Colour playingButton { 0xff193b25 };
    inline const juce::Colour controlStrip { 0xff111318 };
    inline const juce::Colour record       { 0xffe05050 };
    inline const juce::Colour error        { 0xffe0645c };
    inline const juce::Colour banner       { 0xffa83d18 };
    inline const juce::Colour midiNote     { 0xffb9bdf5 };
    inline const juce::Colour lane         { 0xff202020 };
    inline const juce::Colour laneAlternate { 0xff222222 };
    inline const juce::Colour playhead     { 0xffffd166 };
    inline const juce::Colour muteActive   { 0xffd9883b };
    inline const juce::Colour soloActive   { 0xffc9b23c };
    inline const juce::Colour recordActive { 0xffc03030 };
    inline const juce::Colour recordingTake { 0xffd64545 };
    inline const juce::Colour recordingText { 0xffff6b6b };

    // Track identifiers survive project reopen, so their palette assignment does too.
    inline const juce::Colour trackPalette[] {
        juce::Colour { 0xff4e9a8a }, juce::Colour { 0xff648fc0 },
        juce::Colour { 0xffaa7fb5 }, juce::Colour { 0xffc27a72 },
        juce::Colour { 0xffc39856 }, juce::Colour { 0xff83a85d },
        juce::Colour { 0xff5e9fb0 }, juce::Colour { 0xffb16e91 },
        juce::Colour { 0xff8b8fc2 }, juce::Colour { 0xffa58c62 }
    };

    inline juce::Colour trackColour (juce::uint64 trackId)
    {
        constexpr auto paletteSize = sizeof (trackPalette) / sizeof (trackPalette[0]);
        return trackPalette[static_cast<std::size_t> (trackId % paletteSize)];
    }
    // Clip colours are intentionally independent of the per-track header palette.
    inline const juce::Colour clipAudio    { 0xff3478b8 };
    inline const juce::Colour clipMidi     { 0xff3b9b68 };
    inline const juce::Colour clipVocal    { 0xff9b65b5 };

    /** Dark LookAndFeel used by the whole app. */
    class AuroraLookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        AuroraLookAndFeel();
    };
}
