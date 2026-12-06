#include "mesh_dsp/var_mu_cell.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace mesh_dsp {
namespace {

#if defined(_MSC_VER)
#define MESH_FORCEINLINE __forceinline
#else
#define MESH_FORCEINLINE inline
#endif

[[nodiscard]] float finiteOr(float value, float fallback) noexcept {
    return std::isfinite(value) ? value : fallback;
}

// Fast log10 for the per-sample detector. The exponent/mantissa split plus a
// 6th-order ln(1+f) polynomial (|f| <= 0.414) is accurate to a few thousandths
// of a dB, far below the ballistics tolerance, and avoids a library call on
// every oversampled sample.
[[nodiscard]] MESH_FORCEINLINE float fastLog10(float value) noexcept {
    if (!(value > 0.0f)) {
        return -90.0f;
    }
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
    const int exponent = static_cast<int>((bits >> 23) & 0xFFu) - 127;
    const std::uint32_t mantissaBits = (bits & 0x007FFFFFu) | 0x3F800000u;
    const float m = std::bit_cast<float>(mantissaBits);
    // Minimax log2(m) on m in [1,2), max error 1.1e-4 (0.0006 dB). Branch-free
    // so the detector has no data-dependent misprediction.
    const float p =
        ((((-0.08001087690681494f * m + 0.6355111165203532f) * m - 2.0994022811883273f) * m +
          4.04961689258613f) *
             m -
         2.50561466198008f);
    const float log2Value = static_cast<float>(exponent) + p;
    return log2Value * 0.30102999566f;
}

// Closed-loop attack scale. The feedback tap doubles the attack rate at the
// linear operating point (Color 0, ADR 0003), so a base factor of ~2 maps the
// RC tau onto the table. The peak detector's finite bandwidth adds a roughly
// fixed lag, which is proportionally larger for the fastest rows; this curve
// compensates that lag and is calibrated at the spec's 10 dB steady-GR point
// with a 10 kHz probe (see tests/dsp/ballistics_tests.cpp). It is calibrated for
// the nominal 10 dB operating point; at very shallow GR (a few dB) the detector
// is near its floor and the measured attack runs longer.
[[nodiscard]] float loopAttackScale(float attackMs) noexcept {
    struct Point {
        float ms;
        float scale;
    };
    static constexpr Point kPoints[] = {
        {0.1f, 2.73f}, {0.2f, 2.21f},  {0.4f, 1.91f},  {0.8f, 1.87f},
        {4.5f, 1.80f}, {18.0f, 1.79f}, {36.0f, 1.79f},
    };
    constexpr int kCount = static_cast<int>(sizeof(kPoints) / sizeof(kPoints[0]));
    const float a = std::clamp(attackMs, kPoints[0].ms, kPoints[kCount - 1].ms);
    for (int i = 1; i < kCount; ++i) {
        if (a <= kPoints[i].ms) {
            const float t =
                std::log(a / kPoints[i - 1].ms) / std::log(kPoints[i].ms / kPoints[i - 1].ms);
            return kPoints[i - 1].scale + (t * (kPoints[i].scale - kPoints[i - 1].scale));
        }
    }
    return kPoints[kCount - 1].scale;
}

} // namespace

void VarMuCell::rebuild() noexcept {
    curve_.build(seededParams(params_.config.unitSeed));
    builtSeed_ = params_.config.unitSeed;
    built_ = true;

    // Normalize against the ideal nominal slope evaluated through the same
    // Hermite table interpolation the audio path uses. Using analyticSlope()
    // directly left a ~2.6e-5 gain error at seed 0 because the nominal grid
    // falls between table points, which broke the Delta null. Building the
    // ideal table keeps seed 0 exactly unity while a non-zero seed still
    // contributes its current-scale tolerance (the numerator is the seeded
    // curve's slope).
    const float nominalGrid = -kNominalBias * kBiasVoltsPerStep;
    KorenCurve idealCurve;
    idealCurve.build(TubeParams{});
    const float idealSlope = idealCurve.slope(nominalGrid);
    makeup_ = (idealSlope > 0.0f) ? (1.0f / (2.0f * idealSlope * kDriveVoltsPerUnit)) : 0.0f;
}

