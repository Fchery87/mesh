#include "SidechainPlot.h"

#include <algorithm>
#include <cmath>

namespace mesh::ui {

SidechainPlot::SidechainPlot() = default;

void SidechainPlot::setModel(float hpfHz, float tiltDb, bool listen) {
    if ((hpfHz == hpfHz_) && (tiltDb == tiltDb_) && (listen == listen_)) {
        return;
    }
    hpfHz_ = hpfHz;
    tiltDb_ = tiltDb;
    listen_ = listen;
    repaint();
}

void SidechainPlot::paint(juce::Graphics& g) {
    const auto bounds = getLocalBounds().toFloat();
    g.setColour(colour(bgTelemetry));
    g.fillRoundedRectangle(bounds, 4.0f);
    g.setColour(colour(borderHairline));
    g.drawRoundedRectangle(bounds.reduced(0.5f), 4.0f, 1.0f);

    const auto plot = bounds.reduced(4.0f, 5.0f);
    g.setColour(colour(borderHairline));
    g.drawLine(plot.getX(), plot.getCentreY(), plot.getRight(), plot.getCentreY(), 1.0f);

    juce::Path curve;
    constexpr int points = 50;
    for (int i = 0; i <= points; ++i) {
        const float fraction = static_cast<float>(i) / static_cast<float>(points);
        const float frequency = 20.0f * std::pow(1000.0f, fraction);
        float db = 0.0f;
        if (hpfHz_ >= 20.0f) {
            const float ratio = hpfHz_ / frequency;
            db -= 10.0f * std::log10(1.0f + std::pow(ratio, 4.0f));
        }
        db += tiltDb_ * juce::jlimit(-1.0f, 1.0f, std::log2(frequency / 1000.0f) / 3.2f);
        const float x = plot.getX() + fraction * plot.getWidth();
        const float y =
            plot.getCentreY() - juce::jlimit(-18.0f, 12.0f, db) * (plot.getHeight() / 32.0f);
        if (i == 0) {
            curve.startNewSubPath(x, y);
        } else {
            curve.lineTo(x, y);
        }
    }

    g.setColour(colour(listen_ ? scCurveListen : scCurveNormal));
    g.strokePath(curve, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved,
                                             juce::PathStrokeType::rounded));
}

} // namespace mesh::ui
