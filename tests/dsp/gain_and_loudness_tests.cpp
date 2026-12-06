#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRate = 48000;

class XorShift32 {
public:
    explicit XorShift32(std::uint32_t seed) : state_(seed == 0u ? 0x9E3779B9u : seed) {}
    std::uint32_t nextUint() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }
    float nextFloat() {
        const float unit = static_cast<float>(nextUint() >> 8) * (1.0f / 8388608.0f);
        return (unit * 2.0f) - 1.0f;
    }

private:
    std::uint32_t state_;
};

mesh_dsp::EngineParams baseParams() {
    mesh_dsp::EngineParams params;
    params.global.calibrationDbfs = -18.0f;
    params.global.thdColor = 0.0f;
    params.global.mix = 1.0f;
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::Off;
    params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;
    for (auto& channel : params.channel) {
        channel.bias = 5.0f;
        channel.threshold = 5.0f;
        channel.timeConstant = mesh_dsp::TimeConstant::Rc1;
    }
    return params;
}

std::vector<float> makeNoise(int frames, double rmsTarget) {
    XorShift32 rng(0x51DEu);
    std::vector<float> values(static_cast<std::size_t>(frames));
    // Uniform [-1, 1) has RMS 1/sqrt(3).
    const float scale = static_cast<float>(rmsTarget * std::sqrt(3.0));
    for (int i = 0; i < frames; ++i) {
        values[static_cast<std::size_t>(i)] = scale * rng.nextFloat();
    }
    return values;
}

std::vector<float> makeTone(int frames, double amplitude, double frequency) {
    std::vector<float> values(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        values[static_cast<std::size_t>(i)] =
            static_cast<float>(amplitude * std::sin((2.0 * kPi * frequency * i) / kRate));
    }
    return values;
}

void render(mesh_dsp::MeshEngine& engine, std::vector<float>& left, std::vector<float>& right,
            int blockSize) {
    const int frames = static_cast<int>(left.size());
    for (int offset = 0; offset < frames; offset += blockSize) {
        const int count = std::min(blockSize, frames - offset);
        float* channels[2] = {left.data() + offset, right.data() + offset};
        engine.process(channels, 2, count);
    }
}

} // namespace

TEST_CASE("Auto Gain restores the wet loudness at 6 dB GR") {
    constexpr int frames = kRate * 8;
    const std::vector<float> input = makeNoise(frames, 0.125); // -18 dBFS RMS

    mesh_dsp::EngineParams params = baseParams();
    params.global.autoGain = true;
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setMetering(true);
    engine.setParams(params);
    engine.setGainCell(&cell);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(6.0f));

    std::vector<float> left = input;
    std::vector<float> right = input;
    render(engine, left, right, 256);

    const float inputLufs = engine.inputLufs();
    const float outputLufs = engine.outputLufs();
    INFO("auto gain " << engine.autoGainDb() << " dB, input " << inputLufs << " LUFS, output "
                      << outputLufs << " LUFS");
    REQUIRE(engine.autoGainDb() > 4.0f);
    REQUIRE(std::abs(inputLufs - outputLufs) < 1.5f);
}
TEST_CASE("Auto Gain does not pump on a 100 ms burst") {
    constexpr int steadyFrames = kRate * 3;
    constexpr int burstFrames = kRate / 10;
    std::vector<float> steady = makeTone(steadyFrames, 0.5, 1000.0);
    std::vector<float> burst = makeTone(burstFrames, 1.0, 1000.0); // +6 dB

    mesh_dsp::EngineParams params = baseParams();
    params.global.autoGain = true;
    params.channel[0].threshold = 8.0f;
    params.channel[1].threshold = 8.0f;
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setParams(params);
    engine.setGainCell(&cell);

    std::vector<float> left = steady;
    std::vector<float> right = steady;
    render(engine, left, right, 256);
    const float before = engine.autoGainDb();

    std::vector<float> burstLeft = burst;
    std::vector<float> burstRight = burst;
    render(engine, burstLeft, burstRight, 256);
    const float after = engine.autoGainDb();

    INFO("auto gain before " << before << " after burst " << after);
    REQUIRE(before > 1.0f);
    REQUIRE(std::abs(after - before) < 0.5f);
}

TEST_CASE("Level-Match trim restores loudness at 8 dB GR") {
    constexpr int frames = kRate * 4;
    const std::vector<float> input = makeNoise(frames, 0.125);

    mesh_dsp::EngineParams params = baseParams();
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setMetering(true);
    engine.setParams(params);
    engine.setGainCell(&cell);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));

    std::vector<float> left = input;
    std::vector<float> right = input;
    render(engine, left, right, 256);
    const float trim = engine.levelMatchTrimDb();
    INFO("level-match trim " << trim << " dB");
    REQUIRE(trim > 4.0f);

    params.channel[0].outputDb += trim;
    params.channel[1].outputDb += trim;
    engine.resetLevelMatch();
    engine.setParams(params);
    std::vector<float> matched = input;
    std::vector<float> matchedRight = input;
    render(engine, matched, matchedRight, 256);

    const float inputLufs = engine.inputLufs();
    const float outputLufs = engine.outputLufs();
    INFO("matched input " << inputLufs << " LUFS, output " << outputLufs << " LUFS");
    REQUIRE(std::abs(inputLufs - outputLufs) < 0.5f);
}
