#pragma once

#include <cmath>
#include <limits>

namespace mesh_dsp {

// Smallest positive normal float (1.17549435e-38). Anything strictly smaller in
// magnitude is subnormal and is flushed to zero before it can poison a filter.
inline constexpr float kSmallestNormal = std::numeric_limits<float>::min();

// Replaces NaN and +/-Inf with 0 and flushes subnormals to +0, leaving every
// finite normal-range value (including signed zero) bit-exact. Silent input of
// -0.0 stays -0.0 so passthrough parity holds sample for sample.
[[nodiscard]] inline float sanitizeSample(float value) noexcept {
    if (value == 0.0f) {
        return value; // preserves the sign of zero
    }
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    if (std::fabs(value) < kSmallestNormal) {
        return 0.0f;
    }
    return value;
}

// True when the sample is finite and normal (not subnormal).
[[nodiscard]] inline bool isSanitary(float value) noexcept {
    return std::isfinite(value) && (value == 0.0f || std::fabs(value) >= kSmallestNormal);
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
