#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRate = 48000.0;
constexpr int kBlock = 256;
constexpr int kFrames = 48000;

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
    for (auto& channel : params.channel) {
        channel.bias = 5.0f;
        channel.threshold = 10.0f;
        channel.timeConstant = mesh_dsp::TimeConstant::Rc1;
    }
    return params;
}

std::vector<float> makeNoise(int frames, std::uint32_t seed) {
    XorShift32 rng(seed);
    std::vector<float> input(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        input[static_cast<std::size_t>(i)] = 0.125f * rng.nextFloat(); // ~-18 dBFS RMS
    }
    return input;
}

std::vector<float> makeTone(int frames, double amplitude, double frequency) {
    std::vector<float> input(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        input[static_cast<std::size_t>(i)] = static_cast<float>(
            amplitude * std::sin(2.0 * kPi * frequency * static_cast<double>(i) / kRate));
    }
    return input;
}

void processRange(mesh_dsp::MeshEngine& engine, std::vector<float>& left, std::vector<float>& right,
                  int offset, int frames, int blockSize) {
    for (int position = 0; position < frames; position += blockSize) {
        const int block = std::min(blockSize, frames - position);
        float* channels[2] = {left.data() + offset + position, right.data() + offset + position};
        engine.process(channels, 2, block);
    }
}

std::vector<float> render(mesh_dsp::MeshEngine& engine, const std::vector<float>& input,
                          int blockSize) {
    std::vector<float> left = input;
    std::vector<float> right = input;
    processRange(engine, left, right, 0, static_cast<int>(input.size()), blockSize);
    return left;
}

double rms(const std::vector<float>& signal, int start = 0) {
    double sum = 0.0;
    int count = 0;
    for (int i = start; i < static_cast<int>(signal.size()); ++i) {
        const double value = static_cast<double>(signal[static_cast<std::size_t>(i)]);
        sum += value * value;
        ++count;
    }
    return std::sqrt(sum / static_cast<double>(std::max(count, 1)));
}

double db(double value) {
    return 20.0 * std::log10(std::max(value, 1.0e-30));
}

double fitAmplitude(const std::vector<float>& signal, int start, double frequency) {
    const double omega = (2.0 * kPi * frequency) / kRate;
    double sinSin = 0.0;
    double cosCos = 0.0;
    double sinCos = 0.0;
    double ySin = 0.0;
    double yCos = 0.0;
    for (int i = start; i < static_cast<int>(signal.size()); ++i) {
        const double s = std::sin(omega * static_cast<double>(i));
        const double c = std::cos(omega * static_cast<double>(i));
        const double y = static_cast<double>(signal[static_cast<std::size_t>(i)]);
        sinSin += s * s;
        cosCos += c * c;
        sinCos += s * c;
        ySin += y * s;
        yCos += y * c;
    }
    const double determinant = (sinSin * cosCos) - (sinCos * sinCos);
    if (std::fabs(determinant) < 1.0e-30) {
        return 0.0;
    }
    const double a = ((ySin * cosCos) - (yCos * sinCos)) / determinant;
    const double b = ((yCos * sinSin) - (ySin * sinCos)) / determinant;
    return std::sqrt((a * a) + (b * b));
}

// Removes the given in-band harmonics and returns the residual RMS in dBFS.
double residualDbfs(const std::vector<float>& signal, int start,
                    const std::vector<double>& frequencies) {
    std::vector<double> a(frequencies.size(), 0.0);
    std::vector<double> b(frequencies.size(), 0.0);
    for (std::size_t index = 0; index < frequencies.size(); ++index) {
        const double omega = (2.0 * kPi * frequencies[index]) / kRate;
        double sinSin = 0.0;
        double cosCos = 0.0;
        double sinCos = 0.0;
        double ySin = 0.0;
        double yCos = 0.0;
        for (int i = start; i < static_cast<int>(signal.size()); ++i) {
            const double s = std::sin(omega * static_cast<double>(i));
            const double c = std::cos(omega * static_cast<double>(i));
            const double y = static_cast<double>(signal[static_cast<std::size_t>(i)]);
            sinSin += s * s;
            cosCos += c * c;
            sinCos += s * c;
            ySin += y * s;
            yCos += y * c;
        }
        const double determinant = (sinSin * cosCos) - (sinCos * sinCos);
        if (std::fabs(determinant) > 1.0e-30) {
            a[index] = ((ySin * cosCos) - (yCos * sinCos)) / determinant;
            b[index] = ((yCos * sinSin) - (ySin * sinCos)) / determinant;
        }
    }

    double residual = 0.0;
    int count = 0;
    for (int i = start; i < static_cast<int>(signal.size()); ++i) {
        double fitted = 0.0;
        for (std::size_t index = 0; index < frequencies.size(); ++index) {
            const double omega = (2.0 * kPi * frequencies[index]) / kRate;
            fitted += (a[index] * std::sin(omega * static_cast<double>(i))) +
                      (b[index] * std::cos(omega * static_cast<double>(i)));
        }
        const double difference = static_cast<double>(signal[static_cast<std::size_t>(i)]) - fitted;
        residual += difference * difference;
        ++count;
    }
    return db(std::sqrt(residual / static_cast<double>(std::max(count, 1))));
}

} // namespace

