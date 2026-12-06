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
// minimax log2 polynomial is accurate to a few thousandths of a dB and avoids
// a library call on every oversampled sample.
[[nodiscard]] MESH_FORCEINLINE float fastLog10(float value) noexcept {
    if (!(value > 0.0f)) {
        return -90.0f;
    }
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
    const int exponent = static_cast<int>((bits >> 23) & 0xFFu) - 127;
    const std::uint32_t mantissaBits = (bits & 0x007FFFFFu) | 0x3F800000u;
    const float m = std::bit_cast<float>(mantissaBits);
    const float p =
        ((((-0.08001087690681494f * m + 0.6355111165203532f) * m - 2.0994022811883273f) * m +
          4.04961689258613f) *
             m -
         2.50561466198008f);
    const float log2Value = static_cast<float>(exponent) + p;
    return log2Value * 0.30102999566f;
}

// Closed-loop attack scale (ticket 03). Calibrated at the spec's 10 dB GR,
// Color 0, 96 kHz point.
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
    // Hermite table interpolation the audio path uses, so seed 0 is exactly
    // unity on the linear path.
    const float nominalGrid = -kNominalBias * kBiasVoltsPerStep;
    KorenCurve idealCurve;
    idealCurve.build(TubeParams{});
    const float idealSlope = idealCurve.slope(nominalGrid);
    makeup_ = (idealSlope > 0.0f) ? (1.0f / (2.0f * idealSlope * kDriveVoltsPerUnit)) : 0.0f;
}

