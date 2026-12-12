#include "TelemetryPanel.h"

#include <algorithm>
#include <cmath>

#include "MeshValueFormat.h"
#include "mesh_dsp/var_mu_cell.h"

namespace mesh::ui {
namespace {

float clamp01(float value) {
    return juce::jlimit(0.0f, 1.0f, value);
}

juce::String grLabel(float value) {
    return "-" + juce::String(juce::jmax(0.0f, value), 1) + " dB";
}

void drawDashedLine(juce::Graphics& g, juce::Point<float> from, juce::Point<float> to,
                    juce::Colour colourValue, float thickness) {
    juce::Path line;
    line.startNewSubPath(from);
    line.lineTo(to);
    const float dashes[] = {3.0f, 2.0f};
    juce::Path dashed;
    juce::PathStrokeType(thickness).createDashedStroke(dashed, line, dashes, 2);
    g.setColour(colourValue);
    g.fillPath(dashed);
}

} // namespace

TelemetryPanel::TelemetryPanel() {
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    for (auto& channel : history_) {
        channel.fill(0.0f);
    }
}

void TelemetryPanel::setLevels(float inRms0, float inRms1, float outRms0, float outRms1, float gr0,
                               float gr1) {
    inputRms_ = {inRms0, inRms1};
    outputRms_ = {outRms0, outRms1};
    gainReduction_ = {juce::jmax(0.0f, gr0), juce::jmax(0.0f, gr1)};
}

void TelemetryPanel::setModel(float threshold, float bias, float calibration, int tapIndex,
                              bool gangOn, float detectorLink, float inputTrimDb) {
    threshold_ = threshold;
    bias_ = bias;
    calibration_ = calibration;
    tapIndex_ = tapIndex;
    gangOn_ = gangOn;
    detectorLink_ = detectorLink;
    inputTrimDb_ = inputTrimDb;
}

void TelemetryPanel::setRouting(int topologyIndex, bool mono) {
    topologyIndex_ = topologyIndex;
    mono_ = mono;
}

void TelemetryPanel::tick() {
    for (int channel = 0; channel < 2; ++channel) {
        smoothedVu_[static_cast<std::size_t>(channel)] +=
            (outputRms_[static_cast<std::size_t>(channel)] -
             smoothedVu_[static_cast<std::size_t>(channel)]) *
            0.18f;
    }
    history_[0][static_cast<std::size_t>(historyWrite_)] = gainReduction_[0];
    history_[1][static_cast<std::size_t>(historyWrite_)] = gainReduction_[1];
    historyWrite_ = (historyWrite_ + 1) % kHistoryLength;
    peakGr_ = std::max(peakGr_ * 0.992f, std::max(gainReduction_[0], gainReduction_[1]));
    repaint();
}

void TelemetryPanel::resetPeak() {
    peakGr_ = 0.0f;
    repaint();
}

void TelemetryPanel::paint(juce::Graphics& g) {
    g.fillAll(colour(bgTelemetry));

    auto bounds = getLocalBounds().toFloat();
    auto vuArea = bounds.removeFromLeft(static_cast<float>(vuPanelWidth));
    auto curveArea = bounds.removeFromRight(static_cast<float>(curvePanelWidth));
    paintVU(g, vuArea);
    paintHistory(g, bounds);
    paintCurve(g, curveArea);
}

void TelemetryPanel::paintVU(juce::Graphics& g, juce::Rectangle<float> area) {
    auto inner = area.reduced(14.0f, 10.0f);
    auto header = inner.removeFromTop(14.0f);
    g.setFont(monoFont(9.5f));
    g.setColour(colour(inkMuted));
    g.drawText("VU / GR TELEMETRY", header, juce::Justification::centredLeft, false);
    g.setColour(colour(inkSecondary));
    g.drawText("0 VU = " + juce::String(calibration_, 0), header, juce::Justification::centredRight,
               false);
    inner.removeFromTop(4.0f);

    const auto drawRow = [&](int channel, juce::Rectangle<float> row) {
        const bool inactiveMonoChannel = mono_ && (channel == 1);
        const float rowAlpha = inactiveMonoChannel ? 0.38f : 1.0f;
        const char* rowLabel = nullptr;
        if (channel == 0) {
            rowLabel = mono_ ? "MONO OUT" : (topologyIndex_ == 1 ? "M OUT" : "L OUT");
        } else {
            rowLabel = (!mono_ && (topologyIndex_ == 1)) ? "S OUT" : "R OUT";
        }
        const float rowGr =
            inactiveMonoChannel ? 0.0f : gainReduction_[static_cast<std::size_t>(channel)];
        const float rowVu =
            inactiveMonoChannel ? -42.0f : smoothedVu_[static_cast<std::size_t>(channel)];

        auto meta = row.removeFromTop(13.0f);
        g.setFont(monoFont(10.0f));
        g.setColour(colour(inkSecondary).withMultipliedAlpha(rowAlpha));
        g.drawText(rowLabel, meta, juce::Justification::centredLeft, false);
        g.setFont(monoFont(10.0f, true));
        g.setColour(colour(accentOxideText).withMultipliedAlpha(rowAlpha));
        g.drawText(grLabel(rowGr), meta, juce::Justification::centredRight, false);

        const auto vuTrack = row.removeFromTop(7.0f);
        g.setColour(colour(gridLine).withMultipliedAlpha(rowAlpha));
        g.fillRoundedRectangle(vuTrack, 2.0f);
        const float vuPercent = clamp01((rowVu + 42.0f) / 42.0f);
        if (vuPercent > 0.001f) {
            juce::ColourGradient gradient(colour(meterVuLow), vuTrack.getX(), vuTrack.getY(),
                                          colour(meterVuHot), vuTrack.getRight(), vuTrack.getY(),
                                          false);
            gradient.addColour(0.74, colour(meterVuMid));
            g.setGradientFill(gradient);
            g.fillRoundedRectangle(vuTrack.withWidth(vuTrack.getWidth() * vuPercent), 2.0f);
        }

        row.removeFromTop(3.0f);
        const auto grTrack = row.removeFromTop(7.0f);
        g.setColour(colour(gridLine).withMultipliedAlpha(rowAlpha));
        g.fillRoundedRectangle(grTrack, 2.0f);
        const float grPercent = clamp01(rowGr / 20.0f);
        if (grPercent > 0.001f) {
            const float width = grTrack.getWidth() * grPercent;
            g.setColour(colour(accentOxide));
            g.fillRoundedRectangle(grTrack.withLeft(grTrack.getRight() - width), 2.0f);
        }
    };

    const float rowHeight = (inner.getHeight() - 14.0f) * 0.5f;
    drawRow(0, inner.removeFromTop(rowHeight));
    inner.removeFromTop(4.0f);
    drawRow(1, inner.removeFromTop(rowHeight));

    auto scale = inner.removeFromBottom(12.0f);
    g.setFont(monoFont(8.5f));
    g.setColour(colour(inkScale));
    const char* labels[] = {"-20", "-12", "-6", "-3", "0 dB"};
    for (int i = 0; i < 5; ++i) {
        g.drawText(labels[i], scale.removeFromLeft(scale.getWidth() / static_cast<float>(5 - i)),
                   juce::Justification::centred, false);
    }
}

void TelemetryPanel::paintHistory(juce::Graphics& g, juce::Rectangle<float> area) {
    g.setColour(colour(borderHairline));
    g.drawLine(area.getX(), area.getY(), area.getX(), area.getBottom(), 1.0f);
    g.drawLine(area.getRight(), area.getY(), area.getRight(), area.getBottom(), 1.0f);

    auto inner = area.reduced(12.0f, 8.0f);
    auto header = inner.removeFromTop(13.0f);
    g.setFont(monoFont(9.5f));
    g.setColour(colour(inkMuted));
    g.drawText("GAIN REDUCTION HISTORY" + dotSeparator() + "60 HZ", header,
               juce::Justification::centredLeft, false);
    g.setColour(colour(accentOxideText));
    g.drawText("PEAK -" + juce::String(peakGr_, 1) + " dB", header,
               juce::Justification::centredRight, false);
    inner.removeFromTop(3.0f);

    const auto plot = inner.withTrimmedLeft(28.0f);
    const float top = plot.getY();
    const float height = plot.getHeight() - 2.0f;

    g.setFont(monoFont(9.0f));
    const int marks[] = {0, 3, 6, 12, 18};
    for (const int db : marks) {
        const float y = top + (static_cast<float>(db) / 20.0f) * height;
        g.setColour(colour(gridLine));
        g.drawLine(plot.getX(), y, plot.getRight(), y, 1.0f);
        g.setColour(colour(inkScale));
        g.drawText(db == 0 ? juce::String("0") : ("-" + juce::String(db)),
                   juce::Rectangle<float>(inner.getX(), y - 6.0f, 24.0f, 12.0f),
                   juce::Justification::centredRight, false);
    }

    const auto makePath = [&](int channel) {
        juce::Path path;
        for (int i = 0; i < kHistoryLength; ++i) {
            const int index = (historyWrite_ + i) % kHistoryLength;
            const float x =
                plot.getX() +
                (static_cast<float>(i) / static_cast<float>(kHistoryLength - 1)) * plot.getWidth();
            const float y =
                top +
                clamp01(
                    history_[static_cast<std::size_t>(channel)][static_cast<std::size_t>(index)] /
                    20.0f) *
                    height;
            if (i == 0) {
                path.startNewSubPath(x, y);
            } else {
                path.lineTo(x, y);
            }
        }
        return path;
    };

    const auto ch1 = makePath(0);
    juce::Path fill = ch1;
    fill.lineTo(plot.getRight(), top);
    fill.lineTo(plot.getX(), top);
    fill.closeSubPath();
    g.setColour(colour(accentBrassFill));
    g.fillPath(fill);
    g.setColour(colour(accentBrass));
    g.strokePath(ch1, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved,
                                           juce::PathStrokeType::rounded));