TEST_CASE("Mix 0 and True Bypass null against the reported integer latency") {
    const std::vector<float> input = makeNoise(kFrames, 0x12345678u);
    for (const auto factor : {mesh_dsp::OversamplingFactor::Off, mesh_dsp::OversamplingFactor::X2,
                              mesh_dsp::OversamplingFactor::X4, mesh_dsp::OversamplingFactor::X8}) {
        for (const auto phase :
             {mesh_dsp::PhaseMode::MinimumPhase, mesh_dsp::PhaseMode::LinearPhase}) {
            for (const bool trueBypass : {false, true}) {
                mesh_dsp::EngineParams params = baseParams();
                params.config.liveOversampling = factor;
                params.config.phaseMode = phase;
                if (trueBypass) {
                    params.global.trueBypass = true;
                } else {
                    params.global.mix = 0.0f;
                }

                mesh_dsp::MeshEngine engine;
                engine.prepare(kRate, kBlock);
                engine.setParams(params);
                const int latency = engine.latencySamples();
                const std::vector<float> output = render(engine, input, kBlock);

                float maxDifference = 0.0f;
                for (int i = latency; i < kFrames; ++i) {
                    maxDifference = std::max(
                        maxDifference, std::fabs(output[static_cast<std::size_t>(i)] -
                                                 input[static_cast<std::size_t>(i - latency)]));
                }
                INFO("factor " << static_cast<int>(factor) << " phase " << static_cast<int>(phase)
                               << " bypass " << trueBypass << " latency " << latency << " max diff "
                               << maxDifference);
                if (factor == mesh_dsp::OversamplingFactor::Off) {
                    REQUIRE(latency == 0);
                }
                REQUIRE(maxDifference < 1.0e-6f);
            }
        }
    }
}

TEST_CASE("Delta nulls below -110 dBFS at 0 dB GR with Color 0") {
    const std::vector<float> input = makeNoise(12000, 0xDEADBEEFu);
    for (const auto factor : {mesh_dsp::OversamplingFactor::Off, mesh_dsp::OversamplingFactor::X2,
                              mesh_dsp::OversamplingFactor::X4, mesh_dsp::OversamplingFactor::X8}) {
        for (const auto phase :
             {mesh_dsp::PhaseMode::MinimumPhase, mesh_dsp::PhaseMode::LinearPhase}) {
            mesh_dsp::EngineParams params = baseParams();
            params.config.liveOversampling = factor;
            params.config.phaseMode = phase;
            params.global.thdColor = 0.0f;

            mesh_dsp::VarMuCell cell;
            mesh_dsp::MeshEngine engine;
            engine.prepare(kRate, kBlock);
            engine.setParams(params);
            engine.setGainCell(&cell);
            cell.setControlVoltage(0.0f); // external 0 dB GR

            params.global.delta = true;
            engine.setParams(params);
            const std::vector<float> delta = render(engine, input, kBlock);

            engine.reset();
            cell.setControlVoltage(0.0f);
            params.global.delta = false;
            engine.setParams(params);
            const std::vector<float> wet = render(engine, input, kBlock);

            const double deltaDbfs = db(rms(delta, 256));
            const double wetDbfs = db(rms(wet, 256));
            INFO("factor " << static_cast<int>(factor) << " phase " << static_cast<int>(phase)
                           << " delta " << deltaDbfs << " dBFS, wet " << wetDbfs << " dBFS");
            REQUIRE(deltaDbfs < -110.0);
        }
    }
}

