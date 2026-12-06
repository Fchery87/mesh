#include "reference_cell.h"

#include <algorithm>
#include <cmath>

namespace mesh_render {

void ReferenceGainCell::prepare(double runRate, int /*maxBlockSize*/) {
    const double rate = (runRate > 0.0) ? runRate : 48000.0;
    const auto onePole = [rate](double milliseconds) {
        return std::exp(-1.0 / (rate * milliseconds * 1.0e-3));
    };
    // 10-90% of a one-pole step is ln(9) time constants.
    attackCoefficient_ = onePole(kAttackMs / kLn9);
    releaseCoefficient_ = onePole(kReleaseMs);
    detectorCoefficient_ = onePole(kDetectorReleaseMs);
    thresholdLinear_ = std::pow(10.0, kThresholdDbfs / 20.0);
    reset();
}

void ReferenceGainCell::reset() noexcept {
    envelope_ = 0.0;
    reductionDb_ = 0.0;
}

void ReferenceGainCell::process(mesh_dsp::GainCellBlock& block) noexcept {
    float* left = block.audio[0];
    float* right = block.audio[1];
    if (left == nullptr) {
        return;
    }

    for (int i = 0; i < block.numSamples; ++i) {
        const double peak =
            std::max(std::fabs(static_cast<double>(left[i])),
                     (right != nullptr) ? std::fabs(static_cast<double>(right[i])) : 0.0);
        // Instant attack, 0.1 ms release: follows the carrier peak without
        // adding measurable attack time of its own.
        envelope_ = std::max(peak, envelope_ * detectorCoefficient_);

        const double target = (envelope_ > thresholdLinear_) ? kSteadyReductionDb : 0.0;
        const double coefficient =
            (target > reductionDb_) ? attackCoefficient_ : releaseCoefficient_;
        reductionDb_ = (coefficient * reductionDb_) + ((1.0 - coefficient) * target);

        const auto gain = static_cast<float>(std::pow(10.0, -reductionDb_ / 20.0));
        left[i] *= gain;
        if (right != nullptr) {
            right[i] *= gain;
        }
    }

    block.gainReductionDb[0] = static_cast<float>(reductionDb_);
    block.gainReductionDb[1] = static_cast<float>(reductionDb_);
}

} // namespace mesh_render
