#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace mesh_dsp {

// Smallest positive normal float (bit pattern 0x00800000).
inline constexpr float kSmallestNormal = 1.1754943508222875e-38f;

namespace detail {

// Bit-level classification. Float comparisons are unusable here: with DAZ
// enabled the FPU treats a subnormal as equal to zero, so `x == 0.0f` and
// `fabs(x) < kSmallestNormal` both lie about a subnormal input.
struct FloatBits {
    std::uint32_t magnitude = 0;
    bool negative = false;
};

[[nodiscard]] inline FloatBits inspect(float value) noexcept {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return FloatBits{bits & 0x7FFFFFFFu, (bits & 0x80000000u) != 0u};
}

inline constexpr std::uint32_t kSmallestNormalBits = 0x00800000u;
inline constexpr std::uint32_t kInfinityBits = 0x7F800000u;

} // namespace detail

// Replaces NaN and +/-Inf with 0 and flushes subnormals to signed zero,
// leaving every finite normal-range value bit-exact. Works identically whether
// or not FTZ/DAZ is enabled on the calling thread.
[[nodiscard]] inline float sanitizeSample(float value) noexcept {
    const detail::FloatBits bits = detail::inspect(value);
    if (bits.magnitude > detail::kInfinityBits) {
        return 0.0f; // NaN
    }
    if (bits.magnitude == detail::kInfinityBits) {
        return 0.0f; // +/-Inf
    }
    if (bits.magnitude < detail::kSmallestNormalBits) {
        return bits.negative ? -0.0f : 0.0f; // signed zero or subnormal
    }
    return value;
}

// True when the sample is finite and normal (not subnormal).
[[nodiscard]] inline bool isSanitary(float value) noexcept {
    const detail::FloatBits bits = detail::inspect(value);
    return (bits.magnitude == 0u) || ((bits.magnitude >= detail::kSmallestNormalBits) &&
                                      (bits.magnitude < detail::kInfinityBits));
}

// Sanitizes a contiguous buffer in place.
inline void sanitizeBuffer(float* samples, int numSamples) noexcept {
    if (samples == nullptr) {
        return;
    }
    for (int i = 0; i < numSamples; ++i) {
        samples[i] = sanitizeSample(samples[i]);
    }
}

} // namespace mesh_dsp