TEST_CASE("50% in-domain mix is flat across 20 Hz-20 kHz with a linear cell") {
    constexpr int frames = 16384;
    constexpr double amplitude = 0.1;
    for (const auto phase : {mesh_dsp::PhaseMode::MinimumPhase, mesh_dsp::PhaseMode::LinearPhase}) {
        for (const auto factor :
             {mesh_dsp::OversamplingFactor::X2, mesh_dsp::OversamplingFactor::X4,
              mesh_dsp::OversamplingFactor::X8}) {
            mesh_dsp::EngineParams params = baseParams();
            params.config.liveOversampling = factor;
            params.config.phaseMode = phase;
            params.global.thdColor = 0.0f;
            params.global.mix = 0.5f;

            mesh_dsp::VarMuCell cell;
            mesh_dsp::MeshEngine engine;
            engine.prepare(kRate, kBlock);
            engine.setParams(params);
            engine.setGainCell(&cell);
            cell.setControlVoltage(0.0f);

            for (const double tone : {20.0, 100.0, 1000.0, 10000.0, 20000.0}) {
                engine.reset();
                cell.setControlVoltage(0.0f);
                const std::vector<float> input = makeTone(frames, amplitude, tone);
                const std::vector<float> output = render(engine, input, kBlock);
                const double measured = fitAmplitude(output, 4096, tone);
                const double error = db(measured / amplitude);
                INFO("phase " << static_cast<int>(phase) << " factor " << static_cast<int>(factor)
                              << " tone " << tone << " error " << error << " dB");
                REQUIRE(std::abs(error) < 0.1);
            }
        }
    }
}

TEST_CASE("Aliased components at 4x and 15 dB GR stay below -90 dBFS") {
    constexpr int frames = 96000;
    constexpr double tone = 10000.0;
    for (const auto phase : {mesh_dsp::PhaseMode::MinimumPhase, mesh_dsp::PhaseMode::LinearPhase}) {
        mesh_dsp::EngineParams params = baseParams();
        params.config.liveOversampling = mesh_dsp::OversamplingFactor::X4;
        params.config.phaseMode = phase;
        params.global.thdColor = 1.0f;

        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        engine.prepare(kRate, kBlock);
        engine.setParams(params);
        engine.setGainCell(&cell);
        cell.setControlVoltage(cell.controlVoltageForReductionDb(15.0f));

        const std::vector<float> input = makeTone(frames, 0.5, tone);
        const std::vector<float> output = render(engine, input, kBlock);

        // The push-pull differential is odd, so the in-band harmonics are the
        // fundamental and (at most) the 2nd. Everything else above base Nyquist
        // is what the decimator must reject; its folded residual is the floor.
        const double floor = residualDbfs(output, 48000, {tone, 2.0 * tone});
        INFO("phase " << static_cast<int>(phase) << " alias floor " << floor << " dBFS");
        REQUIRE(floor < -90.0);
    }
}

TEST_CASE("Oversampled output is independent of host block size") {
    constexpr int frames = 12000;
    const std::vector<float> input = makeTone(frames, 0.25, 440.0);
    for (const auto phase : {mesh_dsp::PhaseMode::MinimumPhase, mesh_dsp::PhaseMode::LinearPhase}) {
        mesh_dsp::EngineParams params = baseParams();
        params.config.liveOversampling = mesh_dsp::OversamplingFactor::X4;
        params.config.phaseMode = phase;

        mesh_dsp::MeshEngine engine;
        engine.prepare(kRate, 8192);
        engine.setParams(params);
        const std::vector<float> reference = render(engine, input, 512);

        for (const int blockSize : {1, 7, 32, 64, 127, 1024, 8192}) {
            mesh_dsp::MeshEngine candidate;
            candidate.prepare(kRate, 8192);
            candidate.setParams(params);
            const std::vector<float> output = render(candidate, input, blockSize);
            float maxDifference = 0.0f;
            for (int i = 0; i < frames; ++i) {
                maxDifference =
                    std::max(maxDifference, std::fabs(output[static_cast<std::size_t>(i)] -
                                                      reference[static_cast<std::size_t>(i)]));
            }
            INFO("phase " << static_cast<int>(phase) << " block " << blockSize << " max diff "
                          << maxDifference);
            REQUIRE(maxDifference < 1.0e-5f);
        }
    }
}

