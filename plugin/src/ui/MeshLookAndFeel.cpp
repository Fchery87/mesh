#include "MeshLookAndFeel.h"

namespace mesh::ui {

MeshLookAndFeel::MeshLookAndFeel() {
    setColour(juce::ResizableWindow::backgroundColourId, colour(bgChassis));
    setColour(juce::Label::textColourId, colour(inkPrimary));
    setColour(juce::TextButton::buttonColourId, colour(bgControl));
    setColour(juce::TextButton::buttonOnColourId, colour(bgSegmentActive));
    setColour(juce::TextButton::textColourOffId, colour(inkSecondary));
    setColour(juce::TextButton::textColourOnId, colour(inkBright));
    setColour(juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour(juce::ComboBox::textColourId, colour(inkPrimary));
    setColour(juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    setColour(juce::ComboBox::arrowColourId, colour(inkSecondary));
    setColour(juce::PopupMenu::backgroundColourId, colour(bgControl));
    setColour(juce::PopupMenu::textColourId, colour(inkPrimary));
    setColour(juce::PopupMenu::highlightedBackgroundColourId, colour(bgControlHover));
    setColour(juce::PopupMenu::highlightedTextColourId, colour(inkBright));
    setColour(juce::TextEditor::backgroundColourId, colour(bgTelemetry));
    setColour(juce::TextEditor::textColourId, colour(inkBright));
    setColour(juce::TextEditor::highlightColourId, colour(accentBrass).withAlpha(0.35f));
    setColour(juce::TextEditor::outlineColourId, colour(accentBrass));
    setColour(juce::TextEditor::focusedOutlineColourId, colour(accentBrass));
    setColour(juce::Slider::backgroundColourId, colour(bgSegmentTrack));
    setColour(juce::Slider::thumbColourId, colour(inkPrimary));
    setColour(juce::Slider::trackColourId, colour(accentBrass));
    setColour(juce::Slider::textBoxTextColourId, colour(inkPrimary));
    setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
}

void MeshLookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                           const juce::Colour& backgroundColour,
                                           bool shouldDrawButtonAsHighlighted,
                                           bool shouldDrawButtonAsDown) {
    auto area = button.getLocalBounds().toFloat().reduced(0.5f);
    const bool on = button.getToggleState();
    const float alpha = button.isEnabled() ? 1.0f : 0.4f;
    auto fill = on ? colour(bgSegmentActive) : backgroundColour;
    if (shouldDrawButtonAsDown) {
        fill = fill.brighter(0.08f);
    } else if (shouldDrawButtonAsHighlighted) {
        fill = fill.brighter(0.04f);
    }
    g.setColour(fill.withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(area, 4.0f);
    g.setColour((on ? colour(accentBrass) : colour(borderControl)).withMultipliedAlpha(alpha));
    g.drawRoundedRectangle(area, 4.0f, 1.0f);
}

void MeshLookAndFeel::drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool) {
    g.setFont(monoFont(10.5f, true));
    const float alpha = button.isEnabled() ? 1.0f : 0.4f;
    g.setColour((button.getToggleState() ? colour(accentBrassText) : colour(inkSecondary))
                    .withMultipliedAlpha(alpha));
    g.drawText(button.getButtonText().toUpperCase(), button.getLocalBounds(),
               juce::Justification::centred, false);
}

void MeshLookAndFeel::drawComboBox(juce::Graphics& g, int width, int height, bool, int, int, int,
                                   int, juce::ComboBox& box) {
    const auto area = juce::Rectangle<float>(0.5f, 0.5f, static_cast<float>(width) - 1.0f,
                                             static_cast<float>(height) - 1.0f);
    g.setColour(colour(bgControl));
    g.fillRoundedRectangle(area, 4.0f);
    g.setColour(box.isMouseOver() ? colour(borderControlHover) : colour(borderControl));
    g.drawRoundedRectangle(area, 4.0f, 1.0f);

    juce::Path chevron;
    const float cx = static_cast<float>(width) - 12.0f;
    const float cy = static_cast<float>(height) * 0.5f;
    chevron.startNewSubPath(cx - 3.5f, cy - 1.5f);
    chevron.lineTo(cx, cy + 2.0f);
    chevron.lineTo(cx + 3.5f, cy - 1.5f);
    g.setColour(colour(inkSecondary));
    g.strokePath(chevron, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));
}

void MeshLookAndFeel::positionComboBoxText(juce::ComboBox& box, juce::Label& label) {
    label.setBounds(8, 1, box.getWidth() - 26, box.getHeight() - 2);
    label.setFont(monoFont(10.5f));
    label.setJustificationType(juce::Justification::centredLeft);
}

void MeshLookAndFeel::drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height,
                                       float sliderPos, float, float,
                                       const juce::Slider::SliderStyle style,
                                       juce::Slider& slider) {
    juce::ignoreUnused(slider);
    if (style != juce::Slider::LinearHorizontal) {
        LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, sliderPos, 0.0f, 0.0f, style,
                                         slider);
        return;
    }
    const float centreY = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
    const float left = static_cast<float>(x);
    const float right = static_cast<float>(x + width);
    const float trackHeight = 4.0f;

    g.setColour(colour(bgSegmentTrack));
    g.fillRoundedRectangle(left, centreY - trackHeight * 0.5f, right - left, trackHeight, 2.0f);

    const bool bipolar = (slider.getMinimum() < 0.0) && (slider.getMaximum() > 0.0);
    const float anchor = bipolar ? (left + (right - left) * 0.5f) : left;
    g.setColour(colour(accentBrassFill));
    g.fillRoundedRectangle(std::min(anchor, sliderPos), centreY - trackHeight * 0.5f,
                           std::fabs(sliderPos - anchor), trackHeight, 2.0f);

    const juce::Rectangle<float> thumb(sliderPos - 5.0f, centreY - 5.0f, 10.0f, 10.0f);
    g.setColour(colour(inkBright));
    g.fillEllipse(thumb);
    g.setColour(colour(bgChassis));
    g.drawEllipse(thumb, 1.4f);
}

void MeshLookAndFeel::fillTextEditorBackground(juce::Graphics& g, int width, int height,
                                               juce::TextEditor&) {
    g.setColour(colour(bgTelemetry));
    g.fillRoundedRectangle(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 3.0f);
}

void MeshLookAndFeel::drawTextEditorOutline(juce::Graphics& g, int width, int height,
                                            juce::TextEditor& editor) {
    g.setColour(editor.hasKeyboardFocus(true) ? colour(accentBrass) : colour(borderControl));
    g.drawRoundedRectangle(0.5f, 0.5f, static_cast<float>(width) - 1.0f,
                           static_cast<float>(height) - 1.0f, 3.0f, 1.0f);
}

juce::Font MeshLookAndFeel::getComboBoxFont(juce::ComboBox&) {
    return monoFont(11.0f);
}

juce::Font MeshLookAndFeel::getLabelFont(juce::Label&) {
    return monoFont(10.5f);
}

juce::Font MeshLookAndFeel::getTextButtonFont(juce::TextButton&, int buttonHeight) {
    return monoFont(juce::jmin(12.0f, static_cast<float>(buttonHeight) * 0.5f), true);
}

} // namespace mesh::ui
