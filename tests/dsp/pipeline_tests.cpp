#include <cmath>
#include <vector>

#include <doctest/doctest.h>

#include "audio_buffer.h"
#include "mesh_dsp/mesh_engine.h"
#include "pipeline.h"

namespace {

// These tests exercise interleaving, not oversampling; select the exact
// base-rate path so the half-gain expectations stay sample-exact.
mesh_dsp::EngineParams baseRateParams() {
    mesh_dsp::EngineParams params;
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::Off;
    params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;
    params.global.thdColor = 0.0f; // bypass the analog tone chain for the seam test
    return params;
}

// Halves every sample through the planar cell API.
class HalfGainCell final : public mesh_dsp::IGainCell {
public:
    void prepare(double /*runRate*/, int /*maxBlockSize*/) override {}
    void reset() noexcept override {}

    void process(mesh_dsp::GainCellBlock& block) noexcept override {
        for (int channel = 0; channel < 2; ++channel) {
            float* samples = block.audio[channel];
            if (samples == nullptr) {
                continue;
            }
            for (int i = 0; i < block.numSamples; ++i) {
                samples[i] *= 0.5f;
            }
        }
    }
};

mesh_render::AudioBuffer makeStereoBuffer(int frames) {
    mesh_render::AudioBuffer audio;
    audio.sampleRate = 48000;
    audio.channels = 2;
    audio.interleaved.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
    for (int frame = 0; frame < frames; ++frame) {
        *audio.sample(frame, 0) = 1.0f;
        *audio.sample(frame, 1) = 0.25f;
    }
    return audio;
}

} // namespace

TEST_CASE("processInterleaved deinterleaves before calling the planar engine") {
    // Regression: passing interleaved memory straight to mesh_dsp::process made
    // channel 0 read [0..n) and channel 1 read [1..n+1) of the interleaved
    // stream, so a render mixed the two channels and dropped the block tail.
    constexpr int kFrames = 1000;
    mesh_render::AudioBuffer audio = makeStereoBuffer(kFrames);

    mesh_dsp::MeshEngine engine;
    engine.prepare(48000.0, 64);
    engine.setParams(baseRateParams());
    HalfGainCell cell;
    engine.setGainCell(&cell);

    mesh_render::processInterleaved(audio, engine, 64);

    for (int frame = 0; frame < kFrames; ++frame) {
        REQUIRE(*audio.sample(frame, 0) == doctest::Approx(0.5f));
        REQUIRE(*audio.sample(frame, 1) == doctest::Approx(0.125f));
    }
}

TEST_CASE("processInterleaved handles mono and non-multiple block sizes") {
    constexpr int kFrames = 101;
    mesh_render::AudioBuffer audio;
    audio.sampleRate = 44100;
    audio.channels = 1;
    audio.interleaved.assign(kFrames, 1.0f);

    mesh_dsp::MeshEngine engine;
    engine.prepare(44100.0, 16);
    engine.setParams(baseRateParams());
    HalfGainCell cell;
    engine.setGainCell(&cell);

    mesh_render::processInterleaved(audio, engine, 16);

    for (int frame = 0; frame < kFrames; ++frame) {
        REQUIRE(*audio.sample(frame, 0) == doctest::Approx(0.5f));
    }
}

TEST_CASE("processInterleaved ignores an empty buffer") {
    mesh_render::AudioBuffer audio;
    audio.channels = 0;

    mesh_dsp::MeshEngine engine;
    engine.prepare(48000.0, 64);
    mesh_render::processInterleaved(audio, engine, 64);

    REQUIRE(audio.frames() == 0);
}
