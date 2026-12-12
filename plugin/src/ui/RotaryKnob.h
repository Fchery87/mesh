#pragma once

#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "MeshPalette.h"

class MeshAudioProcessor;

namespace mesh::ui {

struct KnobStyle {
    juce::String parameterId;
    juce::String label;
    float size = 48.0f;
    int ticks = 11;
    bool bipolar = false;
    float detent = 0.0f;
    bool hpfSnap = false;
    bool oxide = false;
    std::function<juce::String(float)> format = {};
};

// Vector rotary encoder: drag (155 px full travel, 520 px with Shift), wheel
// detents, Alt/right-click reset, and double-click numeric entry.
class RotaryKnob final : public juce::Component {
public:
    RotaryKnob(MeshAudioProcessor& processor, KnobStyle style);
    ~RotaryKnob() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;

    [[nodiscard]] const juce::String& parameterId() const noexcept { return style_.parameterId; }
    [[nodiscard]] float value() const noexcept { return value_; }

private:
    juce::Rectangle<float> knobArea() const;
    juce::Rectangle<int> valueArea() const;
    juce::String displayValue() const;
    float snap(float value, bool shift) const;
    void applyValue(float value);
    void openEditor();
    void commitEditor();
    void closeEditor();

    MeshAudioProcessor& processor_;
    KnobStyle style_;
    juce::RangedAudioParameter* parameter_ = nullptr;
    juce::AudioParameterChoice* choice_ = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment_;
    juce::TextEditor editor_;
    float value_ = 0.0f;
    float rangeMin_ = 0.0f;
    float rangeMax_ = 1.0f;
    float interval_ = 0.0f;
    bool dragging_ = false;
    bool editorOpen_ = false;
    float dragStartValue_ = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(RotaryKnob)
};

} // namespace mesh::ui
