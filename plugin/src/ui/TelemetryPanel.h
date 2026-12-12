#pragma once

#include <array>

#include <juce_gui_basics/juce_gui_basics.h>

#include "MeshPalette.h"

namespace mesh::ui {

// Telemetry spine: output VU + GR bars, 3 s rolling GR history at 60 Hz, and
// the analytic 6386 transfer curve with a live operating dot.
class TelemetryPanel final : public juce::Component {
public:
    TelemetryPanel();

    void setLevels(float inRms0, float inRms1, float outRms0, float outRms1, float gr0, float gr1);
    void setModel(float threshold, float bias, float calibration, int tapIndex, bool gangOn,
                  float detectorLink, float inputTrimDb);
    void setRouting(int topologyIndex, bool mono);
    void tick();
    void resetPeak();

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;

    [[nodiscard]] float peakGainReductionDb() const noexcept { return peakGr_; }

private:
    static constexpr int kHistoryLength = 180;

    void paintVU(juce::Graphics& g, juce::Rectangle<float> area);
    void paintHistory(juce::Graphics& g, juce::Rectangle<float> area);
    void paintCurve(juce::Graphics& g, juce::Rectangle<float> area);

    std::array<std::array<float, kHistoryLength>, 2> history_{};
    std::array<float, 2> inputRms_{-120.0f, -120.0f};
    std::array<float, 2> outputRms_{-120.0f, -120.0f};
    std::array<float, 2> gainReduction_{0.0f, 0.0f};
    std::array<float, 2> smoothedVu_{-42.0f, -42.0f};
    int historyWrite_ = 0;
    float peakGr_ = 0.0f;
    float threshold_ = 0.0f;
    float bias_ = 5.0f;
    float calibration_ = -18.0f;
    float detectorLink_ = 100.0f;
    float inputTrimDb_ = 0.0f;
    int tapIndex_ = 0;
    int topologyIndex_ = 0;
    bool gangOn_ = true;
    bool mono_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TelemetryPanel)
};

} // namespace mesh::ui
