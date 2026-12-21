// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop::theme
{
    inline const juce::Colour background   { 0xff15171c };
    inline const juce::Colour panel        { 0xff1c1f26 };
    inline const juce::Colour panelRaised  { 0xff242833 };
    inline const juce::Colour statusBar    { 0xff0e0f13 };
    inline const juce::Colour outline      { 0xff2e3340 };
    inline const juce::Colour text         { 0xffe8ecf4 };
    inline const juce::Colour dimText      { 0xff8a93a6 };
    inline const juce::Colour accent       { 0xff6fd3c7 };
    inline const juce::Colour playing      { 0xff58c46b };
    inline const juce::Colour playingButton { 0xff193b25 };
    inline const juce::Colour controlStrip { 0xff111318 };
    inline const juce::Colour record       { 0xffe05050 };
    inline const juce::Colour recordButton { 0xffc03030 };
    inline const juce::Colour error        { 0xffe0645c };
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
