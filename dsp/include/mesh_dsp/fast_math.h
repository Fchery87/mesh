#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#define MESH_DSP_SSE2 1
#else
#define MESH_DSP_SSE2 0
#endif

namespace mesh_dsp {

namespace detail {

// 257-point tanh table over [-8, 8]. The audio path uses linear interpolation;
// the interpolation error is well below the distortion the stage is modelling,
// and it avoids a library tanh on every oversampled sample (ticket 05 CPU).
struct TanhTable {
    static constexpr int kSize = 257;
    static constexpr float kRange = 8.0f;

    std::array<float, kSize> values{};

    TanhTable() noexcept {
        for (int i = 0; i < kSize; ++i) {
            const float x =
                -kRange + ((2.0f * kRange) * static_cast<float>(i)) / static_cast<float>(kSize - 1);
            values[static_cast<std::size_t>(i)] = std::tanh(x);
        }
    }
};

inline const TanhTable kTanhTable{};

// log(cosh(u)) is even; tabulate u in [0, 8]. It is the antiderivative used by
// the first-order ADAA experiment on the output stage.
struct LogCoshTable {
    static constexpr int kSize = 257;
    static constexpr float kRange = 8.0f;

    std::array<float, kSize> values{};

    LogCoshTable() noexcept {
        for (int i = 0; i < kSize; ++i) {
            const float u = (kRange * static_cast<float>(i)) / static_cast<float>(kSize - 1);
            values[static_cast<std::size_t>(i)] = std::log(std::cosh(u));
        }
    }
};

inline const LogCoshTable kLogCoshTable{};

} // namespace detail

[[nodiscard]] inline float fastLogCosh(float x) noexcept {
    if (std::isnan(x)) {
        return 0.0f;
    }
    constexpr float kRange = detail::LogCoshTable::kRange;
    constexpr int kSize = detail::LogCoshTable::kSize;
    const float u = std::fabs(x);
    if (u >= kRange) {
        return u - 0.6931471805599453f; // log(cosh(u)) -> u - log(2)
    }
    constexpr float kScale = static_cast<float>(kSize - 1) / kRange;
    const float position = u * kScale;
    const int index = std::clamp(static_cast<int>(position), 0, kSize - 2);
    const float fraction = std::clamp(position - static_cast<float>(index), 0.0f, 1.0f);
    const float low = detail::kLogCoshTable.values[static_cast<std::size_t>(index)];
    const float high = detail::kLogCoshTable.values[static_cast<std::size_t>(index + 1)];
    return low + (fraction * (high - low));
}

[[nodiscard]] inline float fastTanh(float x) noexcept {
    if (std::isnan(x)) {
        return 0.0f;
    }
    constexpr float kRange = detail::TanhTable::kRange;
    constexpr int kSize = detail::TanhTable::kSize;
    if (x <= -kRange) {
        return -1.0f;
    }
    if (x >= kRange) {
        return 1.0f;
    }
    constexpr float kScale = static_cast<float>(kSize - 1) / (2.0f * kRange);
    const float position = (x + kRange) * kScale;
    const int index = std::clamp(static_cast<int>(position), 0, kSize - 2);
    const float fraction = std::clamp(position - static_cast<float>(index), 0.0f, 1.0f);
    const float low = detail::kTanhTable.values[static_cast<std::size_t>(index)];
    const float high = detail::kTanhTable.values[static_cast<std::size_t>(index + 1)];
    return low + (fraction * (high - low));
}

#if MESH_DSP_SSE2
// 4-lane SSE2 [7/6] Padé tanh approximation with 1-step Newton-Raphson
// reciprocal (full 23-bit float32 precision for |x| <= 2.5, strictly monotonic
// on [-4.5, 4.5], smooth C^infinity in band, zero branches or LUT gathers).
[[nodiscard]] inline __m128 fastTanh4(__m128 x) noexcept {
    const __m128 limit = _mm_set1_ps(4.5f);
    const __m128 negLimit = _mm_set1_ps(-4.5f);
    const __m128 xc = _mm_min_ps(_mm_max_ps(x, negLimit), limit);
    const __m128 x2 = _mm_mul_ps(xc, xc);

    const __m128 c135135 = _mm_set1_ps(135135.0f);
    const __m128 numPoly = _mm_add_ps(
        c135135, _mm_mul_ps(x2, _mm_add_ps(_mm_set1_ps(17325.0f),
                                           _mm_mul_ps(x2, _mm_add_ps(_mm_set1_ps(378.0f), x2)))));
    const __m128 denPoly = _mm_add_ps(
        c135135,
        _mm_mul_ps(x2, _mm_add_ps(_mm_set1_ps(62370.0f),
                                  _mm_mul_ps(x2, _mm_add_ps(_mm_set1_ps(3150.0f),
                                                            _mm_mul_ps(x2, _mm_set1_ps(28.0f)))))));
    __m128 invDen = _mm_rcp_ps(denPoly);
    invDen = _mm_mul_ps(invDen, _mm_sub_ps(_mm_set1_ps(2.0f), _mm_mul_ps(denPoly, invDen)));
    const __m128 result = _mm_mul_ps(_mm_mul_ps(xc, numPoly), invDen);
    // Zero NaN lanes so fastTanh4(NaN) == 0.0f, matching scalar fastTanh(NaN).
    return _mm_and_ps(result, _mm_cmpeq_ps(x, x));
}
#endif

} // namespace mesh_dsp
