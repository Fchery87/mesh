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

// Closed-loop attack scale. Calibrated across 96 kHz (2x), 192 kHz (4x), and
// 384 kHz (8x) so sub-millisecond attacks remain rate-invariant within +/- 10%.
[[nodiscard]] float loopAttackScale(float attackMs, float sampleRate) noexcept {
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
    float baseScale = kPoints[kCount - 1].scale;
    for (int i = 1; i < kCount; ++i) {
        if (a <= kPoints[i].ms) {
            const float t =
                std::log(a / kPoints[i - 1].ms) / std::log(kPoints[i].ms / kPoints[i - 1].ms);
            baseScale = kPoints[i - 1].scale + (t * (kPoints[i].scale - kPoints[i - 1].scale));
            break;
        }
    }
    // Above 96 kHz the peak follower samples the carrier more densely and
    // decays immediately between peaks, slowing short closed-loop attacks.
    if (sampleRate > 96000.0f) {
        const float octavesAbove96k = std::log2(sampleRate / 96000.0f);
        const float shortWeight = std::clamp(0.4f / (a + 0.1f), 0.0f, 1.0f);
        const float rateFactor =
            1.0f / (1.0f + (0.20f * shortWeight * std::sqrt(std::max(octavesAbove96k, 0.0f))));
        baseScale *= rateFactor;
    }
    return baseScale;
}

[[nodiscard]] MESH_FORCEINLINE float softKneeExcess(float deltaDb, float kneeDb) noexcept {
    const float halfKnee = 0.5f * kneeDb;
    if (deltaDb <= -halfKnee) {
        return 0.0f;
    }
    if (deltaDb >= halfKnee) {
        return deltaDb;
    }
    const float u = deltaDb + halfKnee;
    return (u * u) / (2.0f * kneeDb);
}

} // namespace

float VarMuCell::staticGainReductionDb(float inputLevelDb, float threshold, float bias,
                                       float calibrationDbfs, SidechainTap tap) noexcept {
    const float b = std::clamp(finiteOr(bias, 5.0f), kBiasMin, kBiasMax);
    const float thr = std::clamp(finiteOr(threshold, 0.0f), kThresholdMin, kThresholdMax);
    const float cal =
        std::clamp(finiteOr(calibrationDbfs, -18.0f), kCalibrationMinDbfs, kCalibrationMaxDbfs);
    const float effInputDb = inputLevelDb + (cal + 18.0f);
    const float effThresholdDb = (6.0f - (3.0f * thr)) - (0.8f * (b - 5.0f));
    const float kneeDb = 1.0f + (0.8f * b);
    const float halfKnee = 0.5f * kneeDb;

    if (tap == SidechainTap::FeedForward) {
        const float excess = softKneeExcess(effInputDb - effThresholdDb, kneeDb);
        const float ratioFf = 4.0f + (0.8f * b);
        const float gainFf = 1.0f - (1.0f / ratioFf);
        return std::clamp(gainFf * excess, 0.0f, 32.0f);
    }

    const float k = 1.0f + (0.08f * (b - 5.0f));
    const float d0 = effInputDb - effThresholdDb;
    if (d0 <= -halfKnee) {
        return 0.0f;
    }
    if (d0 >= (1.0f + k) * halfKnee) {
        return std::clamp((k / (1.0f + k)) * d0, 0.0f, 32.0f);
    }
    const float a = k / (2.0f * kneeDb);
    const float c = d0 + halfKnee;
    const float u = (-1.0f + std::sqrt(1.0f + (4.0f * a * c))) / (2.0f * a);
    return std::clamp(c - u, 0.0f, 32.0f);
}

float VarMuCell::staticOutputDb(float inputLevelDb, float threshold, float bias,
                                float calibrationDbfs, SidechainTap tap) noexcept {
    return inputLevelDb -
           staticGainReductionDb(inputLevelDb, threshold, bias, calibrationDbfs, tap);
}

