#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/koren_curve.h"
#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr int kRate = 48000;
constexpr int kBlock = 512;
constexpr double kPi = 3.14159265358979323846;

mesh_dsp::EngineParams defaultParams() {
    mesh_dsp::EngineParams params;
    params.global.calibrationDbfs = -18.0f;
    params.global.thdColor = 1.0f;
    params.channel[0].bias = 5.0f;
    params.channel[1].bias = 5.0f;
    return params;
}

std::vector<float> renderSine(mesh_dsp::VarMuCell& cell, double dbfs, int frames = kRate) {
    std::vector<float> left(static_cast<std::size_t>(frames));
    std::vector<float> right(static_cast<std::size_t>(frames));
    const double amplitude = std::pow(10.0, dbfs / 20.0);
    for (int i = 0; i < frames; ++i) {
        const auto value = static_cast<float>(
            amplitude * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(i) / kRate));
        left[static_cast<std::size_t>(i)] = value;
        right[static_cast<std::size_t>(i)] = value;
    }

    for (int offset = 0; offset < frames; offset += kBlock) {
        const int blockFrames = std::min(kBlock, frames - offset);
        mesh_dsp::GainCellBlock block{};
        block.numSamples = blockFrames;
        block.audio[0] = left.data() + offset;
        block.audio[1] = right.data() + offset;
        block.sidechain[0] = block.audio[0];
        block.sidechain[1] = block.audio[1];
        cell.process(block);
    }
    return left;
}

// Hann-windowed single-bin DFT amplitude.
double binAmplitude(const std::vector<float>& samples, double frequency) {
    const std::size_t n = samples.size();
    const std::size_t start = 1024; // skip the first block boundary
    const std::size_t count = n - start;
    double real = 0.0;
    double imaginary = 0.0;
    double windowSum = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        const double window =
            0.5 - (0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(count)));
        const double angle = 2.0 * kPi * frequency * static_cast<double>(i + start) / kRate;
        const double value = static_cast<double>(samples[i + start]) * window;
        real += value * std::cos(angle);
        imaginary -= value * std::sin(angle);
        windowSum += window;
    }
    return 2.0 * std::sqrt((real * real) + (imaginary * imaginary)) / windowSum;
}

struct Spectrum {
    double fundamental = 0.0;
    double harmonic2 = 0.0;
    double harmonic3 = 0.0;
    double thdPercent = 0.0;
};

Spectrum analyse(const std::vector<float>& samples) {
    Spectrum spectrum{};
    spectrum.fundamental = binAmplitude(samples, 1000.0);
    spectrum.harmonic2 = binAmplitude(samples, 2000.0);
    spectrum.harmonic3 = binAmplitude(samples, 3000.0);
    double sumSquares = 0.0;
    for (int order = 2; order <= 10; ++order) {
        const double amplitude = binAmplitude(samples, 1000.0 * order);
        sumSquares += amplitude * amplitude;
    }
    spectrum.thdPercent =
        (spectrum.fundamental > 0.0) ? 100.0 * std::sqrt(sumSquares) / spectrum.fundamental : 0.0;
    return spectrum;
}

double toDb(double ratio) {
    return 20.0 * std::log10(std::max(ratio, 1.0e-15));
}

} // namespace

TEST_CASE("Koren table interpolation tracks the analytic curve") {
    mesh_dsp::KorenCurve curve;
    curve.build(mesh_dsp::TubeParams{});

    double worstCurrent = 0.0;
    double worstSlope = 0.0;
    for (float grid = mesh_dsp::KorenCurve::kGridMinVolts;
         grid <= mesh_dsp::KorenCurve::kGridMaxVolts; grid += 0.01f) {
        const double expectedCurrent = mesh_dsp::KorenCurve::analyticCurrent(grid, curve.params());
        const double expectedSlope = mesh_dsp::KorenCurve::analyticSlope(grid, curve.params());
        worstCurrent = std::max(worstCurrent, std::abs(curve.current(grid) - expectedCurrent));
        worstSlope = std::max(worstSlope, std::abs(curve.slope(grid) - expectedSlope));
    }
    CHECK(worstCurrent < 5.0e-4);
    CHECK(worstSlope < 2.0e-4);
    CHECK(std::isfinite(curve.current(std::numeric_limits<float>::quiet_NaN())));
    CHECK(std::isfinite(curve.slope(std::numeric_limits<float>::infinity())));
}

TEST_CASE("THD rises strictly with gain reduction") {
    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);
    cell.setParams(defaultParams());

    double previousThd = -1.0;
    for (const double reduction : {2.0, 6.0, 15.0}) {
        cell.setControlVoltage(cell.controlVoltageForReductionDb(static_cast<float>(reduction)));
        const Spectrum spectrum = analyse(renderSine(cell, -6.0));
        INFO("GR " << reduction << " cv " << cell.controlVoltage() << " V -> THD "
                   << spectrum.thdPercent << "%");
        REQUIRE(spectrum.thdPercent > 0.01);
        REQUIRE(spectrum.thdPercent > previousThd);
        previousThd = spectrum.thdPercent;
    }
    REQUIRE(previousThd > 1.0);
}

