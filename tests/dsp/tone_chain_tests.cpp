#include <algorithm>
#include <cmath>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/output_stage.h"
#include "mesh_dsp/transformer.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

double mean(const std::vector<float>& values, int start = 0) {
    double sum = 0.0;
    int count = 0;
    for (int i = start; i < static_cast<int>(values.size()); ++i) {
        sum += values[static_cast<std::size_t>(i)];
        ++count;
    }
    return sum / static_cast<double>(std::max(count, 1));
}

double rms(const std::vector<float>& values, int start = 0) {
    double sum = 0.0;
    int count = 0;
    for (int i = start; i < static_cast<int>(values.size()); ++i) {
        const double value = static_cast<double>(values[static_cast<std::size_t>(i)]);
        sum += value * value;
        ++count;
    }
    return std::sqrt(sum / static_cast<double>(std::max(count, 1)));
}

double fitAmplitude(const std::vector<float>& signal, int start, double frequency, int rate) {
    const double omega = (2.0 * kPi * frequency) / static_cast<double>(rate);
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

std::vector<float> makeTone(int frames, double amplitude, double frequency, int rate,
                            double dcOffset = 0.0) {
    std::vector<float> values(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        values[static_cast<std::size_t>(i)] = static_cast<float>(
            dcOffset + (amplitude * std::sin((2.0 * kPi * frequency * i) / rate)));
    }
    return values;
}

} // namespace

TEST_CASE("Transformer rejects DC in steady state") {
    constexpr int rate = 96000;
    constexpr int seconds = 5;
    mesh_dsp::Transformer transformer;
    transformer.prepare(rate, 2.0f, 0.6f);
    std::vector<float> left(static_cast<std::size_t>(rate * seconds), 0.5f);
    std::vector<float> right = left;
    transformer.process(left.data(), right.data(), rate * seconds, 1.0f);
    const double outputMean = mean(left, rate * seconds / 2);
    INFO("transformer DC mean " << outputMean);
    REQUIRE(std::fabs(outputMean) < 1.0e-5);
}

TEST_CASE("Transformer is flat across the audio band at Color 100%") {
    constexpr int rate = 48000;
    constexpr int frames = 16384;
    for (const double frequency : {20.0, 100.0, 1000.0, 10000.0, 20000.0}) {
        mesh_dsp::Transformer transformer;
        transformer.prepare(rate, 2.0f, 0.6f);
        std::vector<float> left = makeTone(frames, 0.125, frequency, rate);
        std::vector<float> right = left;
        transformer.process(left.data(), right.data(), frames, 1.0f);
        const double amplitude = fitAmplitude(left, 4096, frequency, rate);
        const double error = 20.0 * std::log10(std::max(amplitude / 0.125, 1.0e-12));
        INFO("transformer " << frequency << " Hz " << error << " dB");
        REQUIRE(std::abs(error) < 0.5);
    }
}

TEST_CASE("Transformer removes the DC from an asymmetric output-stage signal") {
    constexpr int rate = 48000;
    constexpr int frames = 96000;
    constexpr double frequency = 10000.0;

    mesh_dsp::TubeOutputStage stage;
    stage.prepare(rate);
    std::vector<float> left = makeTone(frames, 0.5, frequency, rate);
    std::vector<float> right = left;
    stage.process(left.data(), right.data(), frames, 1.0f);
    const double stageMean = mean(left, frames / 2);
    INFO("output stage mean " << stageMean);

    mesh_dsp::Transformer transformer;
    transformer.prepare(rate, 2.0f, 0.9f);
    transformer.process(left.data(), right.data(), frames, 1.0f);
    const double outputMean = mean(left, frames / 2);
    INFO("output transformer mean " << outputMean);
    REQUIRE(std::fabs(outputMean) < 1.0e-5);
}