void VarMuCell::rebuild() noexcept {
    if (!idealCurveBuilt_) {
        idealCurve_.build(TubeParams{});
        idealCurveBuilt_ = true;
    }
    if (params_.config.unitSeed == 0) {
        curve_ = idealCurve_;
    } else {
        curve_.build(seededParams(params_.config.unitSeed));
    }
    builtSeed_ = params_.config.unitSeed;
    built_ = true;
}

void VarMuCell::updateDerived() noexcept {
    driveScale_ = std::pow(10.0f, (params_.global.calibrationDbfs + 18.0f) / 20.0f);
    const float invDriveScale = 1.0f / (2.0f * kDriveVoltsPerUnit * driveScale_);
    for (int channel = 0; channel < 2; ++channel) {
        biasGridVolts_[channel] = -params_.channel[channel].bias * kBiasVoltsPerStep;
        const float idealSlope = idealCurve_.slope(biasGridVolts_[channel]);
        cachedMakeup_[channel] = (idealSlope > 0.0f) ? (invDriveScale / idealSlope) : 0.0f;
    }
    identicalChannels_ = (params_.channel[0].bias == params_.channel[1].bias) &&
                         (params_.channel[0].threshold == params_.channel[1].threshold) &&
                         (params_.channel[0].timeConstant == params_.channel[1].timeConstant) &&
                         (params_.channel[0].attack == params_.channel[1].attack) &&
                         (params_.channel[0].release == params_.channel[1].release);

    hpfTarget_ = (params_.global.sidechainHpfHz >= kSidechainHpfMinHz)
                     ? params_.global.sidechainHpfHz
                     : 0.0f;
    tiltTarget_ = params_.global.sidechainTiltDb;

    if (!smoothersPrimed_) {
        for (int channel = 0; channel < 2; ++channel) {
            biasSmooth_[channel].reset(biasGridVolts_[channel]);
            thresholdSmooth_[channel].reset(params_.channel[channel].threshold);
        }
        colorSmooth_.reset(params_.global.thdColor);
        balanceSmooth_.reset(params_.global.balance * kBalanceVolts);
        linkSmooth_.reset(params_.global.detectorLink);
        hpfSmoothed_ = hpfTarget_;
        tiltSmoothed_ = tiltTarget_;
        sidechainEq_.setParams(hpfSmoothed_, tiltSmoothed_);
        smoothersPrimed_ = true;
    } else {
        for (int channel = 0; channel < 2; ++channel) {
            biasSmooth_[channel].setTarget(biasGridVolts_[channel]);
            thresholdSmooth_[channel].setTarget(params_.channel[channel].threshold);
        }
        colorSmooth_.setTarget(params_.global.thdColor);
        balanceSmooth_.setTarget(params_.global.balance * kBalanceVolts);
        linkSmooth_.setTarget(params_.global.detectorLink);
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
            ballistics.attackMs *= loopAttackScale(ballistics.attackMs, sampleRate());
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

    const bool seedChanged = (builtTableSeed_ != builtSeed_);
    for (int channel = 0; channel < 2; ++channel) {
        if (seedChanged || (builtTableBias_[channel] != biasGridVolts_[channel])) {
            for (int index = 0; index < kControlTableSize; ++index) {
                controlTable_[channel][index] = controlVoltageForReductionDb(
                    static_cast<float>(index) * kControlTableStepDb, channel);
            }
            builtTableBias_[channel] = biasGridVolts_[channel];
        }
    }
    builtTableSeed_ = builtSeed_;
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
    params_.global.detectorLink =
        std::clamp(finiteOr(params_.global.detectorLink, 1.0f), 0.0f, 1.0f);
    params_.global.balance = std::clamp(finiteOr(params_.global.balance, 0.0f), -1.0f, 1.0f);
    params_.global.thdColor = std::clamp(finiteOr(params_.global.thdColor, 1.0f), 0.0f, 2.0f);
    params_.global.calibrationDbfs = std::clamp(finiteOr(params_.global.calibrationDbfs, -18.0f),
                                                kCalibrationMinDbfs, kCalibrationMaxDbfs);
    params_.global.sidechainHpfHz =
        std::clamp(finiteOr(params_.global.sidechainHpfHz, 0.0f), 0.0f, kSidechainHpfMaxHz);
    params_.global.sidechainTiltDb = std::clamp(finiteOr(params_.global.sidechainTiltDb, 0.0f),
                                                -kSidechainTiltMaxDb, kSidechainTiltMaxDb);
    params_.config.unitSeed = std::clamp(params_.config.unitSeed, 0, kUnitSeedMax);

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
        thresholdSmooth_[channel].reset(params_.channel[channel].threshold);
    }
    colorSmooth_.reset(params_.global.thdColor);
    balanceSmooth_.reset(params_.global.balance * kBalanceVolts);
    linkSmooth_.reset(params_.global.detectorLink);
    hpfSmoothed_ = hpfTarget_;
    tiltSmoothed_ = tiltTarget_;
    sidechainEq_.setParams(hpfSmoothed_, tiltSmoothed_);
    smoothersPrimed_ = true;
    updateReduction();
}