TEST_CASE("THD/Color 0 is the local linear tangent") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.thdColor = 0.0f;

    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);
    cell.setParams(params);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));

    const Spectrum spectrum = analyse(renderSine(cell, -6.0));
    CHECK(spectrum.thdPercent < 0.01);
}

TEST_CASE("Balance controls the second harmonic") {
    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);

    mesh_dsp::EngineParams params = defaultParams();
    params.channel[0].bias = 5.0f;
    cell.setParams(params);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));

    const Spectrum centred = analyse(renderSine(cell, -6.0));
    const double centredRatio = toDb(centred.harmonic2 / centred.harmonic3);
    INFO("centred 2nd/3rd = " << centredRatio << " dB");
    REQUIRE(centredRatio < -20.0);

    for (const float balance : {1.0f, -1.0f}) {
        params.global.balance = balance;
        cell.setParams(params);
        cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));
        const Spectrum skew = analyse(renderSine(cell, -6.0));
        const double skewRatio = toDb(skew.harmonic2 / skew.harmonic3);
        INFO("balance " << balance << " 2nd/3rd = " << skewRatio << " dB");
        REQUIRE(skewRatio > centredRatio + 10.0);
        REQUIRE(skewRatio > 0.0);
    }
}

TEST_CASE("Bias moves the compression onset earlier in the control domain") {
    std::array<double, 3> onsetVolts{};
    std::array<double, 3> steepness{};
    const float biases[3] = {0.0f, 5.0f, 10.0f};

    for (int index = 0; index < 3; ++index) {
        mesh_dsp::EngineParams params = defaultParams();
        params.channel[0].bias = biases[index];

        mesh_dsp::VarMuCell cell;
        cell.prepare(kRate, kBlock);
        cell.setParams(params);

        const float voltsFor2Db = cell.controlVoltageForReductionDb(2.0f);
        const float voltsFor6Db = cell.controlVoltageForReductionDb(6.0f);
        REQUIRE(voltsFor6Db > voltsFor2Db);

        onsetVolts[static_cast<std::size_t>(index)] = voltsFor2Db;
        steepness[static_cast<std::size_t>(index)] =
            4.0 / static_cast<double>(voltsFor6Db - voltsFor2Db); // dB per volt
        INFO("bias " << biases[index] << " onset " << voltsFor2Db << " V, steepness "
                     << steepness[static_cast<std::size_t>(index)] << " dB/V");
    }

    // Higher Bias already sits closer to cutoff, so compression starts at a
    // lower control voltage and reaches a given depth with less control swing.
    // Strict margins so a Bias no-op fails.
    REQUIRE(onsetVolts[0] > onsetVolts[1] + 0.1);
    REQUIRE(onsetVolts[1] > onsetVolts[2] + 0.1);
    REQUIRE(steepness[2] > steepness[1] + 0.05);
    REQUIRE(steepness[1] > steepness[0] + 0.05);
}

TEST_CASE("Unit Seed is deterministic and bounded at a fixed operating point") {
    mesh_dsp::EngineParams params = defaultParams();

    // Solve the ideal control voltage once, then hold it fixed for every seed.
    mesh_dsp::VarMuCell idealCell;
    idealCell.prepare(kRate, kBlock);
    idealCell.setParams(params);
    const float controlVolts = idealCell.controlVoltageForReductionDb(8.0f);
    idealCell.setControlVoltage(controlVolts);

    auto renderAtFixedControl = [&](std::int32_t seed, std::vector<float>& output) {
        params.config.unitSeed = seed;
        mesh_dsp::VarMuCell cell;
        cell.prepare(kRate, kBlock);
        cell.setParams(params);
        cell.setControlVoltage(controlVolts);
        output = renderSine(cell, -6.0);
        return cell;
    };

    std::vector<float> idealOutput;
    const mesh_dsp::VarMuCell ideal = renderAtFixedControl(0, idealOutput);
    const double idealReduction = ideal.gainReductionDb(0);
    const double idealThird = toDb(analyse(idealOutput).harmonic3);

    std::vector<float> firstOutput;
    std::vector<float> repeatOutput;
    std::vector<float> secondOutput;
    const mesh_dsp::VarMuCell first = renderAtFixedControl(101, firstOutput);
    const mesh_dsp::VarMuCell repeat = renderAtFixedControl(101, repeatOutput);
    const mesh_dsp::VarMuCell second = renderAtFixedControl(202, secondOutput);

    REQUIRE(firstOutput == repeatOutput); // same seed, bit-identical render
    REQUIRE(std::abs(first.gainReductionDb(0) - idealReduction) <= 0.3);
    REQUIRE(std::abs(second.gainReductionDb(0) - idealReduction) <= 0.3);
    CHECK(std::abs(toDb(analyse(firstOutput).harmonic3) - idealThird) < 1.5);
    CHECK(std::abs(toDb(analyse(secondOutput).harmonic3) - idealThird) < 1.5);
    CHECK(firstOutput != secondOutput); // different seeds differ
}