TEST_CASE("Output stage is unity small-signal and bounded on extreme input") {
    constexpr int rate = 48000;
    constexpr int frames = 16384;
    mesh_dsp::TubeOutputStage stage;
    stage.prepare(rate);
    std::vector<float> left = makeTone(frames, 0.125, 1000.0, rate);
    std::vector<float> right = left;
    stage.process(left.data(), right.data(), frames, 1.0f);
    const double amplitude = fitAmplitude(left, 4096, 1000.0, rate);
    const double error = 20.0 * std::log10(std::max(amplitude / 0.125, 1.0e-12));
    INFO("output stage small-signal error " << error << " dB");
    REQUIRE(std::abs(error) < 0.5);

    stage.reset();
    std::vector<float> hot(static_cast<std::size_t>(frames), 16.0f); // +24 dBFS
    std::vector<float> hotRight = hot;
    stage.process(hot.data(), hotRight.data(), frames, 2.0f);
    float peak = 0.0f;
    for (const float value : hot) {
        REQUIRE(std::isfinite(value));
        peak = std::max(peak, std::fabs(value));
    }
    REQUIRE(peak < 4.0f);
    REQUIRE(stage.isAtRest() == false);
}

TEST_CASE("Output stage bias sag decays within 1e-4 after silence") {
    constexpr int rate = 48000;
    constexpr int frames = rate * 6;
    mesh_dsp::TubeOutputStage stage;
    stage.prepare(rate);
    std::vector<float> left = makeTone(rate, 0.5, 1000.0, rate);
    std::vector<float> right = left;
    stage.process(left.data(), right.data(), rate, 1.0f);
    REQUIRE(stage.isAtRest() == false);

    std::vector<float> silence(static_cast<std::size_t>(frames - rate), 0.0f);
    std::vector<float> silenceRight = silence;
    stage.process(silence.data(), silenceRight.data(), frames - rate, 1.0f);
    REQUIRE(stage.isAtRest());
}

namespace {

void processEngine(mesh_dsp::MeshEngine& engine, std::vector<float>& left,
                   std::vector<float>& right, int blockSize) {
    const int frames = static_cast<int>(left.size());
    for (int offset = 0; offset < frames; offset += blockSize) {
        const int count = std::min(blockSize, frames - offset);
        float* channels[2] = {left.data() + offset, right.data() + offset};
        engine.process(channels, 2, count);
    }
}

mesh_dsp::EngineParams chainParams() {
    mesh_dsp::EngineParams params;
    params.global.calibrationDbfs = -18.0f;
    params.global.thdColor = 1.0f;
    params.global.mix = 1.0f;
    for (auto& channel : params.channel) {
        channel.bias = 5.0f;
        channel.threshold = 10.0f;
        channel.timeConstant = mesh_dsp::TimeConstant::Rc1;
    }
    return params;
}

} // namespace

TEST_CASE("Engine response at Color 100% is within +0/-0.5 dB at 48 and 44.1 kHz") {
    struct Case {
        int rate;
        double frequency;
    };
    const Case cases[] = {{48000, 20.0}, {48000, 1000.0}, {48000, 20000.0},
                          {44100, 20.0}, {44100, 1000.0}, {44100, 18000.0}};
    for (const Case& test : cases) {
        constexpr int frames = 32768;
        mesh_dsp::EngineParams params = chainParams();
        // No gain cell: the frequency-response criterion is at 0 dB GR.
        mesh_dsp::MeshEngine engine;
        engine.prepare(static_cast<double>(test.rate), 512);
        engine.setParams(params);
        std::vector<float> left = makeTone(frames, 0.125, test.frequency, test.rate);
        std::vector<float> right = left;
        processEngine(engine, left, right, 512);
        const double amplitude = fitAmplitude(left, 8192, test.frequency, test.rate);
        const double error = 20.0 * std::log10(std::max(amplitude / 0.125, 1.0e-12));
        INFO("rate " << test.rate << " " << test.frequency << " Hz " << error << " dB");
        REQUIRE(error <= 0.05);
        REQUIRE(error >= -0.5);
    }
}

