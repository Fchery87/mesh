#pragma once

#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "ui/MeshLookAndFeel.h"
#include "ui/RotaryKnob.h"
#include "ui/SegmentedControl.h"
#include "ui/SetupDrawer.h"
#include "ui/SidechainPlot.h"
#include "ui/TelemetryPanel.h"
#include "ui/TogglePill.h"

class MeshAudioProcessor;

class MeshAudioProcessorEditor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit MeshAudioProcessorEditor(MeshAudioProcessor& processor);
    ~MeshAudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void timerCallback() override;

    // UI seam used by mesh_plugin_tests and future host automation.
    void setDrawerOpen(bool open);
    [[nodiscard]] bool isDrawerOpen() const noexcept { return drawerOpen_; }
    [[nodiscard]] bool contentFits() const;

private:
    class Content;
    class LogoMark;
    class ChannelBank;
    class LevelMatchButton;

    void layoutContent();
    void updateEditorSize();
    void setScaleFactor(float scale);
    void showScaleMenu();
    void selectPreset(int index);
    void refreshTransportButtons();
    void setBypassedAppearance(bool bypassed);
    [[nodiscard]] float rawValue(const char* id) const;

    MeshAudioProcessor& processor_;
    mesh::ui::MeshLookAndFeel lookAndFeel_;

    std::unique_ptr<Content> content_;
    std::unique_ptr<LogoMark> logo_;
    std::unique_ptr<ChannelBank> ch1Bank_;
    std::unique_ptr<ChannelBank> ch2Bank_;
    mesh::ui::TelemetryPanel telemetry_;
    mesh::ui::SidechainPlot sidechainPlot_;
    mesh::ui::SetupDrawer drawer_;

    std::unique_ptr<mesh::ui::RotaryKnob> linkKnob_;
    std::unique_ptr<mesh::ui::RotaryKnob> hpfKnob_;
    std::unique_ptr<mesh::ui::RotaryKnob> tiltKnob_;
    std::unique_ptr<mesh::ui::RotaryKnob> thdKnob_;
    std::unique_ptr<mesh::ui::RotaryKnob> mixKnob_;
    std::unique_ptr<mesh::ui::SegmentedControl> topology_;
    std::unique_ptr<mesh::ui::SegmentedControl> tap_;
    std::unique_ptr<mesh::ui::SegmentedControl> source_;
    std::unique_ptr<mesh::ui::TogglePill> gang_;
    std::unique_ptr<mesh::ui::TogglePill> listen_;
    std::unique_ptr<mesh::ui::TogglePill> autoGain_;
    std::unique_ptr<mesh::ui::TogglePill> delta_;
    std::unique_ptr<mesh::ui::TogglePill> bypass_;
    std::unique_ptr<LevelMatchButton> levelMatch_;

    juce::Label wordmark_;
    juce::Label submark_;
    juce::Label sidechainHeader_;
    juce::Label sidechainStatus_;
    juce::Label colorHeader_;
    juce::Label colorBadge_;
    juce::Label parallelHeader_;
    juce::Label parallelStatus_;
    juce::TextButton presetPrev_{""};
    juce::TextButton presetNext_{""};
    juce::ComboBox presetBox_;
    juce::TextButton abA_{"A"};
    juce::TextButton abB_{"B"};
    juce::TextButton abCopy_{""};
    juce::TextButton undo_{""};
    juce::TextButton redo_{""};
    juce::TextButton setupButton_{"SETUP"};

    bool drawerOpen_ = false;
    bool monoLayout_ = false;
    int logicalHeight_ = mesh::ui::closedHeight;
    float scale_ = 1.0f;
    int presetIndex_ = 0;
    bool wasMeasuring_ = false;
    int levelMatchApplyCountBefore_ = 0;
    bool lastBypass_ = false;
    int lastSidechainStatusMode_ = -1;
    int lastLatencyLiveOs_ = -1;
    int lastLatencyRenderOs_ = -1;
    int lastLatencyPhase_ = -1;
    int lastLatencyReported_ = -1;
    bool lastLatencyNonRealtime_ = false;
    double lastLatencySampleRate_ = -1.0;
    bool lastSlotBValid_ = false;
    bool lastSlotB_ = false;
    bool lastCanUndo_ = false;
    bool lastCanRedo_ = false;
    juce::int64 levelMatchStartedMs_ = 0;
    juce::String flashText_;
    juce::int64 flashUntilMs_ = 0;
    juce::ComponentAnimator drawerAnimator_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MeshAudioProcessorEditor)
};
