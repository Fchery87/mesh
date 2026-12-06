#include "mesh_dsp/var_mu_cell.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {

void VarMuCell::rebuild() noexcept {
    curve_.build(seededParams(params_.config.unitSeed));
    builtSeed_ = params_.config.unitSeed;
    built_ = true;

    // Unity small-signal gain from a full-scale sample to the output at the
    // nominal Bias: the drive voltage is (sample * kDriveVoltsPerUnit).
    const float nominalGrid = -kNominalBias * kBiasVoltsPerStep;
    const float referenceSlope = curve_.slope(nominalGrid);
    makeup_ =
        (referenceSlope > 0.0f) ? (1.0f / (2.0f * referenceSlope * kDriveVoltsPerUnit)) : 0.0f;
}

void VarMuCell::prepare(double runRate, int /*maxBlockSize*/) {
    sampleRate_ = (runRate > 0.0) ? static_cast<float>(runRate) : 48000.0f;
    if (!built_) {
        rebuild();
    }
}

void VarMuCell::setParams(const EngineParams& params) noexcept {
    params_ = params;
    driveScale_ = std::pow(10.0f, (params.global.calibrationDbfs + 18.0f) / 20.0f);
    biasGridVolts_ = -params.channel[0].bias * kBiasVoltsPerStep;
    if (!built_ || (params.config.unitSeed != builtSeed_)) {
        rebuild();
    }
}

void VarMuCell::reset() noexcept {
    controlVoltage_ = 0.0f;
}

void VarMuCell::setControlVoltage(float volts) noexcept {
    controlVoltage_ = std::clamp(volts, 0.0f, kMaxControlVolts);
}

float VarMuCell::gainReductionDb() const noexcept {
    const float reference = curve_.slope(biasGridVolts_);
    const float current = curve_.slope(biasGridVolts_ - controlVoltage_);
    if ((reference <= 0.0f) || (current <= 0.0f)) {
        return 60.0f;
    }
    return std::max(0.0f, 20.0f * std::log10(reference / current));
}

float VarMuCell::controlVoltageForReductionDb(float reductionDb) const noexcept {
    if (reductionDb <= 0.0f) {
        return 0.0f;
    }
    const float reference = curve_.slope(biasGridVolts_);
    if (reference <= 0.0f) {
        return kMaxControlVolts;
    }
    const float target = reference * std::pow(10.0f, -reductionDb / 20.0f);

    // Transconductance falls monotonically as the control voltage moves the
    // grid toward cutoff over the usable range.
    float low = 0.0f;
    float high = kMaxControlVolts;
    for (int iteration = 0; iteration < 60; ++iteration) {
        const float mid = 0.5f * (low + high);
        if (curve_.slope(biasGridVolts_ - mid) > target) {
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

    const float balanceVolts = std::clamp(params_.global.balance, -1.0f, 1.0f) * kBalanceVolts;
    const float gridBase = biasGridVolts_ - controlVoltage_;
    // Balance trims one half of the push-pull pair only, which breaks the odd
    // symmetry and reintroduces even harmonics and DC offset (the control-
    // voltage thump the spec describes).
    const float positiveGrid = gridBase + balanceVolts;
    const float color = std::clamp(params_.global.thdColor, 0.0f, 2.0f);
    const float slopePositive = curve_.slope(positiveGrid);
    const float slopeNegative = curve_.slope(gridBase);
    const float linearGain = (slopePositive + slopeNegative) * makeup_;

    const float referenceSlope = curve_.slope(biasGridVolts_);
    const float operatingSlope = 0.5f * (slopePositive + slopeNegative);
    const float reductionDb =
        ((referenceSlope > 0.0f) && (operatingSlope > 0.0f))
            ? std::max(0.0f, 20.0f * std::log10(referenceSlope / operatingSlope))
            : 60.0f;
    block.gainReductionDb[0] = reductionDb;
    block.gainReductionDb[1] = reductionDb;

    for (int channel = 0; channel < 2; ++channel) {
        float* samples = block.audio[channel];
        if (samples == nullptr) {
            continue;
        }
        for (int i = 0; i < block.numSamples; ++i) {
            const float x = samples[i] * driveScale_ * kDriveVoltsPerUnit;

            float y = 0.0f;
            if (color <= 0.0f) {
                // Local linear tangent: exact gain reduction, zero harmonics.
                y = linearGain * x;
            } else if (color <= 1.0f) {
                const float full = curve_.current(positiveGrid + x) - curve_.current(gridBase - x);
                const float linear = (slopePositive * x) + (slopeNegative * x);
                y = (linear + (color * (full - linear))) * makeup_;
            } else {
                const float driven = color * x;
                y = (curve_.current(positiveGrid + driven) - curve_.current(gridBase - driven)) /
                    color * makeup_;
            }
            samples[i] = y;
        }
    }
}

} // namespace mesh_dsp
