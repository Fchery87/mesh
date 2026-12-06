#include "mesh_dsp/var_mu_cell.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {

[[nodiscard]] float finiteOr(float value, float fallback) noexcept {
    return std::isfinite(value) ? value : fallback;
}

// Closed-loop attack trim. The timing network runs in the gain-reduction
// domain, so for attacks of 0.4 ms and slower the measured 10-90% point already
// matches the table with a ~6% trim for the feedback tap. Below 0.4 ms the
// audio probe's rectified envelope and the sample grid dominate the loop, so
// the trim grows toward the 0.1 ms endpoint. Values are log-interpolated
// between the table's short endpoints; the audio end-to-end test verifies them.
[[nodiscard]] float loopAttackTrim(float attackMs) noexcept {
    constexpr float kSlow = 1.06f; // >= 0.4 ms
    constexpr float kMid = 1.21f;  // 0.2 ms
    constexpr float kFast = 1.40f; // 0.1 ms
    const float a = std::max(attackMs, 0.1f);
    if (a >= 0.4f) {
        return kSlow;
    }
    const float low = (a >= 0.2f) ? 0.2f : 0.1f;
    const float high = (a >= 0.2f) ? 0.4f : 0.2f;
    const float t = std::log(a / low) / std::log(high / low);
    const float atLow = (a >= 0.2f) ? kMid : kFast;
    const float atHigh = (a >= 0.2f) ? kSlow : kMid;
    return atLow + (t * (atHigh - atLow));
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

void VarMuCell::updateDerived() noexcept {
    driveScale_ = std::pow(10.0f, (params_.global.calibrationDbfs + 18.0f) / 20.0f);
    thresholdDb_ = 6.0f - (3.0f * params_.channel[0].threshold);
    for (int channel = 0; channel < 2; ++channel) {
        biasGridVolts_[channel] = -params_.channel[channel].bias * kBiasVoltsPerStep;
    }

    // The timing network runs in the gain-reduction domain and its output is the
    // cell's reported GR, so the table values map almost directly; the trim
    // below covers the feedback tap and the sub-millisecond probe resolution.
    // Release needs no trim (measured release matches the internal tau).
    Ballistics ballistics = ballisticsFor(params_.channel[0].timeConstant,
                                          params_.channel[0].attack, params_.channel[0].release);
    ballistics.attackMs *= loopAttackTrim(ballistics.attackMs);
    timing_.prepare(sampleRate(), ballistics);

    for (int index = 0; index < kControlTableSize; ++index) {
        controlTable_[index] =
            controlVoltageForReductionDb(static_cast<float>(index) * kControlTableStepDb, 0);
    }
    updateReduction();
}

float VarMuCell::sampleRate() const noexcept {
    return sampleRate_;
}

void VarMuCell::prepare(double runRate, int /*maxBlockSize*/) {
    sampleRate_ = static_cast<float>((runRate > 0.0) ? runRate : 48000.0);
    detectorCoefficient_ =
        std::exp(-1.0f / (sampleRate_ * 0.0001f)); // 0.1 ms peak-follower release
    if (!built_) {
        rebuild();
    }
    updateDerived();
}

void VarMuCell::setParams(const EngineParams& params) noexcept {
    params_ = params;

    for (ChannelParams& channel : params_.channel) {
        channel.bias = std::clamp(finiteOr(channel.bias, 5.0f), kBiasMin, kBiasMax);
        channel.threshold =
            std::clamp(finiteOr(channel.threshold, 0.0f), kThresholdMin, kThresholdMax);
        channel.inputDb = std::clamp(finiteOr(channel.inputDb, 0.0f), kInputMinDb, kInputMaxDb);
        channel.outputDb = std::clamp(finiteOr(channel.outputDb, 0.0f), kOutputMinDb, kOutputMaxDb);
        channel.attack = std::clamp(finiteOr(channel.attack, 0.5f), 0.0f, 1.0f);
        channel.release = std::clamp(finiteOr(channel.release, 0.5f), 0.0f, 1.0f);
    }
    params_.global.balance = std::clamp(finiteOr(params_.global.balance, 0.0f), -1.0f, 1.0f);
    params_.global.thdColor = std::clamp(finiteOr(params_.global.thdColor, 1.0f), 0.0f, 2.0f);
    params_.global.calibrationDbfs = std::clamp(finiteOr(params_.global.calibrationDbfs, -18.0f),
                                                kCalibrationMinDbfs, kCalibrationMaxDbfs);

    if (!built_ || (params_.config.unitSeed != builtSeed_)) {
        rebuild();
    }
    updateDerived();
}

void VarMuCell::reset() noexcept {
    detectorState_ = 0.0f;
    timing_.reset();
    controlVoltage_ = 0.0f;
    updateReduction();
}

void VarMuCell::setControlVoltage(float volts) noexcept {
    internalControl_ = false;
    controlVoltage_ = std::clamp(finiteOr(volts, 0.0f), 0.0f, kMaxControlVolts);
    updateReduction();
}

void VarMuCell::setInternalControl(bool enabled) noexcept {
    internalControl_ = enabled;
    if (enabled) {
        controlVoltage_ = 0.0f;
        detectorState_ = 0.0f;
        timing_.reset();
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

float VarMuCell::controlForReduction(float reductionDb) const noexcept {
    const float clamped = std::clamp(reductionDb, 0.0f, 32.0f);
    const float position = clamped / kControlTableStepDb;
    const int index = std::min(static_cast<int>(position), kControlTableSize - 2);
    const float fraction = position - static_cast<float>(index);
    return (controlTable_[index] * (1.0f - fraction)) + (controlTable_[index + 1] * fraction);
}

void VarMuCell::process(GainCellBlock& block) noexcept {
    if ((block.audio[0] == nullptr) || (block.numSamples <= 0)) {
        return;
    }

    const float balanceVolts = params_.global.balance * kBalanceVolts;
    const float color = params_.global.thdColor;

    for (int i = 0; i < block.numSamples; ++i) {
        float output[2] = {0.0f, 0.0f};

        for (int channel = 0; channel < 2; ++channel) {
            float* samples = block.audio[channel];
            if (samples == nullptr) {
                continue;
            }

            const float gridBase = biasGridVolts_[channel] - controlVoltage_;
            const float positiveGrid = gridBase + balanceVolts;
            const float slopePositive = curve_.slope(positiveGrid);
            const float slopeBase = curve_.slope(gridBase);
            const float linearGain = (slopePositive + slopeBase) * makeup_;
            const float quiescent = curve_.current(positiveGrid) - curve_.current(gridBase);

            float x = samples[i] * driveScale_ * kDriveVoltsPerUnit;
            if (std::isnan(x)) {
                x = 0.0f;
            }
            x = std::clamp(x, -kMaxDriveVolts, kMaxDriveVolts);

            float y = 0.0f;
            if (color <= 0.0f) {
                y = linearGain * x;
            } else if (color == 1.0f) {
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
            output[channel] = y;
        }

        if (internalControl_) {
            // Feedback tap: the detector reads the cell output.
            const float level = std::max(std::fabs(output[0]), std::fabs(output[1]));
            detectorState_ = std::max(level, detectorState_ * detectorCoefficient_);
            const float levelDb = 20.0f * std::log10(std::max(detectorState_, 1.0e-9f));
            // Time the gain reduction itself, not the control voltage: the
            // voltage->GR curve is nonlinear, so smoothing volts would stretch
            // the measured attack/release away from the target table.
            const float targetGr = std::clamp(levelDb - thresholdDb_, 0.0f, 32.0f);
            const float smoothedGr = timing_.process(targetGr);
            controlVoltage_ = controlForReduction(smoothedGr);
        }
    }

    updateReduction();
    block.gainReductionDb[0] = reductionDb_[0];
    block.gainReductionDb[1] = reductionDb_[1];
}

} // namespace mesh_dsp
