#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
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

// Residual above 4 kHz after removing the 1 kHz carrier. A parameter step at a
// block boundary splatters broadband energy; a smoothed ramp does not.
double highPassResidualDb(const std::vector<float>& signal, int start, int end) {
    const double omega = (2.0 * kPi * 1000.0) / kRate;
    double sinSin = 0.0;
    double cosCos = 0.0;
    double sinCos = 0.0;
    double ySin = 0.0;
    double yCos = 0.0;
    for (int i = start; i < end; ++i) {
        const double s = std::sin(omega * i);
        const double c = std::cos(omega * i);
        const double y = static_cast<double>(signal[static_cast<std::size_t>(i)]);
        sinSin += s * s;
        cosCos += c * c;
        sinCos += s * c;
        ySin += y * s;
        yCos += y * c;
    }
    const double determinant = (sinSin * cosCos) - (sinCos * sinCos);
    const double a = ((ySin * cosCos) - (yCos * sinCos)) / determinant;
    const double b = ((yCos * sinSin) - (ySin * sinCos)) / determinant;

    const double w0 = (2.0 * kPi * 4000.0) / kRate;
    const double cw = std::cos(w0);
    const double alpha = std::sin(w0) / (2.0 * 0.7071067811865476);
    const double a0 = 1.0 + alpha;
    struct Biquad {
        double b0;
        double b1;
        double b2;
        double a1;
        double a2;
        double z1 = 0.0;
        double z2 = 0.0;
    };
    Biquad first{((1.0 + cw) * 0.5) / a0, -(1.0 + cw) / a0, ((1.0 + cw) * 0.5) / a0,
                 (-2.0 * cw) / a0, (1.0 - alpha) / a0};
    Biquad second = first;
    const auto process = [](Biquad& filter, double input) {
        const double output = (filter.b0 * input) + filter.z1;
        filter.z1 = (filter.b1 * input) - (filter.a1 * output) + filter.z2;
        filter.z2 = (filter.b2 * input) - (filter.a2 * output);
        return output;
    };

    double energy = 0.0;
    int count = 0;
    for (int i = start; i < end; ++i) {
        const double carrier = (a * std::sin(omega * i)) + (b * std::cos(omega * i));
        const double residual = static_cast<double>(signal[static_cast<std::size_t>(i)]) - carrier;
        const double filtered = process(second, process(first, residual));
        energy += filtered * filtered;
        ++count;
    }
    return 20.0 * std::log10(std::max(std::sqrt(energy / std::max(count, 1)), 1.0e-30));
}

std::vector<float> renderRamp(mesh_dsp::MeshEngine& engine, mesh_dsp::VarMuCell* cell,
                              mesh_dsp::EngineParams params,
                              const std::function<void(mesh_dsp::EngineParams&, float)>& apply,
                              float externalReductionDb = -1.0f) {
    constexpr int frames = kRate * 2;
    constexpr int block = 256;
    engine.prepare(kRate, block);
    engine.setParams(params);
    if (cell != nullptr) {
        engine.setGainCell(cell);
        if (externalReductionDb > 0.0f) {
            cell->setControlVoltage(cell->controlVoltageForReductionDb(externalReductionDb));
        }
    }
    std::vector<float> left = makeTone(frames, 0.125, 1000.0);
    std::vector<float> right = left;
    for (int offset = 0; offset < frames; offset += block) {
        const int count = std::min(block, frames - offset);
        const float progress =
            std::min(1.0f, static_cast<float>(offset) / static_cast<float>(kRate));
        apply(params, progress);
        engine.setParams(params);
        float* channels[2] = {left.data() + offset, right.data() + offset};
        engine.process(channels, 2, count);
    }
    return left;
}

} // namespace

