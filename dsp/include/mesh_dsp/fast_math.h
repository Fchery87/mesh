#pragma once

#include <array>
#include <cmath>
#include <cstddef>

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
    constexpr float kRange = detail::LogCoshTable::kRange;
    constexpr int kSize = detail::LogCoshTable::kSize;
    const float u = std::fabs(x);
    if (u >= kRange) {
        return u - 0.6931471805599453f; // log(cosh(u)) -> u - log(2)
    }
    constexpr float kScale = static_cast<float>(kSize - 1) / kRange;
    const float position = u * kScale;
    const int index = static_cast<int>(position);
    const float fraction = position - static_cast<float>(index);
    const float low = detail::kLogCoshTable.values[static_cast<std::size_t>(index)];
    const float high = detail::kLogCoshTable.values[static_cast<std::size_t>(index + 1)];
    return low + (fraction * (high - low));
}

[[nodiscard]] inline float fastTanh(float x) noexcept {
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
    const int index = static_cast<int>(position);
    const float fraction = position - static_cast<float>(index);
    const float low = detail::kTanhTable.values[static_cast<std::size_t>(index)];
    const float high = detail::kTanhTable.values[static_cast<std::size_t>(index + 1)];
    return low + (fraction * (high - low));
}

} // namespace mesh_dsp
