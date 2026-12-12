#pragma once

#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "MeshPalette.h"

class MeshAudioProcessor;

namespace mesh::ui {

// Horizontal segmented switch bound to a choice parameter. The active fill can
// be neutral (topology/tap/source) or brass (oversampling/phase).
class SegmentedControl final : public juce::Component {
public:
    SegmentedControl(MeshAudioProcessor& processor, juce::String parameterId,
                     juce::StringArray labels, bool brassActive = false);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;

    [[nodiscard]] int selectedIndex() const noexcept { return selected_; }

private:
    void select(int index);

    MeshAudioProcessor& processor_;
    juce::String parameterId_;
    juce::StringArray labels_;
    juce::RangedAudioParameter* parameter_ = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment_;
    bool brassActive_ = false;
    int selected_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SegmentedControl)
};

} // namespace mesh::ui