TEST_CASE("Auto Gain restores the wet loudness at 6 dB GR") {
    constexpr int frames = kRate * 4;
    // -18 dBFS RMS uniform noise (peaks around -13.3 dBFS); threshold 9.5 yields
    // ~5.5-6 dB closed-loop GR while static analytical Auto Gain compensates it.
    const std::vector<float> input = makeNoise(frames, 0.125); // -18 dBFS RMS

    mesh_dsp::EngineParams params = baseParams();
    params.global.autoGain = true;
    params.channel[0].threshold = 9.0f;
    params.channel[1].threshold = 9.0f;
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setMetering(true);
    engine.setParams(params);
    engine.setGainCell(&cell);

    std::vector<float> left = input;
    std::vector<float> right = input;
    render(engine, left, right, 256);

    const float inputLufs = engine.inputLufs();
    const float outputLufs = engine.outputLufs();
    INFO("auto gain " << engine.autoGainDb() << " dB, GR " << cell.gainReductionDb(0)
                      << " dB, input " << inputLufs << " LUFS, output " << outputLufs << " LUFS");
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
    REQUIRE(std::abs(after - before) < 1.0e-4f);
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

TEST_CASE("Ramped Input, Bias and Mix produce no zipper above 4 kHz") {
    mesh_dsp::EngineParams base = baseParams();
    base.global.mix = 1.0f;

    mesh_dsp::MeshEngine inputEngine;
    const std::vector<float> inputRamp =
        renderRamp(inputEngine, nullptr, base, [](mesh_dsp::EngineParams& params, float progress) {
            const float db = -6.0f + (12.0f * progress);
            params.channel[0].inputDb = db;
            params.channel[1].inputDb = db;
        });
    const double inputResidual = highPassResidualDb(inputRamp, kRate / 10, kRate);
    INFO("Input ramp residual " << inputResidual << " dBFS");
    REQUIRE(inputResidual < -70.0);

    mesh_dsp::EngineParams biasBase = baseParams();
    biasBase.channel[0].bias = 4.0f;
    biasBase.channel[1].bias = 4.0f;
    mesh_dsp::VarMuCell biasCell;
    mesh_dsp::MeshEngine biasEngine;
    const std::vector<float> biasRamp = renderRamp(
        biasEngine, &biasCell, biasBase,
        [](mesh_dsp::EngineParams& params, float progress) {
            const float bias = 4.0f + (2.0f * progress);
            params.channel[0].bias = bias;
            params.channel[1].bias = bias;
        },
        // external 6 dB below
        6.0f);
    const double biasResidual = highPassResidualDb(biasRamp, kRate / 10, kRate);
    INFO("Bias ramp residual " << biasResidual << " dBFS");
    REQUIRE(biasResidual < -70.0);

    mesh_dsp::EngineParams mixBase = baseParams();
    mixBase.global.mix = 0.0f;
    mixBase.channel[0].bias = 5.0f;
    mixBase.channel[1].bias = 5.0f;
    mesh_dsp::VarMuCell mixCell;
    mesh_dsp::MeshEngine mixEngine;
    const std::vector<float> mixRamp = renderRamp(
        mixEngine, &mixCell, mixBase,
        [](mesh_dsp::EngineParams& params, float progress) { params.global.mix = progress; },
        // external 6 dB below
        6.0f);
    const double mixResidual = highPassResidualDb(mixRamp, kRate / 10, kRate);
    INFO("Mix ramp residual " << mixResidual << " dBFS");
    REQUIRE(mixResidual < -70.0);

    // Mix 1.0 -> 0.0 with non-zero Output gain must ramp smoothly into dryOnly.
    {
        mesh_dsp::EngineParams downBase = baseParams();
        downBase.global.mix = 1.0f;
        downBase.channel[0].outputDb = 6.0f;
        downBase.channel[1].outputDb = 6.0f;
        mesh_dsp::VarMuCell downCell;
        mesh_dsp::MeshEngine downEngine;
        const std::vector<float> downRamp = renderRamp(
            downEngine, &downCell, downBase,
            [](mesh_dsp::EngineParams& p, float t) { p.global.mix = 1.0f - t; }, 6.0f);
        const double downResidual = highPassResidualDb(downRamp, kRate / 10, kRate);
        INFO("Mix 1->0 ramp residual " << downResidual << " dBFS");
        CHECK(downResidual < -70.0);
    }

    // Remaining automatable parameters (Output, Threshold, Attack, Release,
    // Detector Link, THD/Color, Sidechain HPF, Sidechain Tilt, Balance).
    auto checkParamRamp = [&](const char* label, mesh_dsp::EngineParams start,
                              const std::function<void(mesh_dsp::EngineParams&, float)>& apply,
                              float externalGr = -1.0f) {
        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        const std::vector<float> out = renderRamp(engine, &cell, start, apply, externalGr);
        const double residual = highPassResidualDb(out, kRate / 10, kRate);
        INFO(label << " ramp residual " << residual << " dBFS");
        CHECK(residual < -70.0);
    };

    checkParamRamp(
        "Output", base,
        [](mesh_dsp::EngineParams& p, float t) {
            const float db = -6.0f + (12.0f * t);
            p.channel[0].outputDb = db;
            p.channel[1].outputDb = db;
        },
        6.0f);
    checkParamRamp("Threshold", base, [](mesh_dsp::EngineParams& p, float t) {
        p.channel[0].threshold = 2.0f + (6.0f * t);
        p.channel[1].threshold = 2.0f + (6.0f * t);
    });
    {
        mesh_dsp::EngineParams varBase = base;
        varBase.channel[0].timeConstant = mesh_dsp::TimeConstant::Var2;
        varBase.channel[1].timeConstant = mesh_dsp::TimeConstant::Var2;
        varBase.channel[0].threshold = 8.0f;
        varBase.channel[1].threshold = 8.0f;
        checkParamRamp("Attack", varBase, [](mesh_dsp::EngineParams& p, float t) {
            p.channel[0].attack = t;
            p.channel[1].attack = t;
        });
        checkParamRamp("Release", varBase, [](mesh_dsp::EngineParams& p, float t) {
            p.channel[0].release = t;
            p.channel[1].release = t;
        });
    }
    {
        mesh_dsp::EngineParams linkBase = base;
        linkBase.channel[0].threshold = 8.0f;
        linkBase.channel[1].threshold = 4.0f;
        checkParamRamp("Detector Link", linkBase,
                       [](mesh_dsp::EngineParams& p, float t) { p.global.detectorLink = t; });
    }
    checkParamRamp(
        "THD/Color", base,
        [](mesh_dsp::EngineParams& p, float t) { p.global.thdColor = 0.0f + (0.5f * t); }, 6.0f);
    {
        mesh_dsp::EngineParams scBase = base;
        scBase.channel[0].threshold = 8.0f;
        scBase.channel[1].threshold = 8.0f;
        checkParamRamp("Sidechain HPF", scBase, [](mesh_dsp::EngineParams& p, float t) {
            p.global.sidechainHpfHz = 20.0f + (300.0f * t);
        });
        checkParamRamp("Sidechain Tilt", scBase, [](mesh_dsp::EngineParams& p, float t) {
            p.global.sidechainTiltDb = -6.0f + (12.0f * t);
        });
    }
    checkParamRamp(
        "Balance", base, [](mesh_dsp::EngineParams& p, float t) { p.global.balance = -0.5f + t; },
        6.0f);
}