    if (!mono_ && (!gangOn_ || (detectorLink_ < 95.0f))) {
        juce::Path dashed;
        const float dashes[] = {3.0f, 2.0f};
        juce::PathStrokeType(1.25f).createDashedStroke(dashed, makePath(1), dashes, 2);
        g.setColour(colour(accentOxide));
        g.fillPath(dashed);
    }
}

void TelemetryPanel::paintCurve(juce::Graphics& g, juce::Rectangle<float> area) {
    g.setColour(colour(borderHairline));
    g.drawLine(area.getX(), area.getY(), area.getX(), area.getBottom(), 1.0f);

    auto inner = area.reduced(12.0f, 8.0f);
    auto header = inner.removeFromTop(13.0f);
    g.setFont(monoFont(9.5f));
    g.setColour(colour(inkMuted));
    g.drawText("6386 TRANSFER", header, juce::Justification::centredLeft, false);
    g.setColour(colour(accentBrass));
    g.drawText(tapIndex_ == 1 ? "FF" : "FB", header, juce::Justification::centredRight, false);
    inner.removeFromTop(3.0f);

    const auto plot = inner.reduced(2.0f);
    const auto mapPoint = [&](float inDb, float outDb) {
        const float x = plot.getX() + ((inDb + 36.0f) / 36.0f) * plot.getWidth();
        const float y = plot.getY() + (1.0f - ((outDb + 36.0f) / 36.0f)) * plot.getHeight();
        return juce::Point<float>(x, y);
    };

    drawDashedLine(g, mapPoint(-36.0f, -36.0f), mapPoint(0.0f, 0.0f), colour(gridLine), 1.0f);

    const auto tap =
        (tapIndex_ == 1) ? mesh_dsp::SidechainTap::FeedForward : mesh_dsp::SidechainTap::Feedback;
    juce::Path curve;
    for (int point = 0; point <= 60; ++point) {
        const float inDb = -36.0f + (static_cast<float>(point) / 60.0f) * 36.0f;
        const float outDb =
            mesh_dsp::VarMuCell::staticOutputDb(inDb, threshold_, bias_, calibration_, tap);
        const auto mapped = mapPoint(inDb, juce::jlimit(-36.0f, 0.0f, outDb));
        if (point == 0) {
            curve.startNewSubPath(mapped);
        } else {
            curve.lineTo(mapped);
        }
    }
    g.setColour(colour(accentBrass));
    g.strokePath(curve, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved,
                                             juce::PathStrokeType::rounded));

    const float currentIn = juce::jlimit(-36.0f, 0.0f, inputRms_[0] + inputTrimDb_);
    const float currentOut = juce::jlimit(-36.0f, 0.0f, outputRms_[0]);
    const auto dot = mapPoint(currentIn, currentOut);
    g.setColour(colour(accentOxideText));
    g.fillEllipse(dot.x - 3.2f, dot.y - 3.2f, 6.4f, 6.4f);
}

void TelemetryPanel::mouseDown(const juce::MouseEvent&) {
    resetPeak();
}

} // namespace mesh::ui