TEST_CASE("Delta at 8 dB GR isolates the wet/dry difference") {
    constexpr int rate = 48000;
    constexpr int frames = 24000;
    constexpr double frequency = 1000.0;
    const std::vector<float> input = makeTone(frames, 0.25, frequency, rate);

    mesh_dsp::EngineParams params = chainParams();

    mesh_dsp::VarMuCell wetCell;
    mesh_dsp::MeshEngine wetEngine;
    wetEngine.prepare(rate, 512);
    wetEngine.setParams(params);
    wetEngine.setGainCell(&wetCell);
    wetCell.setControlVoltage(wetCell.controlVoltageForReductionDb(8.0f));
    std::vector<float> wet = input;
    std::vector<float> wetRight = input;
    processEngine(wetEngine, wet, wetRight, 512);

    mesh_dsp::VarMuCell deltaCell;
    mesh_dsp::MeshEngine deltaEngine;
    deltaEngine.prepare(rate, 512);
    params.global.delta = true;
    deltaEngine.setParams(params);
    deltaEngine.setGainCell(&deltaCell);
    deltaCell.setControlVoltage(deltaCell.controlVoltageForReductionDb(8.0f));
    std::vector<float> delta = input;
    std::vector<float> deltaRight = input;
    processEngine(deltaEngine, delta, deltaRight, 512);

    mesh_dsp::EngineParams dryParams = params;
    dryParams.global.delta = false;
    dryParams.global.mix = 0.0f;
    mesh_dsp::MeshEngine dryEngine;
    dryEngine.prepare(rate, 512);
    dryEngine.setParams(dryParams);
    std::vector<float> dry = input;
    std::vector<float> dryRight = input;
    processEngine(dryEngine, dry, dryRight, 512);

    // Skip the oversampler/filter transient.
    const double wetRms = rms(wet, 4096);
    const double deltaRms = rms(delta, 4096);
    const double dryRms = rms(dry, 4096);
    std::vector<float> difference(static_cast<std::size_t>(frames - 4096));
    for (int i = 4096; i < frames; ++i) {
        difference[static_cast<std::size_t>(i - 4096)] =
            delta[static_cast<std::size_t>(i)] -
            (wet[static_cast<std::size_t>(i)] - dry[static_cast<std::size_t>(i)]);
    }
    const double residual = rms(difference);
    INFO("wet " << wetRms << " delta " << deltaRms << " dry " << dryRms << " residual "
                << residual);
    REQUIRE(deltaRms > 1.0e-4);
    REQUIRE(deltaRms < dryRms);
    // The bypass reference is the integer-delayed dry, not down(dry_os); the
    // minimum-phase oversampler's small phase shift is the residual. The Delta
    // output must still be dominated by the removed wet/dry difference.
    REQUIRE(residual < (0.5 * deltaRms));
}

TEST_CASE("Extreme +24 dBFS bursts stay finite through the full chain") {
    constexpr int rate = 48000;
    constexpr int frames = 4096;
    mesh_dsp::EngineParams params = chainParams();
    params.global.thdColor = 2.0f;

    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(rate, 64);
    engine.setParams(params);
    engine.setGainCell(&cell);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(15.0f));

    std::vector<float> left(static_cast<std::size_t>(frames), 16.0f);
    std::vector<float> right(static_cast<std::size_t>(frames), -16.0f);
    processEngine(engine, left, right, 64);
    float peak = 0.0f;
    for (int i = 0; i < frames; ++i) {
        REQUIRE(std::isfinite(left[static_cast<std::size_t>(i)]));
        REQUIRE(std::isfinite(right[static_cast<std::size_t>(i)]));
        peak = std::max(peak, std::fabs(left[static_cast<std::size_t>(i)]));
    }
    REQUIRE(peak < 100.0f);
}

TEST_CASE("Engine reports rest after silence with the tone chain active") {
    constexpr int rate = 48000;
    constexpr int toneFrames = rate / 2;
    constexpr int silenceFrames = rate * 5;

    mesh_dsp::EngineParams params = chainParams();
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(rate, 256);
    engine.setParams(params);
    engine.setGainCell(&cell);

    std::vector<float> left = makeTone(toneFrames, 0.35, 1000.0, rate);
    std::vector<float> right = left;
    processEngine(engine, left, right, 256);
    REQUIRE(engine.isAtRest() == false);

    std::vector<float> silence(static_cast<std::size_t>(silenceFrames), 0.0f);
    std::vector<float> silenceRight = silence;
    processEngine(engine, silence, silenceRight, 256);
    REQUIRE(engine.isAtRest());
    REQUIRE(rms(silence, silenceFrames - rate) < 1.0e-6);
}
