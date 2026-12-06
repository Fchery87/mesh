#include <algorithm>
#include <cmath>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/timing_network.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr int kRate = 96000;
constexpr int kBlock = 512;
constexpr double kPi = 3.14159265358979323846;

mesh_dsp::EngineParams paramsFor(mesh_dsp::TimeConstant timeConstant, float attackNorm = 0.5f,
                                 float releaseNorm = 0.5f) {
    mesh_dsp::EngineParams params;
    params.global.calibrationDbfs = -18.0f;
    params.global.thdColor = 0.0f;
    for (auto& channel : params.channel) {
        channel.bias = 5.0f;
        channel.threshold = 10.0f;
        channel.timeConstant = timeConstant;
        channel.attack = attackNorm;
        channel.release = releaseNorm;
    }
    return params;
}

// Renders the step and returns the cell's per-sample gain reduction. The block
// size is 1 so the reported GR is sampled every frame: the cell's control state
// is the spec's "GR" metric, free of carrier- and Color-derived ratio ripple.
std::vector<float> renderReduction(mesh_dsp::VarMuCell& cell, int rate, double highDbfs,
                                   double lowDbfs, double burstMs, double totalMs) {
    const int frames = static_cast<int>(rate * totalMs / 1000.0);
    const int burst = static_cast<int>(rate * burstMs / 1000.0);
    const int rise = (frames - burst) / 2;
    const int fall = rise + burst;
    const double high = std::pow(10.0, highDbfs / 20.0);
    const double low = std::pow(10.0, lowDbfs / 20.0);

    std::vector<float> left(static_cast<std::size_t>(frames));
    std::vector<float> right(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        const double level = (i >= rise && i < fall) ? high : low;
        const auto value = static_cast<float>(
            level * std::sin(2.0 * kPi * 10000.0 * static_cast<double>(i) / rate));
        left[static_cast<std::size_t>(i)] = value;
        right[static_cast<std::size_t>(i)] = value;
    }

    std::vector<float> reduction(static_cast<std::size_t>(frames));
    for (int offset = 0; offset < frames; ++offset) {
        mesh_dsp::GainCellBlock block{};
        block.numSamples = 1;
        block.audio[0] = left.data() + offset;
        block.audio[1] = right.data() + offset;
        cell.process(block);
        reduction[static_cast<std::size_t>(offset)] = cell.gainReductionDb(0);
    }
    return reduction;
}

struct Measured {
    double attackMs = 0.0;
    double releaseMs = 0.0;
    double steadyDb = 0.0;
    bool valid = false;
};

Measured measureBallistics(mesh_dsp::TimeConstant timeConstant, float attackNorm, float releaseNorm,
                           double burstMs = 300.0, int rate = kRate) {
    mesh_dsp::EngineParams params = paramsFor(timeConstant, attackNorm, releaseNorm);
    const mesh_dsp::Ballistics ballistics =
        mesh_dsp::ballisticsFor(timeConstant, attackNorm, releaseNorm);
    const double totalMs =
        std::max(2000.0, 4.0 * static_cast<double>(ballistics.releaseMs)) + burstMs + 200.0;

    mesh_dsp::VarMuCell cell;
    cell.prepare(rate, kBlock);
    cell.setParams(params);
    const std::vector<float> reduction = renderReduction(cell, rate, -3.0, -66.0, burstMs, totalMs);

    const int frames = static_cast<int>(reduction.size());
    const int burst = static_cast<int>(rate * burstMs / 1000.0);
    const int rise = (frames - burst) / 2;
    const int fall = rise + burst;

    const int margin = std::max(1, std::min(static_cast<int>(0.05 * rate), burst / 4));
    std::vector<float> plateau(reduction.begin() + rise + margin,
                               reduction.begin() + fall - margin);
    if (plateau.empty()) {
        return {};
    }
    std::sort(plateau.begin(), plateau.end());
    const float steady = plateau[plateau.size() / 2];
    if (steady < 0.5f) {
        return {};
    }

    // Sub-sample crossings: the reduction is sampled every frame, so
    // interpolate between the bracketing frames to remove the sample-grid
    // quantization from the 10-90% / 63.2% times.
    const auto risingCrossing = [&](int start, int end, float threshold) -> double {
        start = std::max(0, start);
        end = std::min(frames, end);
        for (int i = std::max(1, start); i < end; ++i) {
            const float previous = reduction[static_cast<std::size_t>(i - 1)];
            const float current = reduction[static_cast<std::size_t>(i)];
            if (current >= threshold) {
                const float span = current - previous;
                const double fraction =
                    (span > 1.0e-9f) ? (static_cast<double>(threshold - previous) / span) : 0.0;
                return static_cast<double>(i - 1) + std::clamp(fraction, 0.0, 1.0);
            }
        }
        return -1.0;
    };
    const auto fallingCrossing = [&](int start, int end, float threshold) -> double {
        start = std::max(0, start);
        end = std::min(frames, end);
        for (int i = std::max(1, start); i < end; ++i) {
            const float previous = reduction[static_cast<std::size_t>(i - 1)];
            const float current = reduction[static_cast<std::size_t>(i)];
            if (current <= threshold) {
                const float span = previous - current;
                const double fraction =
                    (span > 1.0e-9f) ? (static_cast<double>(previous - threshold) / span) : 0.0;
                return static_cast<double>(i - 1) + std::clamp(fraction, 0.0, 1.0);
            }
        }
        return -1.0;
    };

    const int attackEnd = rise + static_cast<int>(0.1 * rate);
    const double first10 =
        risingCrossing(rise - static_cast<int>(0.002 * rate), attackEnd, 0.1f * steady);
    const double first90 =
        risingCrossing(rise - static_cast<int>(0.002 * rate), attackEnd, 0.9f * steady);
    const double releaseFrame = fallingCrossing(fall, frames, 0.368f * steady);
    if ((first10 < 0.0) || (first90 < 0.0) || (releaseFrame < 0.0)) {
        return {};
    }

    Measured measured{};
    measured.attackMs = (first90 - first10) / static_cast<double>(rate) * 1000.0;
    measured.releaseMs = (releaseFrame - fall) / static_cast<double>(rate) * 1000.0;
    measured.steadyDb = steady;
    measured.valid = true;
    return measured;
}

