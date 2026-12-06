#include "mesh_dsp/loudness_meter.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {
constexpr double kWindowSeconds = 3.0;
constexpr double kLoudnessOffset = -0.691;
} // namespace

void LoudnessMeter::prepare(double sampleRate) noexcept {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    // BS.1770 K-weighting at 48 kHz.
    shelf_ = {1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241,
              0.73248077421585, {0.0, 0.0},        {0.0, 0.0}};
    highPass_ = {1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621, {0.0, 0.0}, {0.0, 0.0}};
    coefficient_ = 1.0 - std::exp(-1.0 / (kWindowSeconds * sampleRate_));
    reset();
    prepared_ = true;
}

void LoudnessMeter::reset() noexcept {
    shelf_.z1[0] = 0.0;
    shelf_.z1[1] = 0.0;
    shelf_.z2[0] = 0.0;
    shelf_.z2[1] = 0.0;
    highPass_.z1[0] = 0.0;
    highPass_.z1[1] = 0.0;
    highPass_.z2[0] = 0.0;
    highPass_.z2[1] = 0.0;
    meanSquare_[0] = 0.0;
    meanSquare_[1] = 0.0;
    samplesProcessed_ = 0;
}

void LoudnessMeter::process(const float* left, const float* right, int numSamples) noexcept {
    if (!prepared_ || (left == nullptr) || (numSamples <= 0)) {
        return;
    }
    const float* channels[2] = {left, (right != nullptr) ? right : left};
    for (int i = 0; i < numSamples; ++i) {
        for (int ch = 0; ch < 2; ++ch) {
            double value = static_cast<double>(channels[ch][i]);
            value = processBiquad(shelf_, ch, value);
            value = processBiquad(highPass_, ch, value);
            const double energy = value * value;
            meanSquare_[ch] += coefficient_ * (energy - meanSquare_[ch]);
        }
    }
    samplesProcessed_ += numSamples;
}

float LoudnessMeter::lufs() const noexcept {
    const double energy = meanSquare_[0] + meanSquare_[1];
    if (energy <= 1.0e-15) {
        return -120.0f;
    }
    return static_cast<float>(kLoudnessOffset + (10.0 * std::log10(energy)));
}

} // namespace mesh_dsp
