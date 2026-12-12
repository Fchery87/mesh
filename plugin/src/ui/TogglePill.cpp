#include "TogglePill.h"

#include "PluginProcessor.h"

namespace mesh::ui {
namespace {

struct PillColours {
    juce::Colour fill;
    juce::Colour border;
    juce::Colour text;
};

PillColours coloursFor(PillStyle style, bool on) {
    if (!on) {
        return {colour(bgControl), colour(borderControl), colour(inkSecondary)};
    }
    switch (style) {
    case PillStyle::brass:
    case PillStyle::gang:
        return {colour(accentBrassFill), colour(accentBrass), colour(accentBrassText)};
    case PillStyle::oxide:
        return {colour(accentOxideFill), colour(accentOxide), colour(accentOxideText)};
    case PillStyle::bypass:
        return {colour(bgSegmentActive), colour(inkMuted), colour(inkBright)};
    case PillStyle::neutral:
    default:
        return {colour(bgSegmentActive), colour(borderControlHover), colour(inkBright)};
    }
}

} // namespace

TogglePill::TogglePill(MeshAudioProcessor& processor, juce::String parameterId,
                       juce::String leftText, juce::String offText, juce::String onText,
                       PillStyle style, bool showState)
    : processor_(processor), parameterId_(std::move(parameterId)), leftText_(std::move(leftText)),
      offText_(std::move(offText)), onText_(std::move(onText)), style_(style),
      showState_(showState) {
    parameter_ = dynamic_cast<juce::RangedAudioParameter*>(
        processor_.valueTreeState().getParameter(parameterId_));
    jassert(parameter_ != nullptr);
    if (parameter_ != nullptr) {
        attachment_ = std::make_unique<juce::ParameterAttachment>(
            *parameter_,
            [this](float value) {
                on_ = value >= 0.5f;
                repaint();
            },
            &processor_.undoManager());
        attachment_->sendInitialUpdate();
    }
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void TogglePill::paint(juce::Graphics& g) {
    const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    const auto palette = coloursFor(style_, on_);
    g.setColour(palette.fill);
    g.fillRoundedRectangle(bounds, 4.0f);
    g.setColour(palette.border);
    g.drawRoundedRectangle(bounds, 4.0f, 1.0f);

    auto inner = getLocalBounds().reduced(8, 0);
    g.setFont(monoFont(10.0f, true));
    g.setColour(palette.text);
    if (showState_) {
        g.drawText(leftText_.toUpperCase(), inner, juce::Justification::centredLeft, false);
        g.drawText(on_ ? onText_.toUpperCase() : offText_.toUpperCase(), inner,
                   juce::Justification::centredRight, false);
    } else {
        g.drawText(on_ ? onText_.toUpperCase() : offText_.toUpperCase(), inner,
                   juce::Justification::centred, false);
    }
}

void TogglePill::mouseDown(const juce::MouseEvent&) {
    toggle();
}

void TogglePill::toggle() {
    if (parameter_ == nullptr) {
        return;
    }
    processor_.beginParameterGesture(parameterId_);
    processor_.setGangedParameterValue(parameterId_, on_ ? 0.0f : 1.0f);
    processor_.endParameterGesture(parameterId_);
}

} // namespace mesh::ui
