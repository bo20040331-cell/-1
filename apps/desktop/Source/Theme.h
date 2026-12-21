// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cstddef>

namespace aurora::desktop::theme
{
    inline const juce::Colour background { 0xff1c1a22 };
    inline const juce::Colour lane { 0xff221f29 };
    inline const juce::Colour laneAlternate { 0xff25222d };
    inline const juce::Colour ruler { 0xff27232f };
    inline const juce::Colour trackHeader { 0xff2b2734 };
    inline const juce::Colour trackHeaderTop { 0xff2e2a37 };
    inline const juce::Colour trackHeaderBottom { 0xff2a2632 };
    inline const juce::Colour controlStrip { 0xff332d3e };
    inline const juce::Colour controlStripBottom { 0xff2c2736 };
    inline const juce::Colour panel { 0xff2e2a37 };
    inline const juce::Colour panelRaised { 0xff2e2a37 };
    inline const juce::Colour statusBar { 0xff1c1a22 };
    inline const juce::Colour button { 0xff3a3446 };
    inline const juce::Colour buttonHover { 0xff453e54 };
    inline const juce::Colour buttonPressed { 0xff524866 };
    inline const juce::Colour outline { 0xff3d3748 };
    inline const juce::Colour accent { 0xffb9a3e3 };
    inline const juce::Colour text { 0xffe8e4ef };
    inline const juce::Colour dimText { 0xffa9a2b6 };
    inline const juce::Colour disabledText { 0xff6e6879 };
    inline const juce::Colour grid { 0xff34303d };
    inline const juce::Colour barLine { 0xff423c4e };
    inline const juce::Colour playhead { 0xfff2eef8 };
    inline const juce::Colour record { 0xffe0565b };
    inline const juce::Colour recordActive { 0xff9d3037 };
    inline const juce::Colour playing { 0xff5cc08a };
    inline const juce::Colour playingActive { 0xff3f8f64 };
    inline const juce::Colour stopped { 0xff8a8494 };
    inline const juce::Colour error { 0xffe0565b };
    inline const juce::Colour banner { 0xffa83d18 };
    inline const juce::Colour muteActive { 0xffc78a50 };
    inline const juce::Colour soloActive { 0xffc5ae5d };
    inline const juce::Colour pianoWhiteRow { 0xff302b39 };
    inline const juce::Colour pianoBlackRow { 0xff282330 };
    inline const juce::Colour pianoWhiteKey { 0xffc9c1d3 };
    inline const juce::Colour pianoBlackKey { 0xff494253 };
    inline const juce::Colour noteOutline { 0xff1c1a22 };
    inline const juce::Colour midiNote { 0xffb5e8cd };
    inline const juce::Colour clipAudio { 0xff5b8bd9 };
    inline const juce::Colour clipMidi { 0xff5db58a };
    inline const juce::Colour clipAudioWave { 0xffa9c6f5 };
    inline const juce::Colour clipMidiNote { 0xffb5e8cd };
    inline constexpr float clipTitleOverlayAlpha = 0.28f;
    inline const juce::Colour recordingTake { 0xffd64545 };
    inline const juce::Colour recordingText { 0xffff6b6b };

    // Stable track IDs retain their muted, distinct track accents.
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
    // Clip colours are intentionally independent of the per-track header palette.
    inline const juce::Colour clipVocal    { 0xff9b65b5 };

    // TextButton supplies the selected off/on colour and the interaction flags
    // separately. Keep the default palette states distinct while preserving
    // semantic on-colours chosen by individual buttons.
    inline juce::Colour buttonBackground (juce::Colour backgroundColour,
                                          bool highlighted, bool down,
                                          bool enabled = true)
    {
        auto result = backgroundColour;
        if (backgroundColour == button)
            result = down ? buttonPressed : highlighted ? buttonHover : button;
        else if (backgroundColour != buttonPressed)
            result = down ? backgroundColour.darker (0.12f)
                          : highlighted ? backgroundColour.brighter (0.12f) : backgroundColour;

        return enabled ? result : result.withMultipliedAlpha (0.5f);
    }

    class AuroraLookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        AuroraLookAndFeel();
        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&,
                                   bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    };
}
