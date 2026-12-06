#pragma once

#include <array>
#include <cstdint>

namespace mesh_dsp {

// Parameters of a Koren-style remote-cutoff triode characteristic.
//
// This is the Koren soft-knee form: a power law e^Ex / Kg1 multiplied by a
// gradual turn-on (1 - exp(-e / Kvb)). e = max(vg + cutoffVolts, 0), so the
// stage reaches cutoff at vg = -cutoffVolts. No plate-voltage term is included
// yet; transformer/output saturation is ticket 05.
struct TubeParams {
    float cutoffVolts = 16.0f; // grid volts below zero that reach cutoff (-V0)
    float exponent = 1.3f;     // Ex
    float kneeVolts = 8.0f;    // Kvb
    float scale = 43.6f;       // Kg1
};

// Deterministic per-unit tolerance perturbation. seed 0 returns the ideal
// parameters unchanged.
[[nodiscard]] TubeParams seededParams(std::int32_t seed) noexcept;

// Precomputed plate-current curve with cubic Hermite interpolation. Built once
// in prepare(); evaluation on the audio thread uses no transcendental calls.
class KorenCurve {
public:
    static constexpr int kTableSize = 8193;
    static constexpr float kGridMinVolts = -30.0f;
    static constexpr float kGridMaxVolts = 16.0f;

    void build(const TubeParams& params) noexcept;

    // Plate current and transconductance at a grid voltage. Out-of-range grid
    // voltages clamp to the table ends.
    [[nodiscard]] float current(float gridVolts) const noexcept;
    [[nodiscard]] float slope(float gridVolts) const noexcept;

    [[nodiscard]] const TubeParams& params() const noexcept { return params_; }

    // Analytic evaluation, used only while building the table and by tests.
    [[nodiscard]] static float analyticCurrent(float gridVolts, const TubeParams& params) noexcept;
    [[nodiscard]] static float analyticSlope(float gridVolts, const TubeParams& params) noexcept;

private:
    [[nodiscard]] float indexOf(float gridVolts) const noexcept;

    TubeParams params_{};
    float stepVolts_ = 1.0f;
    std::array<float, kTableSize> current_{};
    std::array<float, kTableSize> slope_{};
};

} // namespace mesh_dsp
