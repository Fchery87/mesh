#pragma once

#include "mesh_dsp/igain_cell.h"
#include "mesh_dsp/koren_curve.h"
#include "mesh_dsp/params.h"

namespace mesh_dsp {

// Koren 6386 push-pull gain cell (ticket 02).
//
// The cell evaluates the differential plate-current response
//     f(vg + x) - f(vg - x)
// of a remote-cutoff triode, where vg is the operating point set by Bias minus
// the control voltage. Ticket 03 drives the control voltage from the
// rectified, timed sidechain; for now it is set explicitly.
//
// THD/Color blends between the local linear tangent (0%, no added distortion)
// and the full curve (100%); above 100% the drive is scaled and renormalised.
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

    // Control voltage that produces a requested static gain reduction.
    [[nodiscard]] float controlVoltageForReductionDb(float reductionDb) const noexcept;

    // Current static gain reduction implied by Bias and the control voltage.
    [[nodiscard]] float gainReductionDb() const noexcept;

    [[nodiscard]] const KorenCurve& curve() const noexcept { return curve_; }

private:
    void rebuild() noexcept;

    static constexpr float kBiasVoltsPerStep = 1.0f;
    static constexpr float kBalanceVolts = 4.0f;
    static constexpr float kDriveVoltsPerUnit = 8.0f;
    static constexpr float kNominalBias = 5.0f;
    static constexpr float kMaxControlVolts = 40.0f;

    KorenCurve curve_{};
    EngineParams params_{};
    float sampleRate_ = 48000.0f;
    float biasGridVolts_ = -kNominalBias * kBiasVoltsPerStep;
    float makeup_ = 1.0f;
    float driveScale_ = 1.0f;
    float controlVoltage_ = 0.0f;
    int builtSeed_ = 0;
    bool built_ = false;
};

} // namespace mesh_dsp
