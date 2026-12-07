// SPDX-License-Identifier: AGPL-3.0-only
#include "Theme.h"

namespace aurora::desktop::theme
{

AuroraLookAndFeel::AuroraLookAndFeel()
    : LookAndFeel_V4 (LookAndFeel_V4::getDarkColourScheme())
{
    setColour (juce::ResizableWindow::backgroundColourId, background);
    setColour (juce::DocumentWindow::backgroundColourId, background);

    setColour (juce::TextButton::buttonColourId, panelRaised);
    setColour (juce::TextButton::buttonOnColourId, playing.darker (0.3f));
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, text);

    setColour (juce::Label::textColourId, text);
    setColour (juce::Label::textWhenEditingColourId, text);
    setColour (juce::Label::backgroundWhenEditingColourId, panelRaised);
    setColour (juce::Label::outlineWhenEditingColourId, accent);
    setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.4f));

    setColour (juce::TabbedComponent::backgroundColourId, panel);
    setColour (juce::TabbedComponent::outlineColourId, outline);
    setColour (juce::TabbedButtonBar::tabTextColourId, dimText);
    setColour (juce::TabbedButtonBar::frontTextColourId, text);

    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.25f));
}

} // namespace aurora::desktop::theme
