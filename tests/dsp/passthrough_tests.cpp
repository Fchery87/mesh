#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/ftz.h"
#include "mesh_dsp/mesh_engine.h"

namespace {

// Deterministic xorshift32 so "random" parity vectors are reproducible.
class XorShift32 {
public:
    explicit XorShift32(std::uint32_t seed) : state_(seed == 0u ? 0x9E3779B9u : seed) {}

    std::uint32_t nextUint() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }

    // Uniform in [-1, 1).
    float nextFloat() {
        const float unit = static_cast<float>(nextUint() >> 8) * (1.0f / 8388608.0f);
        return (unit * 2.0f) - 1.0f;
    }

private:
    std::uint32_t state_;
};

// The passthrough tests assert exact base-rate behavior; the engine's spec
// default is 2x oversampling, so select Off explicitly.
mesh_dsp::EngineParams baseRateParams() {
    mesh_dsp::EngineParams params;
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::Off;
    params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;
    params.global.thdColor = 0.0f; // bypass the analog tone chain for the seam test
    return params;
}

// Test-only gain cell proving the IGainCell seam is usable end to end.
class FixedGainCell final : public mesh_dsp::IGainCell {
public:
    void prepare(double runRate, int maxBlockSize) override {
        ++prepareCalls;
        preparedRate = runRate;
        preparedBlockSize = maxBlockSize;
    }

    void reset() noexcept override { ++resetCalls; }

    void process(mesh_dsp::GainCellBlock& block) noexcept override {
        ++processCalls;
        lastFrames = block.numSamples;
        lastLink = block.detectorLink;
        sawFlushToZero = mesh_dsp::flushToZeroEnabled();
        samplesProcessed += block.numSamples;
        for (int channel = 0; channel < 2; ++channel) {
            float* samples = block.audio[channel];
            if (samples == nullptr) {
                continue;
            }
            for (int i = 0; i < block.numSamples; ++i) {
                samples[i] *= 0.5f;
            }
            block.gainReductionDb[channel] = 6.0205999f;
        }
    }

    int prepareCalls = 0;
    int resetCalls = 0;
    int processCalls = 0;
    int samplesProcessed = 0;
    int lastFrames = 0;
    int preparedBlockSize = 0;
    double preparedRate = 0.0;
    float lastLink = 0.0f;
    bool sawFlushToZero = false;
};

} // namespace

TEST_CASE("MeshEngine passes normal-range stereo audio through bit-exactly") {
    mesh_dsp::MeshEngine engine;
    engine.prepare(48000.0, 512);
    engine.setParams(baseRateParams());
    REQUIRE(engine.isPrepared());

    constexpr int kFrames = 512;
    std::vector<float> left(kFrames);
    std::vector<float> right(kFrames);
    XorShift32 rng(0xC0FFEEu);
    for (int i = 0; i < kFrames; ++i) {
        left[i] = rng.nextFloat();
        right[i] = rng.nextFloat() * 0.25f;
    }
    const std::vector<float> expectedLeft = left;
    const std::vector<float> expectedRight = right;

    float* channels[2] = {left.data(), right.data()};
    engine.process(channels, 2, kFrames);

    for (int i = 0; i < kFrames; ++i) {
        REQUIRE(left[i] == expectedLeft[static_cast<std::size_t>(i)]);
        REQUIRE(right[i] == expectedRight[static_cast<std::size_t>(i)]);
    }
}

TEST_CASE("MeshEngine passes mono audio through bit-exactly") {
    mesh_dsp::MeshEngine engine;
    engine.prepare(44100.0, 64);
    engine.setParams(baseRateParams());

    std::vector<float> mono(64);
    for (int i = 0; i < 64; ++i) {
        mono[i] = 0.001f * static_cast<float>(i) - 0.03f;
    }
    const std::vector<float> expected = mono;

    float* channels[1] = {mono.data()};
    engine.process(channels, 1, 64);

    for (int i = 0; i < 64; ++i) {
        REQUIRE(mono[i] == expected[static_cast<std::size_t>(i)]);
    }
}

TEST_CASE("MeshEngine ignores null buffers and non-positive block sizes") {
    mesh_dsp::MeshEngine engine;
    engine.prepare(48000.0, 32);
    engine.setParams(baseRateParams());

    std::vector<float> left(32, 0.5f);
    std::vector<float> right(32, -0.5f);
    float* channels[2] = {left.data(), right.data()};

    engine.process(nullptr, 2, 32);
    engine.process(channels, 0, 32);
    engine.process(channels, 2, 0);
    engine.process(channels, 2, -8);

    // A null channel pointer must be skipped, not dereferenced.
    float* withNull[2] = {left.data(), nullptr};
    engine.process(withNull, 2, 32);

    REQUIRE(left[0] == 0.5f);
    REQUIRE(right[0] == -0.5f);
}

