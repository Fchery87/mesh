#include "mesh_dsp/koren_curve.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {

// SplitMix32: tiny deterministic PRNG for repeatable unit-tolerance offsets.
class SplitMix32 {
public:
    explicit SplitMix32(std::uint32_t seed) : state_(seed) {}

    std::uint32_t next() {
        state_ += 0x9E3779B9u;
        std::uint32_t z = state_;
        z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13)) * 0xC2B2AE35u;
        return z ^ (z >> 16);
    }

    // Uniform in [-1, 1).
    float nextBipolar() { return (static_cast<float>(next() >> 8) / 8388608.0f) - 1.0f; }

private:
    std::uint32_t state_;
};

constexpr float kToleranceCutoffVolts = 0.03f;
constexpr float kToleranceExponent = 0.001f;
constexpr float kToleranceKneeVolts = 0.09f;
constexpr float kToleranceScale = 0.003f;

} // namespace

TubeParams seededParams(std::int32_t seed) noexcept {
    TubeParams params{};
    if (seed == 0) {
        return params;
    }

    SplitMix32 rng(static_cast<std::uint32_t>(seed) * 2654435761u + 0x9E3779B9u);
    params.cutoffVolts += kToleranceCutoffVolts * rng.nextBipolar();
    params.exponent += kToleranceExponent * rng.nextBipolar();
    params.kneeVolts += kToleranceKneeVolts * rng.nextBipolar();
    params.scale *= 1.0f + (kToleranceScale * rng.nextBipolar());
    params.kneeVolts = std::max(params.kneeVolts, 1.0f);
    params.scale = std::max(params.scale, 1.0f);
    return params;
}

float KorenCurve::analyticCurrent(float gridVolts, const TubeParams& params) noexcept {
    const float e = gridVolts + params.cutoffVolts;
    if (e <= 0.0f) {
        return 0.0f;
    }
    const float powered = std::pow(e, params.exponent) / params.scale;
    return powered * (1.0f - std::exp(-e / params.kneeVolts));
}

float KorenCurve::analyticSlope(float gridVolts, const TubeParams& params) noexcept {
    const float e = gridVolts + params.cutoffVolts;
    if (e <= 0.0f) {
        return 0.0f;
    }
    const float soft = 1.0f - std::exp(-e / params.kneeVolts);
    const float dPower = params.exponent * std::pow(e, params.exponent - 1.0f) / params.scale;
    const float dSoft = std::pow(e, params.exponent) / params.scale *
                        std::exp(-e / params.kneeVolts) / params.kneeVolts;
    return (dPower * soft) + dSoft;
}

void KorenCurve::build(const TubeParams& params) noexcept {
    params_ = params;
    stepVolts_ = (kGridMaxVolts - kGridMinVolts) / static_cast<float>(kTableSize - 1);
    invStepVolts_ = 1.0f / stepVolts_;

    for (int index = 0; index < kTableSize; ++index) {
        const float gridVolts = kGridMinVolts + (static_cast<float>(index) * stepVolts_);
        const float c = analyticCurrent(gridVolts, params_);
        const float s = analyticSlope(gridVolts, params_);
        current_[static_cast<std::size_t>(index)] = c;
        slope_[static_cast<std::size_t>(index)] = s;
        interleaved_[static_cast<std::size_t>(index) * 2u] = c;
        interleaved_[(static_cast<std::size_t>(index) * 2u) + 1u] = stepVolts_ * s;
    }
}

} // namespace mesh_dsp
