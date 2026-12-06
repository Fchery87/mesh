#include "mesh_dsp/ftz.h"

#include <pmmintrin.h>

namespace mesh_dsp {
namespace {

// MXCSR control bits: bit 15 = FTZ, bit 6 = DAZ.
constexpr unsigned int kFlushToZeroBit = 0x8000u;
constexpr unsigned int kDenormalsAreZeroBit = 0x0040u;
constexpr unsigned int kDenormalControlBits = kFlushToZeroBit | kDenormalsAreZeroBit;

} // namespace

void enableFlushToZero() noexcept {
    _mm_setcsr(_mm_getcsr() | kDenormalControlBits);
}

bool flushToZeroEnabled() noexcept {
    const unsigned int mxcsr = _mm_getcsr();
    return (mxcsr & kDenormalControlBits) == kDenormalControlBits;
}

ScopedFlushToZero::ScopedFlushToZero() noexcept {
    savedMxcsr_ = _mm_getcsr();
    _mm_setcsr(savedMxcsr_ | kDenormalControlBits);
}

ScopedFlushToZero::~ScopedFlushToZero() noexcept {
    _mm_setcsr(savedMxcsr_);
}

} // namespace mesh_dsp
