#include <xmmintrin.h>

#include <doctest/doctest.h>

#include "mesh_dsp/ftz.h"

namespace {

constexpr unsigned int kFtzBit = 0x8000u;
constexpr unsigned int kDazBit = 0x0040u;

// Restores the MXCSR the test found on entry, so tests never leak FPU state.
class MxcsrGuard {
public:
    MxcsrGuard() : saved_(_mm_getcsr()) {}
    ~MxcsrGuard() { _mm_setcsr(saved_); }
    MxcsrGuard(const MxcsrGuard&) = delete;
    MxcsrGuard& operator=(const MxcsrGuard&) = delete;

private:
    unsigned int saved_;
};

} // namespace

TEST_CASE("enableFlushToZero sets both FTZ and DAZ") {
    MxcsrGuard guard;
    mesh_dsp::enableFlushToZero();
    REQUIRE(mesh_dsp::flushToZeroEnabled());
    REQUIRE((_mm_getcsr() & kFtzBit) != 0u);
    REQUIRE((_mm_getcsr() & kDazBit) != 0u);
}

TEST_CASE("ScopedFlushToZero enables FTZ and restores the caller's state") {
    const bool wasEnabled = mesh_dsp::flushToZeroEnabled();
    {
        mesh_dsp::ScopedFlushToZero guard;
        REQUIRE(mesh_dsp::flushToZeroEnabled());
    }
    REQUIRE(mesh_dsp::flushToZeroEnabled() == wasEnabled);
}

TEST_CASE("FTZ flushes subnormal results that the default MXCSR keeps") {
    MxcsrGuard guard;

    // 1e-22 squared is 1e-44: larger than the smallest subnormal (~1.4e-45)
    // but far below the smallest normal float (~1.18e-38). The operands are
    // normal, so only FTZ (not DAZ) can zero the result.
    volatile float tiny = 1.0e-22f;

    _mm_setcsr(_mm_getcsr() & ~(kFtzBit | kDazBit));
    volatile float withoutFtz = tiny * tiny;
    REQUIRE(withoutFtz != 0.0f);

    mesh_dsp::enableFlushToZero();
    volatile float withFtz = tiny * tiny;
    REQUIRE(withFtz == 0.0f);
}