void VarMuCell::updateDerived() noexcept {
    driveScale_ = std::pow(10.0f, (params_.global.calibrationDbfs + 18.0f) / 20.0f);
    for (int channel = 0; channel < 2; ++channel) {
        thresholdDb_[channel] = 6.0f - (3.0f * params_.channel[channel].threshold);
        biasGridVolts_[channel] = -params_.channel[channel].bias * kBiasVoltsPerStep;
    }
    identicalChannels_ = (params_.channel[0].bias == params_.channel[1].bias) &&
                         (params_.channel[0].threshold == params_.channel[1].threshold) &&
                         (params_.channel[0].timeConstant == params_.channel[1].timeConstant) &&
                         (params_.channel[0].attack == params_.channel[1].attack) &&
                         (params_.channel[0].release == params_.channel[1].release);

    if (!smoothersPrimed_) {
        for (int channel = 0; channel < 2; ++channel) {
            biasSmooth_[channel].reset(biasGridVolts_[channel]);
            thresholdSmooth_[channel].reset(thresholdDb_[channel]);
        }
        colorSmooth_.reset(params_.global.thdColor);
        balanceSmooth_.reset(params_.global.balance * kBalanceVolts);
        linkSmooth_.reset(params_.global.detectorLink);
        hpfSmoothed_ = params_.global.sidechainHpfHz;
        tiltSmoothed_ = params_.global.sidechainTiltDb;
        smoothersPrimed_ = true;
    } else {
        for (int channel = 0; channel < 2; ++channel) {
            biasSmooth_[channel].setTarget(biasGridVolts_[channel]);
            thresholdSmooth_[channel].setTarget(thresholdDb_[channel]);
        }
        colorSmooth_.setTarget(params_.global.thdColor);
        balanceSmooth_.setTarget(params_.global.balance * kBalanceVolts);
        linkSmooth_.setTarget(params_.global.detectorLink);
        // Block-rate one-pole: the EQ state stays continuous while the
        // coefficients move toward the new HPF/tilt setting.
        hpfSmoothed_ += 0.15f * (params_.global.sidechainHpfHz - hpfSmoothed_);
        tiltSmoothed_ += 0.15f * (params_.global.sidechainTiltDb - tiltSmoothed_);
    }

    bool timingChanged = !timingReady_ || (sampleRate() != timingRate_);
    for (int channel = 0; (channel < 2) && !timingChanged; ++channel) {
        timingChanged = (params_.channel[channel].timeConstant != timingTimeConstant_[channel]) ||
                        (params_.channel[channel].attack != timingAttack_[channel]) ||
                        (params_.channel[channel].release != timingRelease_[channel]);
    }
    if (timingChanged) {
        const bool rateChanged = (sampleRate() != timingRate_);
        for (int channel = 0; channel < 2; ++channel) {
            Ballistics ballistics =
                ballisticsFor(params_.channel[channel].timeConstant,
                              params_.channel[channel].attack, params_.channel[channel].release);
            ballistics.attackMs *= loopAttackScale(ballistics.attackMs);
            if (timingReady_ && !rateChanged) {
                timing_[channel].retune(ballistics);
            } else {
                timing_[channel].prepare(sampleRate(), ballistics);
            }
            timingTimeConstant_[channel] = params_.channel[channel].timeConstant;
            timingAttack_[channel] = params_.channel[channel].attack;
            timingRelease_[channel] = params_.channel[channel].release;
        }
        timingReady_ = true;
        timingRate_ = sampleRate();
    }

    sidechainEq_.setParams(hpfSmoothed_, tiltSmoothed_);

    for (int channel = 0; channel < 2; ++channel) {
        for (int index = 0; index < kControlTableSize; ++index) {
            controlTable_[channel][index] = controlVoltageForReductionDb(
                static_cast<float>(index) * kControlTableStepDb, channel);
        }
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
    tapStep_ = static_cast<float>(1.0 / (kTapCrossfadeSeconds * sampleRate_));
    detectorState_[0] = 0.0f;
    detectorState_[1] = 0.0f;
    for (int channel = 0; channel < 2; ++channel) {
        biasSmooth_[channel].prepare(sampleRate_, 0.010);
        thresholdSmooth_[channel].prepare(sampleRate_, 0.010);
    }
    colorSmooth_.prepare(sampleRate_, 0.005);
    balanceSmooth_.prepare(sampleRate_, 0.005);
    linkSmooth_.prepare(sampleRate_, 0.010);
    smoothersPrimed_ = false;
    sidechainEq_.prepare(sampleRate_);
    if (!built_) {
        rebuild();
    }
    updateDerived();
    // The first parameter application after prepare must snap (not glide) from
    // the engine's default snapshot to the caller's actual settings.
    smoothersPrimed_ = false;
}

void VarMuCell::setParams(const EngineParams& params) noexcept {
    const SidechainTap previousTap = lastTap_;
    const SidechainSource previousSource = lastSource_;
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
    params_.global.sidechainHpfHz =
        std::clamp(finiteOr(params_.global.sidechainHpfHz, 0.0f), 0.0f, kSidechainHpfMaxHz);
    params_.global.sidechainTiltDb = std::clamp(finiteOr(params_.global.sidechainTiltDb, 0.0f),
                                                -kSidechainTiltMaxDb, kSidechainTiltMaxDb);

    const bool pathChanged =
        (params_.global.tap != previousTap) || (params_.global.source != previousSource);
    if (pathChanged) {
        tapPreviousLevel_[0] = detectorState_[0];
        tapPreviousLevel_[1] = detectorState_[1];
        tapBlend_ = 0.0f;
    }
    lastTap_ = params_.global.tap;
    lastSource_ = params_.global.source;

    if (!built_ || (params_.config.unitSeed != builtSeed_)) {
        rebuild();
    }
    updateDerived();
}

void VarMuCell::reset() noexcept {
    detectorState_[0] = 0.0f;
    detectorState_[1] = 0.0f;
    timing_[0].reset();
    timing_[1].reset();
    controlVoltage_[0] = 0.0f;
    controlVoltage_[1] = 0.0f;
    sidechainEq_.reset();
    tapBlend_ = 1.0f;
    tapPreviousLevel_[0] = 0.0f;
    tapPreviousLevel_[1] = 0.0f;
    for (int channel = 0; channel < 2; ++channel) {
        biasSmooth_[channel].reset(biasGridVolts_[channel]);
        thresholdSmooth_[channel].reset(thresholdDb_[channel]);
    }
    colorSmooth_.reset(params_.global.thdColor);
    balanceSmooth_.reset(params_.global.balance * kBalanceVolts);
    linkSmooth_.reset(params_.global.detectorLink);
    hpfSmoothed_ = params_.global.sidechainHpfHz;
    tiltSmoothed_ = params_.global.sidechainTiltDb;
    smoothersPrimed_ = true;
    updateReduction();
}

bool VarMuCell::isAtRest() const noexcept {
    constexpr float kRestEpsilon = 1.0e-4f;
    return (std::fabs(detectorState_[0]) <= kRestEpsilon) &&
           (std::fabs(detectorState_[1]) <= kRestEpsilon) &&
           (std::fabs(controlVoltage_[0]) <= kRestEpsilon) &&
           (std::fabs(controlVoltage_[1]) <= kRestEpsilon) &&
           (timing_[0].value() <= kRestEpsilon) && (timing_[1].value() <= kRestEpsilon) &&
           sidechainEq_.isAtRest();
}

void VarMuCell::setControlVoltage(float volts) noexcept {
    internalControl_ = false;
    const float clamped = std::clamp(finiteOr(volts, 0.0f), 0.0f, kMaxControlVolts);
    controlVoltage_[0] = clamped;
    controlVoltage_[1] = clamped;
    updateReduction();
}

void VarMuCell::setInternalControl(bool enabled) noexcept {
    internalControl_ = enabled;
    if (enabled) {
        controlVoltage_[0] = 0.0f;
        controlVoltage_[1] = 0.0f;
        detectorState_[0] = 0.0f;
        detectorState_[1] = 0.0f;
        timing_[0].reset();
        timing_[1].reset();
    }
    updateReduction();
}

void VarMuCell::updateReduction() noexcept {
    for (int channel = 0; channel < 2; ++channel) {
        const float reference = curve_.slope(biasGridVolts_[channel]);
        const float current = curve_.slope(biasGridVolts_[channel] - controlVoltage_[channel]);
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

MESH_FORCEINLINE float VarMuCell::controlForReduction(float reductionDb,
                                                      int channel) const noexcept {
    const float clamped = std::clamp(reductionDb, 0.0f, 32.0f);
    const float position = clamped / kControlTableStepDb;
    const int index = std::min(static_cast<int>(position), kControlTableSize - 2);
    const float fraction = position - static_cast<float>(index);
    const float* table = controlTable_[(channel == 1) ? 1 : 0];
    return (table[index] * (1.0f - fraction)) + (table[index + 1] * fraction);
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

    const bool mono = block.mono;
    const bool useSidechain = (params_.global.source == SidechainSource::External) ||
                              (params_.global.tap == SidechainTap::FeedForward);
    const float linkTarget = mono ? 1.0f : std::clamp(block.detectorLink, 0.0f, 1.0f);
    linkSmooth_.setTarget(linkTarget);
    const float linkStart = linkSmooth_.current();

    float* left = block.audio[0];
    float* right = block.audio[1];
    const bool stereo = (right != nullptr) && (right != left);

    const auto shapeForChannel = [&](int channel, float sample, float colorValue,
                                     float balanceValue, bool centeredValue) -> float {
        const float gridBase = biasSmooth_[channel].next() - controlVoltage_[channel];
        const float positiveGrid = centeredValue ? gridBase : (gridBase + balanceValue);
        const float slopeBase = curve_.slope(gridBase);
        const float slopePositive = centeredValue ? slopeBase : curve_.slope(positiveGrid);
        const float linearGain = (slopePositive + slopeBase) * makeup_;
        const float quiescent =
            centeredValue ? 0.0f : (curve_.current(positiveGrid) - curve_.current(gridBase));
        return shapeSample(sample, colorValue, gridBase, positiveGrid, slopeBase, slopePositive,
                           linearGain, quiescent);
    };

    const bool singleDetector = stereo && !mono && identicalChannels_ && (linkStart >= 0.999f) &&
                                (controlVoltage_[0] == controlVoltage_[1]);

    for (int i = 0; i < block.numSamples; ++i) {
        float colorNow = colorSmooth_.next();
        if (std::fabs(colorNow - 1.0f) < 1.0e-4f) {
            colorNow = 1.0f;
        }
        const float balanceNow = balanceSmooth_.next();
        const bool centeredNow = (balanceNow == 0.0f);
        const bool shared = mono || (!stereo) ||
                            ((biasGridVolts_[0] == biasGridVolts_[1]) &&
                             (controlVoltage_[0] == controlVoltage_[1]) &&
                             (biasSmooth_[0].target() == biasSmooth_[1].target()));

        float y0 = 0.0f;
        float y1 = 0.0f;
        if (shared) {
            // Both channels normally share Bias and Control Gang, so the
            // operating point and its table lookups are evaluated once.
            const float gridBase = biasSmooth_[0].next() - controlVoltage_[0];
            const float positiveGrid = centeredNow ? gridBase : (gridBase + balanceNow);
            const float slopeBase = curve_.slope(gridBase);
            const float slopePositive = centeredNow ? slopeBase : curve_.slope(positiveGrid);
            const float linearGain = (slopePositive + slopeBase) * makeup_;
            const float quiescent =
                centeredNow ? 0.0f : (curve_.current(positiveGrid) - curve_.current(gridBase));
            y0 = shapeSample(left[i], colorNow, gridBase, positiveGrid, slopeBase, slopePositive,
                             linearGain, quiescent);
            if (stereo) {
                y1 = shapeSample(right[i], colorNow, gridBase, positiveGrid, slopeBase,
                                 slopePositive, linearGain, quiescent);
            }
        } else {
            y0 = shapeForChannel(0, left[i], colorNow, balanceNow, centeredNow);
            if (stereo) {
                y1 = shapeForChannel(1, right[i], colorNow, balanceNow, centeredNow);
            }
        }

        left[i] = y0;
        if (stereo) {
            right[i] = y1;
        }

        float detectorLeft = 0.0f;
        float detectorRight = 0.0f;
        if (useSidechain) {
            detectorLeft = (block.sidechain[0] != nullptr) ? block.sidechain[0][i] : 0.0f;
            detectorRight = (block.sidechain[1] != nullptr) ? block.sidechain[1][i] : 0.0f;
        } else {
            detectorLeft = y0;
            detectorRight = stereo ? y1 : y0;
        }
        sidechainEq_.processSample(detectorLeft, detectorRight);
        if (block.listen[0] != nullptr) {
            block.listen[0][i] = detectorLeft;
        }
        if (block.listen[1] != nullptr) {
            block.listen[1][i] = detectorRight;
        }

        if (internalControl_) {
            const float linkNow = linkSmooth_.next();
            float newLevel0 = std::fabs(detectorLeft);
            float newLevel1 = (stereo && !mono) ? std::fabs(detectorRight) : newLevel0;
            if (tapBlend_ < 1.0f) {
                newLevel0 = ((1.0f - tapBlend_) * tapPreviousLevel_[0]) + (tapBlend_ * newLevel0);
                newLevel1 = ((1.0f - tapBlend_) * tapPreviousLevel_[1]) + (tapBlend_ * newLevel1);
                tapBlend_ = std::min(1.0f, tapBlend_ + tapStep_);
            }
            detectorState_[0] = std::max(newLevel0, detectorState_[0] * detectorCoefficient_);
            if (singleDetector) {
                detectorState_[1] = detectorState_[0];
            } else if (stereo && !mono) {
                detectorState_[1] = std::max(newLevel1, detectorState_[1] * detectorCoefficient_);
            } else {
                detectorState_[1] = detectorState_[0];
            }

            const float linked = std::max(detectorState_[0], detectorState_[1]);
            const int count = (!stereo || mono || singleDetector) ? 1 : 2;
            for (int channel = 0; channel < count; ++channel) {
                const float detector = detectorState_[channel];
                const float effective = ((1.0f - linkNow) * detector) + (linkNow * linked);
                const float levelDb = 20.0f * fastLog10(std::max(effective, 1.0e-9f));
                const float thresholdNow = thresholdSmooth_[channel].next();
                const float openLoopGr = std::clamp(levelDb - thresholdNow, 0.0f, 32.0f);
                const float smoothedGr = timing_[channel].process(openLoopGr);
                controlVoltage_[channel] = controlForReduction(smoothedGr, channel);
            }
            if (count == 1) {
                controlVoltage_[1] = controlVoltage_[0];
            }
        }
    }

    updateReduction();
    block.gainReductionDb[0] = reductionDb_[0];
    block.gainReductionDb[1] = reductionDb_[1];
}

} // namespace mesh_dsp
