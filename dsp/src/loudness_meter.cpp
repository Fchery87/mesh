#include "mesh_dsp/loudness_meter.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kWindowSeconds = 3.0;
constexpr double kLoudnessOffset = -0.691;
} // namespace

void LoudnessMeter::prepare(double sampleRate) noexcept {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;

    // ITU-R BS.1770-4 K-weighting analog prototypes via bilinear transform so
    // the weighting curves remain accurate from 44.1 kHz to 192 kHz.
    {
        constexpr double kShelfFreq = 1681.974450955533;
        constexpr double kShelfGainDb = 3.999843853973347;
        constexpr double kShelfQ = 0.7071752369554196;
        const double k = std::tan((kPi * kShelfFreq) / sampleRate_);
        const double vh = std::pow(10.0, kShelfGainDb / 20.0);
        const double vb = std::pow(vh, 0.4996667741545416);
        const double a0 = 1.0 + (k / kShelfQ) + (k * k);
        shelf_ = {
            (vh + (vb * k / kShelfQ) + (k * k)) / a0,
            (2.0 * ((k * k) - vh)) / a0,
            (vh - (vb * k / kShelfQ) + (k * k)) / a0,
            (2.0 * ((k * k) - 1.0)) / a0,
            (1.0 - (k / kShelfQ) + (k * k)) / a0,
            {0.0, 0.0},
            {0.0, 0.0},
        };
    }
    {
        constexpr double kHpfFreq = 38.13547087602444;
        constexpr double kHpfQ = 0.5003270373238773;
        const double k = std::tan((kPi * kHpfFreq) / sampleRate_);
        const double a0 = 1.0 + (k / kHpfQ) + (k * k);
        highPass_ = {
            1.0 / a0,
            -2.0 / a0,
            1.0 / a0,
            (2.0 * ((k * k) - 1.0)) / a0,
            (1.0 - (k / kHpfQ) + (k * k)) / a0,
            {0.0, 0.0},
            {0.0, 0.0},
        };
    }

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
