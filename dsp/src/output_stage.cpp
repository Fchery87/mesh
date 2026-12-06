#include "mesh_dsp/output_stage.h"

#include <algorithm>
#include <cmath>

#include "mesh_dsp/fast_math.h"

namespace mesh_dsp {

void TubeOutputStage::prepare(double sampleRate) noexcept {
    const double rate = (sampleRate > 0.0) ? sampleRate : 48000.0;
    constexpr double kAttackSeconds = 0.05;
    constexpr double kReleaseSeconds = 0.4;
    sagAttack_ = static_cast<float>(1.0 - std::exp(-1.0 / (kAttackSeconds * rate)));
    sagRelease_ = static_cast<float>(1.0 - std::exp(-1.0 / (kReleaseSeconds * rate)));
    reset();
    prepared_ = true;
}

void TubeOutputStage::reset() noexcept {
    sag_[0] = 0.0f;
    sag_[1] = 0.0f;
    previousInput_[0] = 0.0f;
    previousInput_[1] = 0.0f;
    previousAntiderivative_[0] = 0.0f;
    previousAntiderivative_[1] = 0.0f;
    hasPrevious_[0] = false;
    hasPrevious_[1] = false;
}

void TubeOutputStage::process(float* left, float* right, int numSamples, float color) noexcept {
    if (!prepared_ || (color <= 0.0f) || (numSamples <= 0)) {
        return;
    }
    const float drive = 0.5f + (0.5f * color);

    for (int ch = 0; ch < 2; ++ch) {
        float* samples = (ch == 0) ? left : right;
        if (samples == nullptr) {
            continue;
        }
        float sag = sag_[ch];
        for (int i = 0; i < numSamples; ++i) {
            const float sample = samples[i];
            const float sagBias = std::max(0.0f, kBias - (kSagDepth * sag));
            const float tanhBias = fastTanh(sagBias);
            const float slope = std::max(1.0e-3f, 1.0f - (tanhBias * tanhBias));
            const float denominator = drive * slope;

            float shaped = 0.0f;
            if (adaa_) {
                // First-order ADAA: G(x) is the antiderivative of the static
                // transfer (the sag bias is treated as locally constant).
                const float antiderivative =
                    ((fastLogCosh((sample * drive) + sagBias) / drive) - (sample * tanhBias)) /
                    denominator;
                if (hasPrevious_[ch]) {
                    const float delta = sample - previousInput_[ch];
                    if (std::fabs(delta) > 1.0e-6f) {
                        shaped = (antiderivative - previousAntiderivative_[ch]) / delta;
                    } else {
                        const float midpoint = 0.5f * (sample + previousInput_[ch]);
                        shaped = (fastTanh((midpoint * drive) + sagBias) - tanhBias) / denominator;
                    }
                } else {
                    shaped = (fastTanh((sample * drive) + sagBias) - tanhBias) / denominator;
                    hasPrevious_[ch] = true;
                }
                previousInput_[ch] = sample;
                previousAntiderivative_[ch] = antiderivative;
            } else {
                shaped = (fastTanh((sample * drive) + sagBias) - tanhBias) / denominator;
            }
            samples[i] = shaped;

            const float level = std::fabs(shaped);
            const float coefficient = (level > sag) ? sagAttack_ : sagRelease_;
            sag += coefficient * (level - sag);
            sag = std::clamp(sag, 0.0f, 1.0f);
        }
        sag_[ch] = sag;
    }
}

bool TubeOutputStage::isAtRest() const noexcept {
    return (std::fabs(sag_[0]) <= kStateEpsilon) && (std::fabs(sag_[1]) <= kStateEpsilon) &&
           (std::fabs(previousInput_[0]) <= kStateEpsilon) &&
           (std::fabs(previousInput_[1]) <= kStateEpsilon);
}

} // namespace mesh_dsp
