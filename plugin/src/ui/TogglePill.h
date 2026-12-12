#pragma once

#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "MeshPalette.h"

class MeshAudioProcessor;

namespace mesh::ui {

enum class PillStyle { neutral, brass, oxide, bypass, gang };

// Two-state pill bound to a bool parameter, with optional left label + state
// text (Auto Gain) or a single centred label (Delta / Bypass / SC Listen).
class TogglePill final : public juce::Component {
public:
    TogglePill(MeshAudioProcessor& processor, juce::String parameterId, juce::String leftText,
               juce::String offText, juce::String onText, PillStyle style, bool showState = false);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;

    [[nodiscard]] bool isOn() const noexcept { return on_; }

private:
    void toggle();

    MeshAudioProcessor& processor_;
    juce::String parameterId_;
    juce::String leftText_;
    juce::String offText_;
    juce::String onText_;
    PillStyle style_ = PillStyle::neutral;
    bool showState_ = false;
    juce::RangedAudioParameter* parameter_ = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment_;
    bool on_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TogglePill)
};

} // namespace mesh::ui
