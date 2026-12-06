#pragma once

#include "mesh_dsp/igain_cell.h"
#include "mesh_dsp/koren_curve.h"
#include "mesh_dsp/params.h"

namespace mesh_dsp {

// Koren 6386 push-pull gain cell (ticket 02).
//
// The cell evaluates the differential plate-current response
//     f(vg + x) - f(vg - x)
// of a remote-cutoff triode, where vg is the per-channel operating point set by
// Bias minus the control voltage. Ticket 03 drives the control voltage from the
// rectified, timed sidechain; for now it is set explicitly.
//
// THD/Color blends between the local linear tangent (0%, no added distortion)
// and the full curve (100%); above 100% the drive is scaled and renormalised.
//
// The quiescent term is subtracted from the output, so silence produces
// silence even with Balance engaged. Balance still breaks the odd symmetry of
// the signal path, which is what produces even harmonics and, once the timing
// network exists, the attack thump described in the spec.
//
// setParams() is message-thread only: it may rebuild the curve table.
class VarMuCell final : public IGainCell {
public:
    void prepare(double runRate, int maxBlockSize) override;
    void reset() noexcept override;
    void process(GainCellBlock& block) noexcept override;
    void setParams(const EngineParams& params) noexcept override;

    // Static control-voltage seam (ticket 02). Ticket 03 replaces the manual
    // setter with the detector output.
    void setControlVoltage(float volts) noexcept;
    [[nodiscard]] float controlVoltage() const noexcept { return controlVoltage_; }

    // Control voltage that produces a requested static gain reduction on the
    // given channel's operating point.
    [[nodiscard]] float controlVoltageForReductionDb(float reductionDb,
                                                     int channel = 0) const noexcept;

    // Static gain reduction implied by Bias and the control voltage. The
    // reference is each channel's own rest gain at that Bias.
    [[nodiscard]] float gainReductionDb(int channel = 0) const noexcept;

    [[nodiscard]] const KorenCurve& curve() const noexcept { return curve_; }

private:
    void rebuild() noexcept;
    void updateReduction() noexcept;

    static constexpr float kBiasVoltsPerStep = 1.0f;
    static constexpr float kBalanceVolts = 4.0f;
    static constexpr float kDriveVoltsPerUnit = 8.0f;
    static constexpr float kNominalBias = 5.0f;
    static constexpr float kMaxControlVolts = 40.0f;
    static constexpr float kMaxDriveVolts = 1.0e6f;

    KorenCurve curve_{};
    EngineParams params_{};
    float biasGridVolts_[2] = {-kNominalBias * kBiasVoltsPerStep, -kNominalBias* kBiasVoltsPerStep};
    float makeup_ = 1.0f;
    float driveScale_ = 1.0f;
    float controlVoltage_ = 0.0f;
    float reductionDb_[2] = {0.0f, 0.0f};
    int builtSeed_ = 0;
    bool built_ = false;
};

} // namespace mesh_dsp