void VarMuCell::updateDerived() noexcept {
    driveScale_ = std::pow(10.0f, (params_.global.calibrationDbfs + 18.0f) / 20.0f);
    thresholdDb_ = 6.0f - (3.0f * params_.channel[0].threshold);
    for (int channel = 0; channel < 2; ++channel) {
        biasGridVolts_[channel] = -params_.channel[channel].bias * kBiasVoltsPerStep;
    }

    // The timing network runs in the gain-reduction domain and its output is the
    // cell's reported GR. The feedback loop doubles the attack rate at the
    // linear operating point (see the detector block), so the internal attack
    // tau is scaled onto the table; release maps one-to-one.
    const bool timingChanged = !timingReady_ || (sampleRate() != timingRate_) ||
                               (params_.channel[0].timeConstant != timingTimeConstant_) ||
                               (params_.channel[0].attack != timingAttack_) ||
                               (params_.channel[0].release != timingRelease_);
    if (timingChanged) {
        Ballistics ballistics = ballisticsFor(
            params_.channel[0].timeConstant, params_.channel[0].attack, params_.channel[0].release);
        ballistics.attackMs *= loopAttackScale(ballistics.attackMs);
        timing_.prepare(sampleRate(), ballistics);
        timingReady_ = true;
        timingRate_ = sampleRate();
        timingTimeConstant_ = params_.channel[0].timeConstant;
        timingAttack_ = params_.channel[0].attack;
        timingRelease_ = params_.channel[0].release;
    }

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
    detectorState_ = 0.0f;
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

bool VarMuCell::isAtRest() const noexcept {
    constexpr float kRestEpsilon = 1.0e-4f;
    return (std::fabs(detectorState_) <= kRestEpsilon) &&
           (std::fabs(controlVoltage_) <= kRestEpsilon) && (timing_.value() <= kRestEpsilon);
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

MESH_FORCEINLINE float VarMuCell::controlForReduction(float reductionDb) const noexcept {
    const float clamped = std::clamp(reductionDb, 0.0f, 32.0f);
    const float position = clamped / kControlTableStepDb;
    const int index = std::min(static_cast<int>(position), kControlTableSize - 2);
    const float fraction = position - static_cast<float>(index);
    return (controlTable_[index] * (1.0f - fraction)) + (controlTable_[index + 1] * fraction);
}

MESH_FORCEINLINE float VarMuCell::shapeSample(float sample, float color, float gridBase,
                                              float positiveGrid, float slopeBase,
                                              float slopePositive, float linearGain,
                                              float quiescent) const noexcept {
    float x = sample * driveScale_ * kDriveVoltsPerUnit;
    if (std::isnan(x)) {
        x = 0.0f;
    }
    x = std::clamp(x, -kMaxDriveVolts, kMaxDriveVolts);

    if (color <= 0.0f) {
        return linearGain * x;
    }
    if (color == 1.0f) {
        return (curve_.current(positiveGrid + x) - curve_.current(gridBase - x) - quiescent) *
               makeup_;
    }
    const float driven = (color < 1.0f) ? x : (color * x);
    const float full =
        curve_.current(positiveGrid + driven) - curve_.current(gridBase - driven) - quiescent;
    if (color < 1.0f) {
        const float linear = (slopePositive + slopeBase) * x;
        return (((1.0f - color) * linear) + (color * full)) * makeup_;
    }
    return (full / color) * makeup_;
}

void VarMuCell::process(GainCellBlock& block) noexcept {
    if ((block.audio[0] == nullptr) || (block.numSamples <= 0)) {
        return;
    }

    const float balanceVolts = params_.global.balance * kBalanceVolts;
    const float color = params_.global.thdColor;
    const bool centered = (balanceVolts == 0.0f);
    const bool sharedBias = (biasGridVolts_[0] == biasGridVolts_[1]);
    float* left = block.audio[0];
    float* right = block.audio[1];
    const bool stereo = (right != nullptr) && (right != left);

    for (int i = 0; i < block.numSamples; ++i) {
        float y0 = 0.0f;
        float y1 = 0.0f;

        if (sharedBias) {
            // Both channels normally share Bias and Control Gang, so the
            // operating point (and its table lookups) is evaluated once per
            // sample and reused by both channels.
            const float gridBase = biasGridVolts_[0] - controlVoltage_;
            const float positiveGrid = centered ? gridBase : (gridBase + balanceVolts);
            const float slopeBase = curve_.slope(gridBase);
            const float slopePositive = centered ? slopeBase : curve_.slope(positiveGrid);
            const float linearGain = (slopePositive + slopeBase) * makeup_;
            // At Balance 0 the two halves are identical, so the quiescent
            // differential current is exactly zero; skip two table lookups.
            const float quiescent =
                centered ? 0.0f : (curve_.current(positiveGrid) - curve_.current(gridBase));
            y0 = shapeSample(left[i], color, gridBase, positiveGrid, slopeBase, slopePositive,
                             linearGain, quiescent);
            if (stereo) {
                y1 = shapeSample(right[i], color, gridBase, positiveGrid, slopeBase, slopePositive,
                                 linearGain, quiescent);
            }
        } else {
            const float gridBase0 = biasGridVolts_[0] - controlVoltage_;
            const float positiveGrid0 = centered ? gridBase0 : (gridBase0 + balanceVolts);
            const float slopeBase0 = curve_.slope(gridBase0);
            const float slopePositive0 = centered ? slopeBase0 : curve_.slope(positiveGrid0);
            const float linearGain0 = (slopePositive0 + slopeBase0) * makeup_;
            const float quiescent0 =
                centered ? 0.0f : (curve_.current(positiveGrid0) - curve_.current(gridBase0));
            y0 = shapeSample(left[i], color, gridBase0, positiveGrid0, slopeBase0, slopePositive0,
                             linearGain0, quiescent0);

            if (stereo) {
                const float gridBase1 = biasGridVolts_[1] - controlVoltage_;
                const float positiveGrid1 = centered ? gridBase1 : (gridBase1 + balanceVolts);
                const float slopeBase1 = curve_.slope(gridBase1);
                const float slopePositive1 = centered ? slopeBase1 : curve_.slope(positiveGrid1);
                const float linearGain1 = (slopePositive1 + slopeBase1) * makeup_;
                const float quiescent1 =
                    centered ? 0.0f : (curve_.current(positiveGrid1) - curve_.current(gridBase1));
                y1 = shapeSample(right[i], color, gridBase1, positiveGrid1, slopeBase1,
                                 slopePositive1, linearGain1, quiescent1);
            }
        }

        left[i] = y0;
        if (stereo) {
            right[i] = y1;
        }

        if (internalControl_) {
            // Feedback tap: the detector reads the cell output.
            const float level = stereo ? std::max(std::fabs(y0), std::fabs(y1)) : std::fabs(y0);
            detectorState_ = std::max(level, detectorState_ * detectorCoefficient_);
            const float levelDb = 20.0f * fastLog10(std::max(detectorState_, 1.0e-9f));
            // Time the gain reduction itself, not the control voltage: the
            // voltage->GR curve is nonlinear, so smoothing volts would stretch
            // the measured attack/release away from the target table.
            const float openLoopGr = std::clamp(levelDb - thresholdDb_, 0.0f, 32.0f);
            // The feedback tap solves dg/dt = (L - 2g)/tau at the linear
            // operating point (Color 0, ADR 0003), so the loop runs twice as
            // fast as the RC tau. The internal attack tau is therefore twice
            // the table value and the measured 10-90% time is the table value,
            // independent of static depth. Release has no such doubling (the
            // target is zero), so its tau maps one-to-one.
            const float smoothedGr = timing_.process(openLoopGr);
            controlVoltage_ = controlForReduction(smoothedGr);
        }
    }

    updateReduction();
    block.gainReductionDb[0] = reductionDb_[0];
    block.gainReductionDb[1] = reductionDb_[1];
}

} // namespace mesh_dsp