TEST_CASE("MeshEngine invokes an installed gain cell through the seam") {
    mesh_dsp::MeshEngine engine;
    engine.prepare(96000.0, 128);
    engine.setParams(baseRateParams());

    FixedGainCell cell;
    engine.setGainCell(&cell);
    CHECK(cell.prepareCalls == 1);
    CHECK(cell.resetCalls == 1);
    // The cell is prepared with the rate it is actually called at: today the
    // base rate, because the oversampler lands in ticket 03.
    CHECK(cell.preparedRate == doctest::Approx(96000.0));
    CHECK(cell.preparedBlockSize == 128);

    std::vector<float> left(128, 1.0f);
    std::vector<float> right(128, 0.25f);
    float* channels[2] = {left.data(), right.data()};
    engine.process(channels, 2, 128);

    CHECK(cell.processCalls == 1);
    CHECK(cell.lastFrames == 128);
    CHECK(cell.sawFlushToZero);
    CHECK(left[0] == doctest::Approx(0.5f));
    CHECK(right[0] == doctest::Approx(0.125f));

    // Mono is presented as dual-mono to the stereo-pair cell.
    std::vector<float> mono(128, 1.0f);
    float* monoChannels[1] = {mono.data()};
    engine.process(monoChannels, 1, 128);
    CHECK(cell.processCalls == 2);
    CHECK(cell.lastFrames == 128);
    CHECK(mono[0] == doctest::Approx(0.5f));

    engine.setGainCell(nullptr);
    std::vector<float> passthrough(128, 0.75f);
    float* passthroughChannels[1] = {passthrough.data()};
    engine.process(passthroughChannels, 1, 128);
    CHECK(cell.processCalls == 2);
    CHECK(passthrough[0] == doctest::Approx(0.75f));

    // Detector link is forwarded from the engine parameters.
    mesh_dsp::EngineParams params = baseRateParams();
    params.global.detectorLink = 0.25f;
    engine.setParams(params);
    engine.setGainCell(&cell);
    engine.process(monoChannels, 1, 128);
    CHECK(cell.lastLink == doctest::Approx(0.25f));
}

TEST_CASE("MeshEngine sanitizes hostile input and always emits finite samples") {
    mesh_dsp::MeshEngine engine;
    engine.prepare(48000.0, 16);
    engine.setParams(baseRateParams());

    constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInf = std::numeric_limits<float>::infinity();
    constexpr float kSubnormal = 1.0e-40f;

    const float hostile[16] = {kNan,       kInf,  -kInf, kSubnormal, 1.0e30f,  -1.0e30f,
                               0.0f,       -0.0f, 0.5f,  -0.5f,      1.0e-30f, 3.0f,
                               kSubnormal, kNan,  2.0f,  0.25f};
    // 1e-30 is a normal float (min normal is ~1.18e-38), so it is preserved;
    // true subnormals such as 1e-40 are flushed.
    const float expected[16] = {0.0f, 0.0f,  0.0f,     0.0f, 1.0e30f, -1.0e30f, 0.0f, -0.0f,
                                0.5f, -0.5f, 1.0e-30f, 3.0f, 0.0f,    0.0f,     2.0f, 0.25f};

    std::vector<float> left(hostile, hostile + 16);
    std::vector<float> right(hostile, hostile + 16);
    float* channels[2] = {left.data(), right.data()};
    engine.process(channels, 2, 16);

    for (int i = 0; i < 16; ++i) {
        REQUIRE(left[static_cast<std::size_t>(i)] == expected[i]);
        REQUIRE(right[static_cast<std::size_t>(i)] == expected[i]);
        REQUIRE(std::isfinite(left[static_cast<std::size_t>(i)]));
    }
}

TEST_CASE("MeshEngine never hands the cell more frames than it was prepared for") {
    mesh_dsp::MeshEngine engine;
    engine.prepare(48000.0, 64);
    engine.setParams(baseRateParams());

    FixedGainCell cell;
    engine.setGainCell(&cell);

    constexpr int kFrames = 200;
    std::vector<float> left(kFrames, 1.0f);
    float* channels[1] = {left.data()};
    engine.process(channels, 1, kFrames);

    CHECK(cell.samplesProcessed == kFrames);
    CHECK(cell.lastFrames <= 64);
    CHECK(cell.processCalls >= 4);
    for (int i = 0; i < kFrames; ++i) {
        REQUIRE(left[static_cast<std::size_t>(i)] == doctest::Approx(0.5f));
    }
}

TEST_CASE("MeshEngine restores the caller's FPU state after processing") {
    mesh_dsp::MeshEngine engine;
    engine.prepare(48000.0, 32);
    engine.setParams(baseRateParams());

    const bool before = mesh_dsp::flushToZeroEnabled();
    std::vector<float> left(32, 0.5f);
    float* channels[1] = {left.data()};
    engine.process(channels, 1, 32);
    REQUIRE(mesh_dsp::flushToZeroEnabled() == before);
}

TEST_CASE("MeshEngine ignores a null first channel") {
    mesh_dsp::MeshEngine engine;
    engine.prepare(48000.0, 32);
    engine.setParams(baseRateParams());

    std::vector<float> right(32, 0.75f);
    float* channels[2] = {nullptr, right.data()};
    engine.process(channels, 2, 32);
    REQUIRE(right[0] == 0.75f);
}
