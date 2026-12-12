#pragma once

#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "MeshPalette.h"
#include "SegmentedControl.h"
#include "TogglePill.h"

class MeshAudioProcessor;

namespace mesh::ui {

class MeshLookAndFeel;

// Collapsible setup drawer: Calibration + Lock, Balance, Unit Seed + Lock,
// Oversampling/Phase and the live latency chip.
class SetupDrawer final : public juce::Component {
public:
    SetupDrawer(MeshAudioProcessor& processor, MeshLookAndFeel& lookAndFeel);
    ~SetupDrawer() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void setLatencyText(const juce::String& text);

private:
    void commitSeed();

    MeshAudioProcessor& processor_;
    juce::Slider calibration_;
    juce::Slider balance_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> calibrationAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> balanceAttachment_;
    juce::Label calibrationValue_;
    juce::Label balanceValue_;
    TogglePill calibrationLock_;
    TogglePill seedLock_;
    juce::TextEditor seedEditor_;
    juce::TextButton seedRandom_{"RND"};
    juce::TextButton seedIdeal_{"IDEAL"};
    std::unique_ptr<juce::ParameterAttachment> seedAttachment_;
    bool seedEditing_ = false;
    SegmentedControl liveOversampling_;
    SegmentedControl phaseMode_;
    SegmentedControl renderOversampling_;
    juce::Label latencyLabel_;
    juce::Label liveOsLabel_;
    juce::Label phaseLabel_;
    juce::Label renderLabel_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SetupDrawer)
};

} // namespace mesh::ui
