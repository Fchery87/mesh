#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#define MESH_KOREN_SSE2 1
#else
#define MESH_KOREN_SSE2 0
#endif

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

#if MESH_KOREN_SSE2
    // Evaluates 4 finite grid voltages simultaneously with SSE2 cubic Hermite
    // using contiguous interleaved {c, h*s} nodes (one cache line per lookup,
    // zero stack store-forwarding stalls).
    [[nodiscard]] __m128 current4(__m128 gridVolts) const noexcept {
        const __m128 minGrid = _mm_set1_ps(kGridMinVolts);
        const __m128 invStep = _mm_set1_ps(invStepVolts_);
        const __m128 zero = _mm_setzero_ps();
        const __m128 maxPos = _mm_set1_ps(static_cast<float>(kTableSize - 1));
        const __m128 pos = _mm_min_ps(
            _mm_max_ps(_mm_mul_ps(_mm_sub_ps(gridVolts, minGrid), invStep), zero), maxPos);
        const __m128i idxVec = _mm_cvttps_epi32(pos);
        const int maxIdx = kTableSize - 2;
        const int r0 = _mm_cvtsi128_si32(idxVec);
        const int r1 = _mm_cvtsi128_si32(_mm_srli_si128(idxVec, 4));
        const int r2 = _mm_cvtsi128_si32(_mm_srli_si128(idxVec, 8));
        const int r3 = _mm_cvtsi128_si32(_mm_srli_si128(idxVec, 12));
        const int i0 = (r0 > maxIdx) ? maxIdx : r0;
        const int i1 = (r1 > maxIdx) ? maxIdx : r1;
        const int i2 = (r2 > maxIdx) ? maxIdx : r2;
        const int i3 = (r3 > maxIdx) ? maxIdx : r3;

        const __m128 idxF = _mm_cvtepi32_ps(_mm_set_epi32(i3, i2, i1, i0));
        const __m128 t = _mm_sub_ps(pos, idxF);
        const __m128 t2 = _mm_mul_ps(t, t);
        const __m128 t3 = _mm_mul_ps(t2, t);
        const __m128 one = _mm_set1_ps(1.0f);
        const __m128 two = _mm_set1_ps(2.0f);
        const __m128 three = _mm_set1_ps(3.0f);

        const __m128 h00 = _mm_add_ps(_mm_sub_ps(_mm_mul_ps(two, t3), _mm_mul_ps(three, t2)), one);
        const __m128 h10 = _mm_add_ps(_mm_sub_ps(t3, _mm_mul_ps(two, t2)), t);
        const __m128 h01 = _mm_sub_ps(_mm_mul_ps(three, t2), _mm_mul_ps(two, t3));
        const __m128 h11 = _mm_sub_ps(t3, t2);

        // Load {c0, hs0, c1, hs1} for each of the 4 lanes and transpose 4x4.
        __m128 v0 = _mm_loadu_ps(&interleaved_[static_cast<std::size_t>(i0) * 2u]);
        __m128 v1 = _mm_loadu_ps(&interleaved_[static_cast<std::size_t>(i1) * 2u]);
        __m128 v2 = _mm_loadu_ps(&interleaved_[static_cast<std::size_t>(i2) * 2u]);
        __m128 v3 = _mm_loadu_ps(&interleaved_[static_cast<std::size_t>(i3) * 2u]);
        _MM_TRANSPOSE4_PS(v0, v1, v2, v3);
        // After transpose: v0 = c0, v1 = hs0, v2 = c1, v3 = hs1.
        const __m128 part0 = _mm_add_ps(_mm_mul_ps(h00, v0), _mm_mul_ps(h10, v1));
        const __m128 part1 = _mm_add_ps(_mm_mul_ps(h01, v2), _mm_mul_ps(h11, v3));
        return _mm_add_ps(part0, part1);
    }
#endif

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
    // Interleaved [current[i], stepVolts * slope[i]] for single-load SSE2 Hermite.
    std::array<float, kTableSize * 2> interleaved_{};
};

} // namespace mesh_dsp