bool VarMuCell::isAtRest() const noexcept {
    constexpr float kRestEpsilon = 1.0e-4f;
    return (std::fabs(detectorState_[0]) <= kRestEpsilon) &&
           (std::fabs(detectorState_[1]) <= kRestEpsilon) &&
           (std::fabs(controlVoltage_[0]) <= kRestEpsilon) &&
           (std::fabs(controlVoltage_[1]) <= kRestEpsilon) && timing_[0].isAtRest(kRestEpsilon) &&
           timing_[1].isAtRest(kRestEpsilon) && sidechainEq_.isAtRest();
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
                                              float quiescent, float sampleMakeup) const noexcept {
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
               sampleMakeup;
    }
    const float driven = (color < 1.0f) ? x : (color * x);
    const float full =
        curve_.current(positiveGrid + driven) - curve_.current(gridBase - driven) - quiescent;
    if (color < 1.0f) {
        const float linear = (slopePositive + slopeBase) * x;
        return (((1.0f - color) * linear) + (color * full)) * sampleMakeup;
    }
    return (full / color) * sampleMakeup;
}

void VarMuCell::process(GainCellBlock& block) noexcept {
    if ((block.audio[0] == nullptr) || (block.numSamples <= 0)) {
        return;
    }

    // Advance block-rate sidechain EQ smoothing on every audio block so HPF and
    // Tilt converge cleanly even when setParams() only runs on dirty blocks.
    if ((hpfSmoothed_ != hpfTarget_) || (tiltSmoothed_ != tiltTarget_)) {
        const float alpha = static_cast<float>(
            1.0 - std::exp(-static_cast<double>(block.numSamples) / (0.015 * sampleRate_)));
        hpfSmoothed_ += alpha * (hpfTarget_ - hpfSmoothed_);
        tiltSmoothed_ += alpha * (tiltTarget_ - tiltSmoothed_);
        if (std::fabs(hpfTarget_ - hpfSmoothed_) < 0.05f) {
            hpfSmoothed_ = hpfTarget_;
        }
        if ((hpfTarget_ <= 0.0f) && (hpfSmoothed_ < 1.0f)) {
            hpfSmoothed_ = 0.0f;
        }
        if (std::fabs(tiltTarget_ - tiltSmoothed_) < 1.0e-3f) {
            tiltSmoothed_ = tiltTarget_;
        }
        sidechainEq_.setParams(hpfSmoothed_, tiltSmoothed_);
    }

    const bool mono = block.mono;
    const bool useSidechain = (params_.global.source == SidechainSource::External) ||
                              (params_.global.tap == SidechainTap::FeedForward);
    const bool feedForward = (params_.global.tap == SidechainTap::FeedForward);
    const bool listening = (block.listen[0] != nullptr);
    const float linkTarget = mono ? 1.0f : std::clamp(block.detectorLink, 0.0f, 1.0f);
    linkSmooth_.setTarget(linkTarget);
    const float linkStart = linkSmooth_.current();

    float* left = block.audio[0];
    float* right = block.audio[1];
    const bool stereo = (right != nullptr) && (right != left);

    const float invDriveScale = 1.0f / (2.0f * kDriveVoltsPerUnit * driveScale_);
    const bool biasSmoothing = biasSmooth_[0].isSmoothing() || biasSmooth_[1].isSmoothing();
    const bool thresholdSmoothing =
        thresholdSmooth_[0].isSmoothing() || thresholdSmooth_[1].isSmoothing();
    const bool colorSmoothing = colorSmooth_.isSmoothing();
    const bool balanceSmoothing = balanceSmooth_.isSmoothing();
    const bool linkSmoothing = linkSmooth_.isSmoothing();

    const auto makeupAtBias = [&](int channel, float biasVolts) -> float {
        if (!biasSmoothing) {
            return cachedMakeup_[channel];
        }
        const float idealSlope = idealCurve_.slope(biasVolts);
        return (idealSlope > 0.0f) ? (invDriveScale / idealSlope) : 0.0f;
    };

    const auto shapeForChannel = [&](int channel, float sample, float colorValue,
                                     float balanceValue, bool centeredValue,
                                     float& outBiasVolts) -> float {
        outBiasVolts = biasSmoothing ? biasSmooth_[channel].next() : biasGridVolts_[channel];
        const float gridBase = outBiasVolts - controlVoltage_[channel];
        const float positiveGrid = centeredValue ? gridBase : (gridBase + balanceValue);
        const float slopeBase = curve_.slope(gridBase);
        const float slopePositive = centeredValue ? slopeBase : curve_.slope(positiveGrid);
        const float sampleMakeup = makeupAtBias(channel, outBiasVolts);
        const float linearGain = (slopePositive + slopeBase) * sampleMakeup;
        const float quiescent =
            centeredValue ? 0.0f : (curve_.current(positiveGrid) - curve_.current(gridBase));
        return shapeSample(sample, colorValue, gridBase, positiveGrid, slopeBase, slopePositive,
                           linearGain, quiescent, sampleMakeup);
    };

    const bool singleDetector = stereo && !mono && identicalChannels_ && (linkStart >= 0.999f) &&
                                (linkTarget >= 0.999f) &&
                                (controlVoltage_[0] == controlVoltage_[1]);

    float colorConst = colorSmooth_.current();
    if (std::fabs(colorConst - 1.0f) < 1.0e-4f) {
        colorConst = 1.0f;
    }
    const float balanceConst = balanceSmooth_.current();
    const bool centeredConst = (balanceConst == 0.0f);
    const float linkConst = linkSmooth_.current();

    const bool staticSharedBias = !biasSmoothing && (biasGridVolts_[0] == biasGridVolts_[1]);

    // Precompute constant detector shaping terms when Bias and Threshold are steady.
    const float staticBias0 =
        std::clamp(-biasGridVolts_[0] / kBiasVoltsPerStep, kBiasMin, kBiasMax);
    const float staticThreshold0 = params_.channel[0].threshold;
    const float staticEffThreshold0 =
        (6.0f - (3.0f * staticThreshold0)) - (0.8f * (staticBias0 - 5.0f));
    const float staticKnee0 = 1.0f + (0.8f * staticBias0);
    const float staticGain0 = feedForward ? (1.0f - (1.0f / (4.0f + (0.8f * staticBias0))))
                                          : (1.0f + (0.08f * (staticBias0 - 5.0f)));

    // Dedicated SSE2 stereo-pair fast path for the common steady-state case
    // (Color = 100%, Balance = 0%, Link = 100%, identical stereo channels,
    // no active smoothing or tap crossfade, Feedback tap, non-Listen).
    const bool eqActive = sidechainEq_.highPassActive() || sidechainEq_.tiltActive();
    const bool fastStereoColor1 = singleDetector && internalControl_ && !listening &&
                                  !useSidechain && !eqActive && !biasSmoothing &&
                                  !thresholdSmoothing && !colorSmoothing && !balanceSmoothing &&
                                  !linkSmoothing && (tapBlend_ >= 1.0f) && (colorConst == 1.0f) &&
                                  centeredConst && (biasGridVolts_[0] == biasGridVolts_[1]);

#if MESH_KOREN_SSE2
    if (fastStereoColor1) {
        const float biasV = biasGridVolts_[0];
        const float sampleMakeup = cachedMakeup_[0];
        const float driveMul = driveScale_ * kDriveVoltsPerUnit;
        const float detCoeff = detectorCoefficient_;
        const bool pdr = timing_[0].isProgramDependent();
        float detState = detectorState_[0];
        float cv = controlVoltage_[0];
        TimingNetwork& tim = timing_[0];

        for (int i = 0; i < block.numSamples; ++i) {
            const float x0 = std::clamp(left[i] * driveMul, -kMaxDriveVolts, kMaxDriveVolts);
            const float x1 = std::clamp(right[i] * driveMul, -kMaxDriveVolts, kMaxDriveVolts);
            const float gridBase = biasV - cv;
            const __m128 grids =
                _mm_set_ps(gridBase - x1, gridBase + x1, gridBase - x0, gridBase + x0);
            const __m128 currents = curve_.current4(grids);
            // Subtract [c0 - c1, c2 - c3] in registers with zero stack spill.
            const __m128 posC = _mm_shuffle_ps(currents, currents, _MM_SHUFFLE(2, 0, 2, 0));
            const __m128 negC = _mm_shuffle_ps(currents, currents, _MM_SHUFFLE(3, 1, 3, 1));
            const __m128 out = _mm_mul_ps(_mm_sub_ps(posC, negC), _mm_set1_ps(sampleMakeup));
            const float y0 = _mm_cvtss_f32(out);
            const float y1 = _mm_cvtss_f32(_mm_shuffle_ps(out, out, 1));
            left[i] = y0;
            right[i] = y1;

            const float linkedPeak = std::max(std::fabs(y0), std::fabs(y1)) * driveScale_;
            detState = std::max(linkedPeak, detState * detCoeff);
            const float levelDb = 20.0f * fastLog10(std::max(detState, 1.0e-9f));
            const float excess = softKneeExcess(levelDb - staticEffThreshold0, staticKnee0);
            const float openLoopGr = std::clamp(staticGain0 * excess, 0.0f, 32.0f);
            const float smoothedGr =
                pdr ? tim.process(openLoopGr) : tim.processFixedFinite(openLoopGr);
            cv = controlForReduction(smoothedGr, 0);
        }

        detectorState_[0] = detState;
        detectorState_[1] = detState;
        controlVoltage_[0] = cv;
        controlVoltage_[1] = cv;
        timing_[1] = timing_[0];
        thresholdSmooth_[1].reset(thresholdSmooth_[0].current());
        updateReduction();
        block.gainReductionDb[0] = reductionDb_[0];
        block.gainReductionDb[1] = reductionDb_[1];
        return;
    }
#endif

    for (int i = 0; i < block.numSamples; ++i) {
        const float in0 = left[i];
        const float in1 = stereo ? right[i] : in0;

        float colorNow = colorConst;
        if (colorSmoothing) {
            colorNow = colorSmooth_.next();
            if (std::fabs(colorNow - 1.0f) < 1.0e-4f) {
                colorNow = 1.0f;
            }
        }
        const float balanceNow = balanceSmoothing ? balanceSmooth_.next() : balanceConst;
        const bool centeredNow = balanceSmoothing ? (balanceNow == 0.0f) : centeredConst;
        const bool shared =
            mono || (!stereo) ||
            ((controlVoltage_[0] == controlVoltage_[1]) &&
             (staticSharedBias || ((biasGridVolts_[0] == biasGridVolts_[1]) &&
                                   (biasSmooth_[0].target() == biasSmooth_[1].target()) &&
                                   (biasSmooth_[0].current() == biasSmooth_[1].current()))));

        float biasVolts0 = biasGridVolts_[0];
        float biasVolts1 = biasGridVolts_[1];
        float y0 = 0.0f;
        float y1 = 0.0f;
        if (shared) {
            if (biasSmoothing) {
                biasVolts0 = biasSmooth_[0].next();
                biasVolts1 = biasVolts0;
                if (stereo) {
                    biasSmooth_[1].reset(biasVolts0);
                }
            } else {
                biasVolts0 = biasGridVolts_[0];
                biasVolts1 = biasVolts0;
            }
            const float gridBase = biasVolts0 - controlVoltage_[0];
            const float positiveGrid = centeredNow ? gridBase : (gridBase + balanceNow);
            const float sampleMakeup = makeupAtBias(0, biasVolts0);
            const bool needSlope = (colorNow < 1.0f);
            const float slopeBase = needSlope ? curve_.slope(gridBase) : 0.0f;
            const float slopePositive =
                needSlope ? (centeredNow ? slopeBase : curve_.slope(positiveGrid)) : 0.0f;
            const float linearGain = (slopePositive + slopeBase) * sampleMakeup;
            const float quiescent =
                centeredNow ? 0.0f : (curve_.current(positiveGrid) - curve_.current(gridBase));
            y0 = shapeSample(in0, colorNow, gridBase, positiveGrid, slopeBase, slopePositive,
                             linearGain, quiescent, sampleMakeup);
            if (stereo) {
                y1 = shapeSample(in1, colorNow, gridBase, positiveGrid, slopeBase, slopePositive,
                                 linearGain, quiescent, sampleMakeup);
            }
        } else {
            y0 = shapeForChannel(0, in0, colorNow, balanceNow, centeredNow, biasVolts0);
            if (stereo) {
                y1 = shapeForChannel(1, in1, colorNow, balanceNow, centeredNow, biasVolts1);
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
        } else if (listening) {
            // Sidechain Listen in Internal Feedback mode monitors the pre-GR key.
            detectorLeft = in0;
            detectorRight = in1;
        } else {
            detectorLeft = y0;
            detectorRight = stereo ? y1 : y0;
        }
        sidechainEq_.processSample(detectorLeft, detectorRight);
        if (listening) {
            block.listen[0][i] = detectorLeft;
            if (block.listen[1] != nullptr) {
                block.listen[1][i] = detectorRight;
            }
        }

        if (internalControl_ && !listening) {
            const float linkNow = linkSmoothing ? linkSmooth_.next() : linkConst;
            float newLevel0 = std::fabs(detectorLeft) * driveScale_;
            float newLevel1 =
                (stereo && !mono) ? (std::fabs(detectorRight) * driveScale_) : newLevel0;
            if (tapBlend_ < 1.0f) {
                newLevel0 = ((1.0f - tapBlend_) * tapPreviousLevel_[0]) + (tapBlend_ * newLevel0);
                newLevel1 = ((1.0f - tapBlend_) * tapPreviousLevel_[1]) + (tapBlend_ * newLevel1);
                tapBlend_ = std::min(1.0f, tapBlend_ + tapStep_);
            }
            if (singleDetector) {
                const float linkedPeak = std::max(newLevel0, newLevel1);
                detectorState_[0] = std::max(linkedPeak, detectorState_[0] * detectorCoefficient_);
                detectorState_[1] = detectorState_[0];
                const float levelDb = 20.0f * fastLog10(std::max(detectorState_[0], 1.0e-9f));
                float openLoopGr = 0.0f;
                if (!biasSmoothing && !thresholdSmoothing) {
                    const float excess = softKneeExcess(levelDb - staticEffThreshold0, staticKnee0);
                    openLoopGr = std::clamp(staticGain0 * excess, 0.0f, 32.0f);
                } else {
                    const float thresholdNow =
                        thresholdSmoothing ? thresholdSmooth_[0].next() : staticThreshold0;
                    const float b = std::clamp(-biasVolts0 / kBiasVoltsPerStep, kBiasMin, kBiasMax);
                    const float effThresholdDb =
                        (6.0f - (3.0f * thresholdNow)) - (0.8f * (b - 5.0f));
                    const float kneeDb = 1.0f + (0.8f * b);
                    const float excess = softKneeExcess(levelDb - effThresholdDb, kneeDb);
                    const float ratioGain = feedForward ? (1.0f - (1.0f / (4.0f + (0.8f * b))))
                                                        : (1.0f + (0.08f * (b - 5.0f)));
                    openLoopGr = std::clamp(ratioGain * excess, 0.0f, 32.0f);
                }
                const float smoothedGr = timing_[0].process(openLoopGr);
                controlVoltage_[0] = controlForReduction(smoothedGr, 0);
                controlVoltage_[1] = controlVoltage_[0];
            } else {
                detectorState_[0] = std::max(newLevel0, detectorState_[0] * detectorCoefficient_);
                if (stereo && !mono) {
                    detectorState_[1] =
                        std::max(newLevel1, detectorState_[1] * detectorCoefficient_);
                } else {
                    detectorState_[1] = detectorState_[0];
                }

                const float linked = std::max(detectorState_[0], detectorState_[1]);
                const int count = (!stereo || mono) ? 1 : 2;
                const float biasPerChannel[2] = {
                    std::clamp(-biasVolts0 / kBiasVoltsPerStep, kBiasMin, kBiasMax),
                    std::clamp(-biasVolts1 / kBiasVoltsPerStep, kBiasMin, kBiasMax),
                };
                for (int channel = 0; channel < count; ++channel) {
                    const float detector = detectorState_[channel];
                    const float effective = ((1.0f - linkNow) * detector) + (linkNow * linked);
                    const float levelDb = 20.0f * fastLog10(std::max(effective, 1.0e-9f));
                    const float thresholdNow = thresholdSmoothing
                                                   ? thresholdSmooth_[channel].next()
                                                   : params_.channel[channel].threshold;
                    const float b = biasPerChannel[channel];
                    const float effThresholdDb =
                        (6.0f - (3.0f * thresholdNow)) - (0.8f * (b - 5.0f));
                    const float kneeDb = 1.0f + (0.8f * b);
                    const float excess = softKneeExcess(levelDb - effThresholdDb, kneeDb);
                    const float ratioGain = feedForward ? (1.0f - (1.0f / (4.0f + (0.8f * b))))
                                                        : (1.0f + (0.08f * (b - 5.0f)));
                    const float openLoopGr = std::clamp(ratioGain * excess, 0.0f, 32.0f);
                    const float smoothedGr = timing_[channel].process(openLoopGr);
                    controlVoltage_[channel] = controlForReduction(smoothedGr, channel);
                }
                if (count == 1) {
                    controlVoltage_[1] = controlVoltage_[0];
                }
            }
        }
    }

    if (singleDetector && internalControl_ && !listening) {
        timing_[1] = timing_[0];
        thresholdSmooth_[1].reset(thresholdSmooth_[0].current());
    }

    updateReduction();
    if (listening) {
        block.gainReductionDb[0] = 0.0f;
        block.gainReductionDb[1] = 0.0f;
    } else if (mono) {
        block.gainReductionDb[0] = reductionDb_[0];
        block.gainReductionDb[1] = reductionDb_[0];
    } else {
        block.gainReductionDb[0] = reductionDb_[0];
        block.gainReductionDb[1] = reductionDb_[1];
    }
}

} // namespace mesh_dsp