TEST_CASE("ADAA experiment: 2x vs 4x alias floor with and without 1st-order ADAA") {
    constexpr int frames = 96000;
    constexpr double tone = 10000.0;
    for (const auto factor : {mesh_dsp::OversamplingFactor::X2, mesh_dsp::OversamplingFactor::X4}) {
        for (const bool adaa : {false, true}) {
            mesh_dsp::EngineParams params = baseParams();
            params.config.liveOversampling = factor;
            params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;
            params.config.outputAdaa = adaa;
            params.global.thdColor = 1.0f;

            mesh_dsp::VarMuCell cell;
            mesh_dsp::MeshEngine engine;
            engine.prepare(kRate, kBlock);
            engine.setParams(params);
            engine.setGainCell(&cell);
            cell.setControlVoltage(cell.controlVoltageForReductionDb(15.0f));

            const std::vector<float> input = makeTone(frames, 0.5, tone);
            const std::vector<float> output = render(engine, input, kBlock);
            const double floor = residualDbfs(output, 48000, {tone, 2.0 * tone});
            MESSAGE("factor " << static_cast<int>(factor) << " adaa " << adaa << " alias floor "
                              << floor << " dBFS");
            // The experiment outcome: the direct path is the production choice.
            // 1st-order ADAA with a time-varying sag bias does not improve the
            // floor, so only the direct 4x path is gated.
            if ((factor == mesh_dsp::OversamplingFactor::X4) && !adaa) {
                REQUIRE(floor < -90.0);
            }
        }
    }
}

TEST_CASE("Mono is processed as dual-mono through the oversampler") {
    constexpr int frames = 4096;
    const std::vector<float> input = makeTone(frames, 0.2, 1000.0);

    mesh_dsp::EngineParams params = baseParams();
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::X4;
    params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;

    mesh_dsp::MeshEngine stereoEngine;
    stereoEngine.prepare(kRate, kBlock);
    stereoEngine.setParams(params);
    const std::vector<float> stereo = render(stereoEngine, input, kBlock);

    mesh_dsp::MeshEngine monoEngine;
    monoEngine.prepare(kRate, kBlock);
    monoEngine.setParams(params);
    std::vector<float> mono = input;
    for (int position = 0; position < frames; position += kBlock) {
        const int block = std::min(kBlock, frames - position);
        float* channels[1] = {mono.data() + position};
        monoEngine.process(channels, 1, block);
    }

    float maxDifference = 0.0f;
    for (int i = 0; i < frames; ++i) {
        maxDifference = std::max(maxDifference, std::fabs(mono[static_cast<std::size_t>(i)] -
                                                          stereo[static_cast<std::size_t>(i)]));
    }
    REQUIRE(maxDifference < 1.0e-6f);
}

TEST_CASE("Live oversampling and phase switches crossfade without a click") {
    constexpr int segmentFrames = 12000;
    constexpr int frames = 3 * segmentFrames;
    const std::vector<float> input = makeTone(frames, 0.25, 1000.0);

    mesh_dsp::EngineParams params = baseParams();
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::X2;
    params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;

    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, kBlock);
    engine.setParams(params);

    std::vector<float> left = input;
    std::vector<float> right = input;

    processRange(engine, left, right, 0, segmentFrames, kBlock);

    params.config.liveOversampling = mesh_dsp::OversamplingFactor::X8;
    params.config.phaseMode = mesh_dsp::PhaseMode::LinearPhase;
    engine.setParams(params);
    processRange(engine, left, right, segmentFrames, segmentFrames, kBlock);

    params.config.liveOversampling = mesh_dsp::OversamplingFactor::X2;
    params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;
    engine.setParams(params);
    processRange(engine, left, right, 2 * segmentFrames, segmentFrames, kBlock);

    float peak = 0.0f;
    float maxStep = 0.0f;
    for (int i = 0; i < frames; ++i) {
        const float value = left[static_cast<std::size_t>(i)];
        REQUIRE(std::isfinite(value));
        peak = std::max(peak, std::fabs(value));
        if (i > 0) {
            maxStep = std::max(maxStep, std::fabs(value - left[static_cast<std::size_t>(i - 1)]));
        }
    }
    INFO("peak " << peak << " max step " << maxStep);
    REQUIRE(peak < 1.0f);
    REQUIRE(maxStep < 0.25f);
    REQUIRE(rms(left, 2 * segmentFrames + 1024) > 0.05);
}
