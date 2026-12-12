#pragma once

#include "mesh_dsp/igain_cell.h"
#include "mesh_dsp/koren_curve.h"
#include "mesh_dsp/params.h"
#include "mesh_dsp/sidechain_eq.h"
#include "mesh_dsp/smoothed_value.h"
#include "mesh_dsp/timing_network.h"

namespace mesh_dsp {

// Koren 6386 push-pull gain cell with per-channel feedback detectors, detector
// linking, sidechain EQ/tap/source, and Sidechain Listen.
//
// Per sample the cell evaluates the differential plate-current response
//     f(vg + x) - f(vg - x)
// where vg is the per-channel operating point set by Bias minus that channel's
// control voltage. Each channel has its own peak follower, timing network and
// control voltage; Detector Link blends the two follower levels before the
// timing stage, so 0% Link gives independent Mid/Side gain reduction and 100%
// Link gives the original locked-stereo behaviour.
//
// The detector source is either the cell output (Feedback), the engine-supplied
// sidechain (Feed-Forward or External), conditioned by the built-in 12 dB/oct
// HPF and 6 dB/oct tilt. Sidechain Listen writes that conditioned signal to
// block.listen for zero-GR monitoring.
//
// setControlVoltage() switches to external control for static characterisation
// (ticket 02's seam); setInternalControl(true) returns to the loop.
//
// THD/Color blends between the local linear tangent (0%, no added distortion)
// and the full curve (100%); above 100% the drive is scaled and renormalised.
//
// setParams() is message-thread only: it rebuilds the curve and control tables.
class VarMuCell final : public IGainCell {
public:
    void prepare(double runRate, int maxBlockSize) override;
    void reset() noexcept override;
    void process(GainCellBlock& block) noexcept override;
    void setParams(const EngineParams& params) noexcept override;
    [[nodiscard]] bool isAtRest() const noexcept override;

    // External control seam. Calling this disables the internal detector.
    void setControlVoltage(float volts) noexcept;
    void setInternalControl(bool enabled) noexcept;
    [[nodiscard]] bool isInternalControl() const noexcept { return internalControl_; }
    [[nodiscard]] float controlVoltage() const noexcept { return controlVoltage_[0]; }
    [[nodiscard]] float controlVoltage(int channel) const noexcept {
        return controlVoltage_[(channel == 1) ? 1 : 0];
    }

    [[nodiscard]] float controlVoltageForReductionDb(float reductionDb,
                                                     int channel = 0) const noexcept;
    [[nodiscard]] float gainReductionDb(int channel = 0) const noexcept;

    [[nodiscard]] const KorenCurve& curve() const noexcept { return curve_; }

    // Pure steady-state gain reduction and output level (dB) matching the
    // closed-loop detector law, shared by Auto Gain and UI transfer curve plots.
    [[nodiscard]] static float staticGainReductionDb(float inputLevelDb, float threshold,
                                                     float bias, float calibrationDbfs,
                                                     SidechainTap tap) noexcept;
    [[nodiscard]] static float staticOutputDb(float inputLevelDb, float threshold, float bias,
                                              float calibrationDbfs, SidechainTap tap) noexcept;

private:
    void rebuild() noexcept;
    void updateDerived() noexcept;
    void updateReduction() noexcept;
    [[nodiscard]] float controlForReduction(float reductionDb, int channel) const noexcept;
    [[nodiscard]] float shapeSample(float sample, float color, float gridBase, float positiveGrid,
                                    float slopeBase, float slopePositive, float linearGain,
                                    float quiescent, float sampleMakeup) const noexcept;
    [[nodiscard]] float sampleRate() const noexcept;

    static constexpr float kBiasVoltsPerStep = 1.0f;
    static constexpr float kBalanceVolts = 4.0f;
    static constexpr float kDriveVoltsPerUnit = 8.0f;
    static constexpr float kNominalBias = 5.0f;
    static constexpr float kMaxControlVolts = 40.0f;
    static constexpr float kMaxDriveVolts = 1.0e6f;
    static constexpr int kControlTableSize = 65;
    static constexpr float kControlTableStepDb = 0.5f;
    static constexpr double kTapCrossfadeSeconds = 0.010;

    KorenCurve curve_{};
    KorenCurve idealCurve_{};
    bool idealCurveBuilt_ = false;
    TimingNetwork timing_[2]{};
    SidechainEq sidechainEq_{};
    EngineParams params_{};
    float biasGridVolts_[2] = {-kNominalBias * kBiasVoltsPerStep, -kNominalBias* kBiasVoltsPerStep};
    float cachedMakeup_[2] = {1.0f, 1.0f};
    float controlTable_[2][kControlTableSize]{};
    float builtTableBias_[2] = {1.0e9f, 1.0e9f};
    int builtTableSeed_ = -1;
    float driveScale_ = 1.0f;
    float detectorCoefficient_ = 0.0f;
    float detectorState_[2] = {0.0f, 0.0f};
    float sampleRate_ = 48000.0f;
    float controlVoltage_[2] = {0.0f, 0.0f};
    float reductionDb_[2] = {0.0f, 0.0f};
    float tapBlend_ = 1.0f;
    float tapStep_ = 0.0f;
    float tapPreviousLevel_[2] = {0.0f, 0.0f};
    SmoothedValue biasSmooth_[2]{};
    SmoothedValue thresholdSmooth_[2]{};
    SmoothedValue colorSmooth_{};
    SmoothedValue balanceSmooth_{};
    SmoothedValue linkSmooth_{};
    float hpfTarget_ = 0.0f;
    float tiltTarget_ = 0.0f;
    float hpfSmoothed_ = 0.0f;
    float tiltSmoothed_ = 0.0f;
    bool smoothersPrimed_ = false;
    SidechainTap lastTap_ = SidechainTap::Feedback;
    SidechainSource lastSource_ = SidechainSource::Internal;
    int builtSeed_ = 0;
    bool built_ = false;
    bool internalControl_ = true;
    bool identicalChannels_ = true;
    // Timing state is only rebuilt when the ballistics inputs or rate change,
    // so unrelated parameter edits do not reset the RC network.
    bool timingReady_ = false;
    float timingRate_ = 0.0f;
    TimeConstant timingTimeConstant_[2] = {TimeConstant::Rc1, TimeConstant::Rc1};
    float timingAttack_[2] = {-1.0f, -1.0f};
    float timingRelease_[2] = {-1.0f, -1.0f};
};

} // namespace mesh_dsp