void checkRow(mesh_dsp::TimeConstant timeConstant, float attackNorm, float releaseNorm,
              double burstMs = 300.0) {
    const mesh_dsp::Ballistics target =
        mesh_dsp::ballisticsFor(timeConstant, attackNorm, releaseNorm);
    const Measured measured = measureBallistics(timeConstant, attackNorm, releaseNorm, burstMs);
    INFO("TC " << static_cast<int>(timeConstant) << " steady " << measured.steadyDb
               << " dB, attack " << measured.attackMs << " ms (target " << target.attackMs
               << "), release " << measured.releaseMs << " ms (target " << target.releaseMs << ")");
    REQUIRE(measured.valid);
    CHECK(std::abs(measured.attackMs - target.attackMs) / target.attackMs <= 0.10);
    CHECK(std::abs(measured.releaseMs - target.releaseMs) / target.releaseMs <= 0.10);
}

} // namespace

TEST_CASE("End-to-end gain-reduction ballistics match the table") {
    checkRow(mesh_dsp::TimeConstant::Rc1, 0.5f, 0.5f);
    checkRow(mesh_dsp::TimeConstant::Rc2, 0.5f, 0.5f);
    checkRow(mesh_dsp::TimeConstant::Rc3, 0.5f, 0.5f);
    checkRow(mesh_dsp::TimeConstant::Rc4, 0.5f, 0.5f);
    checkRow(mesh_dsp::TimeConstant::Rc5, 0.5f, 0.5f, 50.0);
    checkRow(mesh_dsp::TimeConstant::Rc6, 0.5f, 0.5f, 50.0);
}

TEST_CASE("End-to-end VAR endpoints match the table") {
    // The 0.1 ms endpoint sits at the 10 kHz probe's resolution: its rectified
    // envelope spans about one carrier cycle, so the crossing is interpolated
    // between frames. The timing network verifies 0.1 ms exactly in
    // timing_tests.cpp; this test confirms the closed loop tracks it.
    checkRow(mesh_dsp::TimeConstant::Var1, 0.0f, 0.0f);
    checkRow(mesh_dsp::TimeConstant::Var1, 1.0f, 1.0f);
    checkRow(mesh_dsp::TimeConstant::Var2, 0.0f, 0.0f);
    checkRow(mesh_dsp::TimeConstant::Var2, 1.0f, 1.0f);
    checkRow(mesh_dsp::TimeConstant::Var3, 0.0f, 0.0f);
    checkRow(mesh_dsp::TimeConstant::Var3, 1.0f, 1.0f);
    checkRow(mesh_dsp::TimeConstant::Var4, 0.0f, 0.0f);
    checkRow(mesh_dsp::TimeConstant::Var4, 1.0f, 1.0f);
}

TEST_CASE("Closed-loop attack above 2x is characterized, not calibrated") {
    // The spec's Time Constant Target Table is defined at 48 kHz with 2x
    // oversampling (96 kHz), which the tests above verify exactly. At 4x and 8x
    // the peak detector samples the 10 kHz probe more densely and the closed
    // loop attacks slower. The timing network itself is rate-invariant
    // (timing_tests.cpp). The table stays authoritative at 2x; this test bounds
    // the higher-rate gap so a regression is caught. Ticket 07/08's offline
    // render-mode work owns a full 4x/8x re-calibration.
    const mesh_dsp::Ballistics target = mesh_dsp::ballisticsFor(mesh_dsp::TimeConstant::Rc1);
    for (const int rate : {192000, 384000}) {
        const Measured measured =
            measureBallistics(mesh_dsp::TimeConstant::Rc1, 0.5f, 0.5f, 300.0, rate);
        INFO(rate << " Hz RC1 attack " << measured.attackMs << " ms (target " << target.attackMs
                  << ")");
        REQUIRE(measured.valid);
        REQUIRE(measured.attackMs > 0.9 * target.attackMs);
        REQUIRE(measured.attackMs < 1.6 * target.attackMs);
        // Release is rate-invariant and must still hold.
        REQUIRE(std::abs(measured.releaseMs - target.releaseMs) / target.releaseMs <= 0.10);
    }
}
