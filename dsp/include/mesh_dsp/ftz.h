#pragma once

#include <xmmintrin.h>

namespace mesh_dsp {

// Denormals make the feedback core and biquads fall off a CPU cliff, so the
// plugin enables FTZ (flush-to-zero) and DAZ (denormals-are-zero) once at
// audio-callback entry. Both live in the thread-local MXCSR register.
void enableFlushToZero() noexcept;

// True when FTZ and DAZ are both set for the calling thread.
[[nodiscard]] bool flushToZeroEnabled() noexcept;

// RAII guard that enables FTZ/DAZ and restores the caller's previous MXCSR
// state on destruction. Hosts do not expect plugins to leave FPU state
// modified, so audio entry points should use this rather than the raw toggle.
class ScopedFlushToZero {
public:
    ScopedFlushToZero() noexcept;
    ~ScopedFlushToZero() noexcept;

    ScopedFlushToZero(const ScopedFlushToZero&) = delete;
    ScopedFlushToZero& operator=(const ScopedFlushToZero&) = delete;
    ScopedFlushToZero(ScopedFlushToZero&&) = delete;
    ScopedFlushToZero& operator=(ScopedFlushToZero&&) = delete;

private:
    unsigned int savedMxcsr_ = 0;
};

} // namespace mesh_dsp
