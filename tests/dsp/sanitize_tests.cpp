#include <cmath>
#include <limits>

#include <doctest/doctest.h>

#include "mesh_dsp/sanitize.h"

TEST_CASE("sanitizeSample maps non-finite input to zero") {
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInf = std::numeric_limits<float>::infinity();

    REQUIRE(mesh_dsp::sanitizeSample(kNan) == 0.0f);
    REQUIRE(mesh_dsp::sanitizeSample(kInf) == 0.0f);
    REQUIRE(mesh_dsp::sanitizeSample(-kInf) == 0.0f);
}

TEST_CASE("sanitizeSample flushes subnormals") {
    REQUIRE(mesh_dsp::sanitizeSample(1.0e-40f) == 0.0f);
    REQUIRE(mesh_dsp::sanitizeSample(-1.0e-40f) == 0.0f);
    REQUIRE(mesh_dsp::sanitizeSample(std::numeric_limits<float>::denorm_min()) == 0.0f);
}

TEST_CASE("sanitizeSample leaves normal values and signed zero bit-exact") {
    const float values[] = {
        0.0f,    -0.0f,    0.5f,   -0.5f, 1.0f, -1.0f, std::numeric_limits<float>::min(),
        1000.0f, -1.0e30f, 1.0e30f};
    for (const float value : values) {
        const float result = mesh_dsp::sanitizeSample(value);
        REQUIRE(std::signbit(result) == std::signbit(value));
        REQUIRE(result == value);
    }
}

TEST_CASE("isSanitary agrees with sanitizeSample") {
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInf = std::numeric_limits<float>::infinity();

    REQUIRE(mesh_dsp::isSanitary(0.0f));
    REQUIRE(mesh_dsp::isSanitary(-0.0f));
    REQUIRE(mesh_dsp::isSanitary(0.25f));
    REQUIRE_FALSE(mesh_dsp::isSanitary(kNan));
    REQUIRE_FALSE(mesh_dsp::isSanitary(kInf));
    REQUIRE_FALSE(mesh_dsp::isSanitary(1.0e-40f));
}

TEST_CASE("sanitizeBuffer handles an empty buffer and null pointer") {
    mesh_dsp::sanitizeBuffer(nullptr, 8);

    float samples[3] = {std::numeric_limits<float>::infinity(), 0.25f, 1.0e-42f};
    mesh_dsp::sanitizeBuffer(samples, 3);
    REQUIRE(samples[0] == 0.0f);
    REQUIRE(samples[1] == 0.25f);
    REQUIRE(samples[2] == 0.0f);

    mesh_dsp::sanitizeBuffer(samples, 0);
    REQUIRE(samples[1] == 0.25f);
}
