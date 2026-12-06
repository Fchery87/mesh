#include "mesh_dsp/var_mu_cell.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {

[[nodiscard]] float finiteOr(float value, float fallback) noexcept {
    return std::isfinite(value) ? value : fallback;
}

} // namespace

void VarMuCell::rebuild() noexcept {
    curve_.build(seededParams(params_.config.unitSeed));
    builtSeed_ = params_.config.unitSeed;
    built_ = true;

    // Normalize against the IDEAL nominal slope, not the seeded one, so the
    // seeded current scale is a real gain tolerance instead of cancelling out.
    const float nominalGrid = -kNominalBias * kBiasVoltsPerStep;
    const float idealSlope = KorenCurve::analyticSlope(nominalGrid, TubeParams{});
    makeup_ = (idealSlope > 0.0f) ? (1.0f / (2.0f * idealSlope * kDriveVoltsPerUnit)) : 0.0f;
}

void VarMuCell::prepare(double /*runRate*/, int /*maxBlockSize*/) {
    if (!built_) {
        rebuild();
    }
    updateReduction();
}

void VarMuCell::setParams(const EngineParams& params) noexcept {
    params_ = params;

    // Parameters arrive from plugin state; reject non-finite values so a
    // corrupt state blob cannot index the table out of bounds.
    for (ChannelParams& channel : params_.channel) {
        channel.bias = std::clamp(finiteOr(channel.bias, 5.0f), kBiasMin, kBiasMax);
        channel.threshold =
            std::clamp(finiteOr(channel.threshold, 0.0f), kThresholdMin, kThresholdMax);
        channel.inputDb = std::clamp(finiteOr(channel.inputDb, 0.0f), kInputMinDb, kInputMaxDb);
        channel.outputDb = std::clamp(finiteOr(channel.outputDb, 0.0f), kOutputMinDb, kOutputMaxDb);
    }
    params_.global.balance = std::clamp(finiteOr(params_.global.balance, 0.0f), -1.0f, 1.0f);
    params_.global.thdColor = std::clamp(finiteOr(params_.global.thdColor, 1.0f), 0.0f, 2.0f);
    params_.global.calibrationDbfs = std::clamp(finiteOr(params_.global.calibrationDbfs, -18.0f),
                                                kCalibrationMinDbfs, kCalibrationMaxDbfs);

    driveScale_ = std::pow(10.0f, (params_.global.calibrationDbfs + 18.0f) / 20.0f);
    for (int channel = 0; channel < 2; ++channel) {
        biasGridVolts_[channel] = -params_.channel[channel].bias * kBiasVoltsPerStep;
    }

    if (!built_ || (params_.config.unitSeed != builtSeed_)) {
        rebuild();
    }
    updateReduction();
}

void VarMuCell::updateReduction() noexcept {
    for (int channel = 0; channel < 2; ++channel) {
        const float reference = curve_.slope(biasGridVolts_[channel]);
        const float current = curve_.slope(biasGridVolts_[channel] - controlVoltage_);
        reductionDb_[channel] = ((reference > 0.0f) && (current > 0.0f))
                                    ? std::max(0.0f, 20.0f * std::log10(reference / current))
                                    : 60.0f;
    }
}

void VarMuCell::reset() noexcept {
    controlVoltage_ = 0.0f;
    updateReduction();
}

void VarMuCell::setControlVoltage(float volts) noexcept {
    controlVoltage_ = std::clamp(finiteOr(volts, 0.0f), 0.0f, kMaxControlVolts);
    updateReduction();
}

float VarMuCell::gainReductionDb(int channel) const noexcept {
    return reductionDb_[(channel == 1) ? 1 : 0];
}

float VarMuCell::controlVoltageForReductionDb(float reductionDb, int channel) const noexcept {
    if (!std::isfinite(reductionDb) || (reductionDb <= 0.0f)) {
        return 0.0f;
    }
    const int index = (channel == 1) ? 1 : 0;
    const float reference = curve_.slope(biasGridVolts_[index]);
    if (reference <= 0.0f) {
        return kMaxControlVolts;
    }
    const float target = reference * std::pow(10.0f, -reductionDb / 20.0f);

    float low = 0.0f;
    float high = kMaxControlVolts;
    for (int iteration = 0; iteration < 60; ++iteration) {
        const float mid = 0.5f * (low + high);
        if (curve_.slope(biasGridVolts_[index] - mid) > target) {
            low = mid;
        } else {
            high = mid;
        }
    }
    return 0.5f * (low + high);
}

void VarMuCell::process(GainCellBlock& block) noexcept {
    if ((block.audio[0] == nullptr) || (block.numSamples <= 0)) {
        return;
    }

    const float balanceVolts = params_.global.balance * kBalanceVolts;
    const float color = params_.global.thdColor;

    for (int channel = 0; channel < 2; ++channel) {
        float* samples = block.audio[channel];
        if (samples == nullptr) {
            block.gainReductionDb[channel] = 0.0f;
            continue;
        }

        const float gridBase = biasGridVolts_[channel] - controlVoltage_;
        const float positiveGrid = gridBase + balanceVolts;
        const float slopePositive = curve_.slope(positiveGrid);
        const float slopeBase = curve_.slope(gridBase);
        const float linearGain = (slopePositive + slopeBase) * makeup_;

        // Subtract the quiescent differential term: silence stays silent even
        // with Balance engaged, and only the signal-dependent asymmetry (the
        // even harmonics and, later, the thump) remains.
        const float quiescent = curve_.current(positiveGrid) - curve_.current(gridBase);

        block.gainReductionDb[channel] = reductionDb_[channel];

        for (int i = 0; i < block.numSamples; ++i) {
            // Clamp the driven grid voltage to a finite range: a near-FLT_MAX
            // sample scaled by the drive can overflow to Inf, and Inf*0 in the
            // Color blend would turn into NaN.
            float x = samples[i] * driveScale_ * kDriveVoltsPerUnit;
            if (std::isnan(x)) {
                x = 0.0f;
            }
            x = std::clamp(x, -kMaxDriveVolts, kMaxDriveVolts);

            float y = 0.0f;
            if (color <= 0.0f) {
                // Local linear tangent: exact gain reduction, zero harmonics,
                // and zero at silence by construction.
                y = linearGain * x;
            } else if (color == 1.0f) {
                // Exact nominal path, no blend arithmetic at all.
                y = (curve_.current(positiveGrid + x) - curve_.current(gridBase - x) - quiescent) *
                    makeup_;
            } else {
                const float driven = (color < 1.0f) ? x : (color * x);
                const float full = curve_.current(positiveGrid + driven) -
                                   curve_.current(gridBase - driven) - quiescent;
                if (color < 1.0f) {
                    const float linear = (slopePositive + slopeBase) * x;
                    y = (((1.0f - color) * linear) + (color * full)) * makeup_;
                } else {
                    y = (full / color) * makeup_;
                }
            }
            samples[i] = y;
        }
    }
}

} // namespace mesh_dsp
