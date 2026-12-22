// SPDX-License-Identifier: AGPL-3.0-only
#include "Theme.h"

namespace aurora::desktop::theme
{

AuroraLookAndFeel::AuroraLookAndFeel()
    : LookAndFeel_V4 (LookAndFeel_V4::getDarkColourScheme())
{
    setColour (juce::ResizableWindow::backgroundColourId, background);
    setColour (juce::DocumentWindow::backgroundColourId, background);

    setColour (juce::TextButton::buttonColourId, button);
    setColour (juce::TextButton::buttonOnColourId, wine);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, text);
    setColour (juce::Slider::thumbColourId, wineSoft);
    setColour (juce::Slider::trackColourId, wineSoft);
    setColour (juce::ComboBox::backgroundColourId, button);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::outlineColourId, outline);

    setColour (juce::Label::textColourId, text);
    setColour (juce::Label::textWhenEditingColourId, text);
    setColour (juce::Label::backgroundWhenEditingColourId, panelRaised);
    setColour (juce::Label::outlineWhenEditingColourId, accent);
    setColour (juce::TextEditor::backgroundColourId, background);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, outline);
    setColour (juce::TextEditor::focusedOutlineColourId, accent);
    setColour (juce::CaretComponent::caretColourId, accent);
    setColour (juce::ScrollBar::thumbColourId, buttonPressed);
    setColour (juce::ListBox::backgroundColourId, background);
    setColour (juce::ToggleButton::tickColourId, accent);
    setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.4f));

    setColour (juce::TabbedComponent::backgroundColourId, panel);
    setColour (juce::TabbedComponent::outlineColourId, outline);
    setColour (juce::TabbedButtonBar::tabTextColourId, dimText);
    setColour (juce::TabbedButtonBar::frontTextColourId, tabFrontText);

    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedTextColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.25f));
}

void AuroraLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& buttonComponent,
                                               const juce::Colour& backgroundColour, bool highlighted, bool down)
{
    const auto colour = buttonBackground (backgroundColour, highlighted, down, buttonComponent.isEnabled());
    g.setColour (colour);
    g.fillRoundedRectangle (buttonComponent.getLocalBounds().toFloat(), 3.0f);
}

} // namespace aurora::desktop::theme
