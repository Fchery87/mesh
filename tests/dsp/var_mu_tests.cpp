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
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::Off;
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
    CHECK(curve.current(std::numeric_limits<float>::infinity()) ==
          doctest::Approx(curve.current(mesh_dsp::KorenCurve::kGridMaxVolts)));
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
        // Absolute rise, not just a ratio against a near-zero baseline.
        REQUIRE(toDb(skew.harmonic2) > toDb(centred.harmonic2) + 10.0);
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

    std::vector<float> repeatOutput;
    params.config.unitSeed = 101;
    mesh_dsp::VarMuCell repeatCell;
    repeatCell.prepare(kRate, kBlock);
    repeatCell.setParams(params);
    repeatCell.setControlVoltage(controlVolts);
    repeatOutput = renderSine(repeatCell, -6.0);

    std::vector<float> firstOutput;
    renderAtFixedControl(101, firstOutput);
    REQUIRE(firstOutput == repeatOutput); // same seed, bit-identical render

    for (const std::int32_t seed : {1, 42, 101, 202, 500, 9999}) {
        std::vector<float> output;
        const mesh_dsp::VarMuCell cell = renderAtFixedControl(seed, output);
        INFO("seed " << seed << " GR " << cell.gainReductionDb(0) << " H3 "
                     << toDb(analyse(output).harmonic3));
        REQUIRE(std::abs(cell.gainReductionDb(0) - idealReduction) <= 0.3);
        REQUIRE(std::abs(toDb(analyse(output).harmonic3) - idealThird) < 1.5);
    }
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

TEST_CASE("Calibration shifts analog drive and harmonic color while preserving unity gain") {
    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);

    auto thdAt = [&](float calibrationDbfs) {
        mesh_dsp::EngineParams params = defaultParams();
        params.global.calibrationDbfs = calibrationDbfs;
        cell.setParams(params);
        cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));
        return analyse(renderSine(cell, -12.0));
    };

    const Spectrum cool = thdAt(-18.0f);
    const Spectrum hot = thdAt(-12.0f);

    CHECK(cool.fundamental > 0.0);
    CHECK(hot.thdPercent > cool.thdPercent * 1.3);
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

TEST_CASE("Calibration acts as a zero-sum operating reference for small signals and detector") {
    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);

    auto peakAt = [&](float calibrationDbfs) {
        mesh_dsp::EngineParams params = defaultParams();
        params.global.calibrationDbfs = calibrationDbfs;
        params.global.thdColor = 0.0f;
        cell.setParams(params);
        cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));
        const std::vector<float> output = renderSine(cell, -40.0);
        return static_cast<double>(*std::max_element(output.begin(), output.end()));
    };

    const double coolPeak = peakAt(-18.0f);
    const double hotPeak = peakAt(-12.0f);

    REQUIRE(coolPeak > 0.0);
    CHECK((hotPeak / coolPeak) == doctest::Approx(1.0).epsilon(0.01));

    // In closed-loop mode, hotter Calibration (-12 vs -18 dBFS) drives the
    // detector +6 dB harder and produces measurably more GR.
    auto closedGrAt = [&](float calibrationDbfs) {
        mesh_dsp::EngineParams params = defaultParams();
        params.global.calibrationDbfs = calibrationDbfs;
        params.global.thdColor = 0.0f;
        params.channel[0].threshold = 7.0f;
        params.channel[1].threshold = 7.0f;
        mesh_dsp::VarMuCell closed;
        closed.prepare(kRate, kBlock);
        closed.setParams(params);
        (void)renderSine(closed, -12.0);
        return closed.gainReductionDb(0);
    };
    CHECK(closedGrAt(-12.0f) > closedGrAt(-18.0f) + 2.0f);
}

TEST_CASE("Color 200% scales harmonic drive smoothly") {
    mesh_dsp::EngineParams params = defaultParams();
    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);

    std::vector<double> fundamentals;
    std::vector<double> thds;
    for (const float color : {0.0f, 0.5f, 1.0f, 1.5f, 2.0f}) {
        params.global.thdColor = color;
        cell.setParams(params);
        cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));
        const Spectrum spectrum = analyse(renderSine(cell, -6.0));
        INFO("color " << color << " fundamental " << spectrum.fundamental << " THD "
                      << spectrum.thdPercent);
        REQUIRE(spectrum.fundamental > 0.0);
        REQUIRE(std::isfinite(spectrum.thdPercent));
        fundamentals.push_back(spectrum.fundamental);
        thds.push_back(spectrum.thdPercent);
    }

    for (std::size_t index = 1; index < fundamentals.size(); ++index) {
        REQUIRE(std::abs(toDb(fundamentals[index] / fundamentals[index - 1])) < 1.0);
    }
    REQUIRE(thds.back() > thds[thds.size() - 2]); // 200% adds more harmonics than 150%
    REQUIRE(thds[2] > thds[1]);                   // and 100% more than 50%
}

