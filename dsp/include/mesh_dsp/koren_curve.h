#pragma once

#include <algorithm>
#include <array>
#include <cmath>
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
//
// current(), slope() and indexOf() are defined inline in this header so the
// per-sample gain-cell loop can inline them; keeping them in the .cpp cost
// enough in a cross-translation-unit call to miss the 1% CPU budget.
class KorenCurve {
public:
    static constexpr int kTableSize = 1025;
    static constexpr float kGridMinVolts = -30.0f;
    static constexpr float kGridMaxVolts = 16.0f;

    void build(const TubeParams& params) noexcept;

    // Plate current and transconductance at a grid voltage. Out-of-range grid
    // voltages clamp to the table ends.
    [[nodiscard]] float current(float gridVolts) const noexcept {
        if (std::isnan(gridVolts)) {
            return 0.0f;
        }
        const float position = indexOf(gridVolts);
        const int index = std::min(static_cast<int>(position), kTableSize - 2);
        const float t = position - static_cast<float>(index);
        const std::size_t i0 = static_cast<std::size_t>(index);
        const float h = stepVolts_;
        // Cubic Hermite basis.
        const float t2 = t * t;
        const float t3 = t2 * t;
        const float h00 = (2.0f * t3) - (3.0f * t2) + 1.0f;
        const float h10 = t3 - (2.0f * t2) + t;
        const float h01 = (-2.0f * t3) + (3.0f * t2);
        const float h11 = t3 - t2;

        return (h00 * current_[i0]) + (h10 * h * slope_[i0]) + (h01 * current_[i0 + 1]) +
               (h11 * h * slope_[i0 + 1]);
    }

    [[nodiscard]] float slope(float gridVolts) const noexcept {
        if (std::isnan(gridVolts)) {
            return 0.0f;
        }
        const float position = indexOf(gridVolts);
        const int index = std::min(static_cast<int>(position), kTableSize - 2);
        const float t = position - static_cast<float>(index);
        const std::size_t i0 = static_cast<std::size_t>(index);
        // Hermite derivative for dI/dVg.
        const float t2 = t * t;
        const float h00 = (6.0f * t2) - (6.0f * t);
        const float h10 = (3.0f * t2) - (4.0f * t) + 1.0f;
        const float h01 = (-6.0f * t2) + (6.0f * t);
        const float h11 = (3.0f * t2) - (2.0f * t);
        return ((h00 * current_[i0]) + (h01 * current_[i0 + 1])) * invStepVolts_ +
               (h10 * slope_[i0]) + (h11 * slope_[i0 + 1]);
    }

    [[nodiscard]] const TubeParams& params() const noexcept { return params_; }

    // Analytic evaluation, used only while building the table and by tests.
    [[nodiscard]] static float analyticCurrent(float gridVolts, const TubeParams& params) noexcept;
    [[nodiscard]] static float analyticSlope(float gridVolts, const TubeParams& params) noexcept;

private:
    [[nodiscard]] float indexOf(float gridVolts) const noexcept {
        if (std::isnan(gridVolts)) {
            return 0.0f;
        }
        // +/-Inf clamps to the table ends via std::clamp.
        const float position = (gridVolts - kGridMinVolts) * invStepVolts_;
        return std::clamp(position, 0.0f, static_cast<float>(kTableSize - 1));
    }

    TubeParams params_{};
    float stepVolts_ = 1.0f;
    float invStepVolts_ = 1.0f;
    std::array<float, kTableSize> current_{};
    std::array<float, kTableSize> slope_{};
};

} // namespace mesh_dsp
