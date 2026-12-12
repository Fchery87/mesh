#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "MeshPalette.h"

namespace mesh::ui {

// 20 Hz to 20 kHz log-frequency response for the 12 dB/oct sidechain HPF and
// the 6 dB/oct 1 kHz tilt.
class SidechainPlot final : public juce::Component {
public:
    SidechainPlot();

    void setModel(float hpfHz, float tiltDb, bool listen);
    void paint(juce::Graphics& g) override;

private:
    float hpfHz_ = 0.0f;
    float tiltDb_ = 0.0f;
    bool listen_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SidechainPlot)
};

} // namespace mesh::ui
