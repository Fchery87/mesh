#include "SegmentedControl.h"

#include <cmath>

#include "PluginProcessor.h"

namespace mesh::ui {

SegmentedControl::SegmentedControl(MeshAudioProcessor& processor, juce::String parameterId,
                                   juce::StringArray labels, bool brassActive)
    : processor_(processor), parameterId_(std::move(parameterId)), labels_(std::move(labels)),
      brassActive_(brassActive) {
    parameter_ = dynamic_cast<juce::RangedAudioParameter*>(
        processor_.valueTreeState().getParameter(parameterId_));
    jassert(parameter_ != nullptr);
    if (parameter_ != nullptr) {
        attachment_ = std::make_unique<juce::ParameterAttachment>(
            *parameter_,
            [this](float value) {
                selected_ =
                    juce::jlimit(0, labels_.size() - 1, static_cast<int>(std::lround(value)));
                repaint();
            },
            &processor_.undoManager());
        attachment_->sendInitialUpdate();
    }
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void SegmentedControl::paint(juce::Graphics& g) {
    const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(colour(bgSegmentTrack));
    g.fillRoundedRectangle(bounds, 4.0f);
    g.setColour(colour(borderChassis));
    g.drawRoundedRectangle(bounds, 4.0f, 1.0f);

    if (labels_.isEmpty()) {
        return;
    }
    const float segmentWidth = (bounds.getWidth() - 4.0f) / static_cast<float>(labels_.size());
    for (int i = 0; i < labels_.size(); ++i) {
        const juce::Rectangle<float> segment(bounds.getX() + 2.0f + segmentWidth * i,
                                             bounds.getY() + 2.0f, segmentWidth,
                                             bounds.getHeight() - 4.0f);
        if (i == selected_) {
            g.setColour(colour(brassActive_ ? accentBrassFill : bgSegmentActive));
            g.fillRoundedRectangle(segment.reduced(1.0f, 1.0f), 3.0f);
            if (brassActive_) {
                g.setColour(colour(accentBrass).withAlpha(0.55f));
                g.drawRoundedRectangle(segment.reduced(1.0f, 1.0f), 3.0f, 1.0f);
            }
        }
        g.setFont(monoFont(10.0f));
        g.setColour(i == selected_ ? colour(brassActive_ ? accentBrassText : inkBright)
                                   : colour(inkSecondary));
        g.drawText(labels_[i], segment, juce::Justification::centred, false);
    }
}

void SegmentedControl::mouseDown(const juce::MouseEvent& event) {
    if (labels_.isEmpty()) {
        return;
    }
    const float width = static_cast<float>(getWidth()) - 4.0f;
    const int index = juce::jlimit(
        0, labels_.size() - 1,
        static_cast<int>((static_cast<float>(event.x) - 2.0f) / (width / labels_.size())));
    select(index);
}

void SegmentedControl::select(int index) {
    if ((parameter_ == nullptr) || (index == selected_)) {
        return;
    }
    processor_.beginParameterGesture(parameterId_);
    processor_.setGangedParameterValue(parameterId_, static_cast<float>(index));
    processor_.endParameterGesture(parameterId_);
    selected_ = index;
    repaint();
}

} // namespace mesh::ui
