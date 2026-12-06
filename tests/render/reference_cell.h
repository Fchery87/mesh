#pragma once

#include "mesh_dsp/igain_cell.h"

namespace mesh_render {

// Deterministic gain cell used ONLY to validate the analysis rig's step
// measurement end to end (mesh_render --test-cell rc1). It is not part of the
// DSP core and applies no coloration.
//
// Profile: 10 dB steady reduction, 10-90% attack in 0.2 ms, 63.2% release
// recovery in 0.3 s - the RC1 row of the Time Constant Target Table.
class ReferenceGainCell final : public mesh_dsp::IGainCell {
public:
    void prepare(double runRate, int maxBlockSize) override;
    void reset() noexcept override;
    void process(mesh_dsp::GainCellBlock& block) noexcept override;

private:
    static constexpr double kSteadyReductionDb = 10.0;
    static constexpr double kAttackMs = 0.2;
    static constexpr double kReleaseMs = 300.0;
    static constexpr double kDetectorReleaseMs = 0.1;
    static constexpr double kThresholdDbfs = -20.0;
    static constexpr double kLn9 = 2.1972245773362196;

    double attackCoefficient_ = 0.0;
    double releaseCoefficient_ = 0.0;
    double detectorCoefficient_ = 0.0;
    double thresholdLinear_ = 0.0;
    double envelope_ = 0.0;
    double reductionDb_ = 0.0;
};

} // namespace mesh_render