TEST_CASE("Ch2 Bias is independent of Ch1") {
    mesh_dsp::EngineParams params = defaultParams();
    params.channel[0].bias = 5.0f;
    params.channel[1].bias = 0.0f;

    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);
    cell.setParams(params);

    std::vector<float> left(64, 0.1f);
    std::vector<float> right(64, 0.1f);
    mesh_dsp::GainCellBlock block{};
    block.numSamples = 64;
    block.audio[0] = left.data();
    block.audio[1] = right.data();
    cell.process(block);

    CHECK(left[0] != right[0]);
}

TEST_CASE("Silence stays silent with Balance engaged") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.balance = 1.0f;

    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);
    cell.setParams(params);

    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mesh_dsp::GainCellBlock block{};
    block.numSamples = 64;
    block.audio[0] = left.data();
    block.audio[1] = right.data();
    cell.process(block);

    for (int i = 0; i < 64; ++i) {
        REQUIRE(std::abs(left[static_cast<std::size_t>(i)]) < 1.0e-6f);
        REQUIRE(std::abs(right[static_cast<std::size_t>(i)]) < 1.0e-6f);
    }
}

TEST_CASE("Non-finite parameters are rejected without touching the table") {
    mesh_dsp::EngineParams params = defaultParams();
    params.channel[0].bias = std::numeric_limits<float>::quiet_NaN();
    params.channel[1].bias = std::numeric_limits<float>::infinity();
    params.global.balance = std::numeric_limits<float>::quiet_NaN();
    params.global.thdColor = std::numeric_limits<float>::quiet_NaN();
    params.global.calibrationDbfs = std::numeric_limits<float>::quiet_NaN();

    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);
    cell.setParams(params);
    cell.setControlVoltage(std::numeric_limits<float>::quiet_NaN());

    std::vector<float> left(64, 0.25f);
    std::vector<float> right(64, -0.25f);
    mesh_dsp::GainCellBlock block{};
    block.numSamples = 64;
    block.audio[0] = left.data();
    block.audio[1] = right.data();
    cell.process(block);

    for (const float value : left) {
        REQUIRE(std::isfinite(value));
    }
    for (const float value : right) {
        REQUIRE(std::isfinite(value));
    }
    CHECK(std::abs(cell.controlVoltage()) < 1.0e-6f);
}

TEST_CASE("Calibration shifts the drive level") {
    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);

    auto peakAt = [&](float calibrationDbfs) {
        mesh_dsp::EngineParams params = defaultParams();
        params.global.calibrationDbfs = calibrationDbfs;
        cell.setParams(params);
        cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));
        const std::vector<float> output = renderSine(cell, -12.0);
        return *std::max_element(output.begin(), output.end());
    };

    const double coolPeak = peakAt(-18.0f);
    const double hotPeak = peakAt(-14.0f);

    CHECK(coolPeak > 0.0);
    CHECK(hotPeak > coolPeak);
}

TEST_CASE("THD/Color 0 matches the small-signal gain of the full curve") {
    mesh_dsp::EngineParams params = defaultParams();
    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);

    params.global.thdColor = 0.0f;
    cell.setParams(params);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));
    const Spectrum linear = analyse(renderSine(cell, -40.0));

    params.global.thdColor = 1.0f;
    cell.setParams(params);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));
    const Spectrum fullCurve = analyse(renderSine(cell, -40.0));

    REQUIRE(linear.fundamental > 0.0);
    CHECK(toDb(linear.fundamental / fullCurve.fundamental) < 0.1);
    CHECK(linear.thdPercent < 0.01);
}

TEST_CASE("Extreme drive through the engine stays finite and bounded") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.balance = 1.0f;
    params.global.thdColor = 1.0f;

    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, kBlock);
    engine.setGainCell(&cell);
    engine.setParams(params);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(15.0f));

    // +24 dBFS sine: finite input, far beyond the table's grid range.
    const double amplitude = std::pow(10.0, 24.0 / 20.0);
    std::vector<float> left(256);
    std::vector<float> right(256);
    for (int i = 0; i < 256; ++i) {
        const auto value = static_cast<float>(
            amplitude * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(i) / kRate));
        left[static_cast<std::size_t>(i)] = value;
        right[static_cast<std::size_t>(i)] = value;
    }
    float* channels[2] = {left.data(), right.data()};
    engine.process(channels, 2, 256);

    for (const float value : left) {
        REQUIRE(std::isfinite(value));
        REQUIRE(std::abs(value) < 100.0f);
    }
    for (const float value : right) {
        REQUIRE(std::isfinite(value));
    }
}

TEST_CASE("Color 100% does not cancel at extreme grid drive") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.thdColor = 1.0f;

    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);
    cell.setParams(params);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(15.0f));

    std::vector<float> left(8, 1.0e10f);
    std::vector<float> right(8, -1.0e10f);
    mesh_dsp::GainCellBlock block{};
    block.numSamples = 8;
    block.audio[0] = left.data();
    block.audio[1] = right.data();
    cell.process(block);

    for (const float value : left) {
        REQUIRE(std::isfinite(value));
    }
    REQUIRE(std::abs(left[0]) > 0.0f);
}