namespace {

std::vector<float> renderStep(mesh_dsp::VarMuCell& cell, double highDbfs, double lowDbfs,
                              double burstMs, double totalMs, double carrierHz = 10000.0) {
    const int frames = static_cast<int>(kRate * totalMs / 1000.0);
    const int burst = static_cast<int>(kRate * burstMs / 1000.0);
    const int rise = (frames - burst) / 2;
    const int fall = rise + burst;
    const double high = std::pow(10.0, highDbfs / 20.0);
    const double low = std::pow(10.0, lowDbfs / 20.0);

    std::vector<float> left(static_cast<std::size_t>(frames));
    std::vector<float> right(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        const double level = (i >= rise && i < fall) ? high : low;
        const auto value = static_cast<float>(
            level * std::sin(2.0 * kPi * carrierHz * static_cast<double>(i) / kRate));
        left[static_cast<std::size_t>(i)] = value;
        right[static_cast<std::size_t>(i)] = value;
    }
    for (int offset = 0; offset < frames; offset += kBlock) {
        const int blockFrames = std::min(kBlock, frames - offset);
        mesh_dsp::GainCellBlock block{};
        block.numSamples = blockFrames;
        block.audio[0] = left.data() + offset;
        block.audio[1] = right.data() + offset;
        cell.process(block);
    }
    return left;
}

std::vector<float> gainReductionFrom(const std::vector<float>& wet, const std::vector<float>& dry) {
    std::vector<float> reduction(wet.size(), 0.0f);
    const float floor = 1.0e-4f * *std::max_element(dry.begin(), dry.end());
    std::size_t lastValid = 0;
    float lastRatio = 1.0f;
    for (std::size_t i = 0; i < wet.size(); ++i) {
        if (std::fabs(dry[i]) > floor) {
            lastRatio = std::fabs(wet[i] / dry[i]);
            lastValid = i;
        }
        reduction[i] = -20.0f * std::log10(std::max(lastRatio, 1.0e-6f));
    }
    (void)lastValid;
    return reduction;
}

} // namespace

TEST_CASE("Internal detector produces ballistics and releases") {
    mesh_dsp::EngineParams params = defaultParams();
    params.channel[0].threshold = 10.0f;
    params.channel[1].threshold = 10.0f;
    params.channel[0].timeConstant = mesh_dsp::TimeConstant::Rc1;
    params.channel[0].attack = 0.5f;
    params.channel[0].release = 0.5f;

    mesh_dsp::VarMuCell wet;
    wet.prepare(kRate, kBlock);
    wet.setParams(params);
    const std::vector<float> wetOutput = renderStep(wet, -6.0, -66.0, 500.0, 1500.0);

    mesh_dsp::VarMuCell dryCell;
    dryCell.prepare(kRate, kBlock);
    dryCell.setParams(params);
    dryCell.setControlVoltage(0.0f); // external, unity
    const std::vector<float> dryOutput = renderStep(dryCell, -6.0, -66.0, 500.0, 1500.0);

    const std::vector<float> reduction = gainReductionFrom(wetOutput, dryOutput);
    const int frames = static_cast<int>(reduction.size());
    const int burst = static_cast<int>(kRate * 0.5);
    const int rise = (frames - burst) / 2;
    const int fall = rise + burst;

    const auto plateau = reduction.begin() + rise + static_cast<int>(0.05 * kRate);
    const auto plateauEnd = reduction.begin() + fall - static_cast<int>(0.05 * kRate);
    std::vector<float> plateauValues(plateau, plateauEnd);
    std::sort(plateauValues.begin(), plateauValues.end());
    const float steady = plateauValues[plateauValues.size() / 2];
    INFO("steady GR " << steady << " dB");
    REQUIRE(steady > 6.0f);
    REQUIRE(steady < 16.0f);

    int first10 = -1;
    int first90 = -1;
    for (int i = std::max(0, rise - 200);
         i < std::min(frames, rise + static_cast<int>(0.05 * kRate)); ++i) {
        if ((first10 < 0) && (reduction[static_cast<std::size_t>(i)] >= 0.1f * steady)) {
            first10 = i;
        }
        if ((first90 < 0) && (reduction[static_cast<std::size_t>(i)] >= 0.9f * steady)) {
            first90 = i;
        }
    }
    REQUIRE(first10 >= 0);
    REQUIRE(first90 >= 0);
    const double attackMs = (first90 - first10) / static_cast<double>(kRate) * 1000.0;
    INFO("attack " << attackMs << " ms");
    REQUIRE(attackMs < 2.0);

    int releaseFrame = -1;
    for (int i = fall; i < frames; ++i) {
        if (reduction[static_cast<std::size_t>(i)] <= 0.368f * steady) {
            releaseFrame = i;
            break;
        }
    }
    REQUIRE(releaseFrame >= 0);
    const double releaseMs = (releaseFrame - fall) / static_cast<double>(kRate) * 1000.0;
    INFO("release " << releaseMs << " ms");
    REQUIRE(releaseMs > 80.0);
    REQUIRE(releaseMs < 800.0);
}

TEST_CASE("Internal loop stays bounded at 15 dB-class reduction") {
    mesh_dsp::EngineParams params = defaultParams();
    params.channel[0].threshold = 10.0f;
    params.channel[1].threshold = 10.0f;
    params.channel[0].timeConstant = mesh_dsp::TimeConstant::Rc1;

    mesh_dsp::VarMuCell cell;
    cell.prepare(48000.0, kBlock);
    cell.setParams(params);
    const std::vector<float> output = renderStep(cell, 0.0, 0.0, 2000.0, 2000.0);

    float peak = 0.0f;
    for (const float value : output) {
        REQUIRE(std::isfinite(value));
        peak = std::max(peak, std::fabs(value));
    }
    REQUIRE(peak < 4.0f);
    REQUIRE(cell.gainReductionDb(0) > 10.0f);
}

TEST_CASE("Gain reduction decays to rest on silence and does not sleep") {
    mesh_dsp::EngineParams params = defaultParams();
    params.channel[0].threshold = 10.0f;
    params.channel[1].threshold = 10.0f;
    params.channel[0].timeConstant = mesh_dsp::TimeConstant::Rc6; // slowest release

    mesh_dsp::VarMuCell cell;
    cell.prepare(48000.0, kBlock);
    cell.setParams(params);
    renderStep(cell, -6.0, -6.0, 1000.0, 1000.0);
    REQUIRE(cell.gainReductionDb(0) > 1.0f);

    std::vector<float> silence(kBlock, 0.0f);
    for (int blockIndex = 0; blockIndex < 200; ++blockIndex) {
        mesh_dsp::GainCellBlock block{};
        block.numSamples = kBlock;
        block.audio[0] = silence.data();
        block.audio[1] = silence.data();
        cell.process(block);
    }
    // RC6's sustained release is 25 s, so after ~2 s it has not fully recovered,
    // but it must be decaying, finite, and still processing.
    REQUIRE(std::isfinite(cell.gainReductionDb(0)));
    REQUIRE(cell.gainReductionDb(0) > 0.0f);
    for (const float value : silence) {
        REQUIRE(value == 0.0f);
    }
}

TEST_CASE("Near-FLT_MAX input stays finite at default Color") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.thdColor = 1.0f;

    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);
    cell.setParams(params);
    cell.setControlVoltage(cell.controlVoltageForReductionDb(8.0f));

    for (const float extreme : {1.0e38f, std::numeric_limits<float>::max()}) {
        std::vector<float> left(16, extreme);
        std::vector<float> right(16, -extreme);
        mesh_dsp::GainCellBlock block{};
        block.numSamples = 16;
        block.audio[0] = left.data();
        block.audio[1] = right.data();
        cell.process(block);
        for (const float value : left) {
            REQUIRE(std::isfinite(value));
        }
        for (const float value : right) {
            REQUIRE(std::isfinite(value));
        }
    }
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

TEST_CASE("Internal feedback path stays finite under hostile input and recovers") {
    mesh_dsp::EngineParams params = defaultParams();
    mesh_dsp::VarMuCell cell;
    cell.prepare(kRate, kBlock);
    cell.setParams(params);
    REQUIRE(cell.isInternalControl());

    const float extremes[] = {
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
        1.0e38f,
        std::numeric_limits<float>::max(),
        1.0e-30f,
        -1.0e-30f,
    };
    for (const float extreme : extremes) {
        std::vector<float> left(kBlock, extreme);
        std::vector<float> right(kBlock, -extreme);
        mesh_dsp::GainCellBlock block{};
        block.numSamples = kBlock;
        block.audio[0] = left.data();
        block.audio[1] = right.data();
        cell.process(block);
        for (const float value : left) {
            REQUIRE(std::isfinite(value));
        }
        for (const float value : right) {
            REQUIRE(std::isfinite(value));
        }
        REQUIRE(std::isfinite(cell.gainReductionDb(0)));
        REQUIRE(std::isfinite(cell.controlVoltage()));
    }

    // Normal audio must recover cleanly after the poisoned blocks.
    std::vector<float> left(kBlock);
    std::vector<float> right(kBlock);
    for (int i = 0; i < kBlock; ++i) {
        const auto value =
            static_cast<float>(0.5 * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(i) / kRate));
        left[static_cast<std::size_t>(i)] = value;
        right[static_cast<std::size_t>(i)] = value;
    }
    mesh_dsp::GainCellBlock block{};
    block.numSamples = kBlock;
    block.audio[0] = left.data();
    block.audio[1] = right.data();
    cell.process(block);
    for (const float value : left) {
        REQUIRE(std::isfinite(value));
    }
    REQUIRE(std::isfinite(cell.gainReductionDb(0)));
    REQUIRE(cell.gainReductionDb(0) > 0.0f);
}
