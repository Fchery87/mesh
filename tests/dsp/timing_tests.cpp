#include <cmath>
#include <limits>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/timing_network.h"

namespace {

struct Times {
    double attackMs = 0.0;
    double releaseMs = 0.0;
    bool valid = false;
};

// Charges to a steady state, then releases, and measures 10-90% / 63.2%.
Times measure(const mesh_dsp::Ballistics& ballistics, double rate, double burstMs = -1.0,
              float target = 1.0f) {
    mesh_dsp::TimingNetwork network;
    network.prepare(rate, ballistics);

    const auto frames = static_cast<int>(rate);
    int first10 = -1;
    int first90 = -1;
    const int burstFrames = (burstMs > 0.0) ? static_cast<int>(rate * burstMs / 1000.0) : frames;
    for (int i = 0; i < burstFrames; ++i) {
        const float value = network.process(target);
        if ((first10 < 0) && (value >= 0.1f * target)) {
            first10 = i;
        }
        if ((first90 < 0) && (value >= 0.9f * target)) {
            first90 = i;
        }
    }
    if ((first10 < 0) || (first90 < 0)) {
        return {};
    }

    const float plateau = network.value();
    int releaseFrames = -1;
    for (int i = 0; i < static_cast<int>(rate * 60.0); ++i) {
        const float value = network.process(0.0f);
        if (value <= 0.368f * plateau) {
            releaseFrames = i;
            break;
        }
    }
    if (releaseFrames < 0) {
        return {};
    }

    Times times{};
    times.attackMs = static_cast<double>(first90 - first10) / rate * 1000.0;
    times.releaseMs = static_cast<double>(releaseFrames) / rate * 1000.0;
    times.valid = true;
    return times;
}

double relativeError(double measured, double target) {
    return std::abs(measured - target) / target;
}

void checkWithin(const char* label, double measured, double target, double tolerance) {
    INFO(label << ": measured " << measured << ", target " << target);
    REQUIRE(relativeError(measured, target) <= tolerance);
}

} // namespace

TEST_CASE("Fixed time constants hit the spec table within 10%") {
    const mesh_dsp::Ballistics expectations[] = {
        {0.2f, 300.0f, 0.0f},
        {0.2f, 800.0f, 0.0f},
        {0.4f, 2000.0f, 0.0f},
        {0.8f, 5000.0f, 0.0f},
    };
    for (const auto& expected : expectations) {
        const Times times = measure(expected, 48000.0);
        REQUIRE(times.valid);
        checkWithin("attack", times.attackMs, expected.attackMs, 0.10);
        checkWithin("release", times.releaseMs, expected.releaseMs, 0.10);
    }
}

TEST_CASE("VAR endpoints interpolate to the spec ranges") {
    struct VarCase {
        mesh_dsp::TimeConstant timeConstant;
        float minAttack;
        float maxAttack;
        float minRelease;
        float maxRelease;
    };
    const VarCase cases[] = {
        {mesh_dsp::TimeConstant::Var1, 0.1f, 4.5f, 30.0f, 1200.0f},
        {mesh_dsp::TimeConstant::Var2, 0.2f, 9.0f, 50.0f, 2400.0f},
        {mesh_dsp::TimeConstant::Var3, 0.4f, 18.0f, 110.0f, 4800.0f},
        {mesh_dsp::TimeConstant::Var4, 0.8f, 36.0f, 200.0f, 9600.0f},
    };
    for (const auto& item : cases) {
        const Times low = measure(mesh_dsp::ballisticsFor(item.timeConstant, 0.0f, 0.0f), 48000.0);
        const Times high = measure(mesh_dsp::ballisticsFor(item.timeConstant, 1.0f, 1.0f), 48000.0);
        REQUIRE(low.valid);
        REQUIRE(high.valid);
        checkWithin("VAR attack min", low.attackMs, item.minAttack, 0.10);
        checkWithin("VAR attack max", high.attackMs, item.maxAttack, 0.10);
        checkWithin("VAR release min", low.releaseMs, item.minRelease, 0.10);
        checkWithin("VAR release max", high.releaseMs, item.maxRelease, 0.10);
    }
}

TEST_CASE("Timing is invariant across sample rates") {
    const mesh_dsp::Ballistics ballistics{0.2f, 300.0f, 0.0f};
    const double reference = measure(ballistics, 48000.0).releaseMs;
    for (const double rate : {44100.0, 88200.0, 96000.0, 192000.0}) {
        const Times times = measure(ballistics, rate);
        REQUIRE(times.valid);
        checkWithin("rate release", times.releaseMs, reference, 0.03);
        checkWithin("rate attack", times.attackMs, 0.2, 0.10);
    }
}

TEST_CASE("Program-dependent release is at least twice as slow after a sustained burst") {
    for (const auto timeConstant : {mesh_dsp::TimeConstant::Rc5, mesh_dsp::TimeConstant::Rc6}) {
        const mesh_dsp::Ballistics ballistics = mesh_dsp::ballisticsFor(timeConstant);
        REQUIRE(ballistics.sustainedReleaseMs > ballistics.releaseMs);

        const Times shortBurst = measure(ballistics, 48000.0, 50.0, 12.0f);
        const Times sustained = measure(ballistics, 48000.0, 2000.0, 12.0f);
        const Times longBurst = measure(ballistics, 48000.0, 30000.0, 12.0f);
        REQUIRE(shortBurst.valid);
        REQUIRE(sustained.valid);
        REQUIRE(longBurst.valid);
        INFO("TC " << static_cast<int>(timeConstant) << " short " << shortBurst.releaseMs
                   << " ms, sustained " << sustained.releaseMs << " ms, long "
                   << longBurst.releaseMs << " ms (ceiling " << ballistics.sustainedReleaseMs
                   << ")");
        REQUIRE(sustained.releaseMs >= 2.0 * shortBurst.releaseMs);
        // A long burst must actually approach the table's "up to" ceiling, not
        // decay away mid-release.
        REQUIRE(longBurst.releaseMs >= 0.88 * ballistics.sustainedReleaseMs);
    }
}

TEST_CASE("Program history decays over silence instead of latching") {
    // Regression: a float bilinear pole at a multi-minute tau rounds to -1 and
    // becomes a pure integrator, so the history never discharged. Exercise a
    // sustained charge, a long silence, then a short burst whose release should
    // be much closer to the base rate than to the ceiling.
    constexpr double kRate = 48000.0;
    for (const auto timeConstant : {mesh_dsp::TimeConstant::Rc5, mesh_dsp::TimeConstant::Rc6}) {
        const mesh_dsp::Ballistics ballistics = mesh_dsp::ballisticsFor(timeConstant);
        mesh_dsp::TimingNetwork network;
        network.prepare(kRate, ballistics);

        const auto run = [&](double seconds, float value) {
            const int frames = static_cast<int>(kRate * seconds);
            for (int i = 0; i < frames; ++i) {
                network.process(value);
            }
        };
        run(30.0, 12.0f); // sustained program: history -> 1
        run(120.0, 0.0f); // silence gap: history must leak down
        run(0.05, 12.0f); // short burst: barely charges the history

        const float plateau = network.value();
        REQUIRE(plateau > 0.0f);
        int releaseFrames = -1;
        for (int i = 0; i < static_cast<int>(kRate * 60.0); ++i) {
            if (network.process(0.0f) <= 0.368f * plateau) {
                releaseFrames = i;
                break;
            }
        }
        REQUIRE(releaseFrames >= 0);
        const double releaseMs = releaseFrames / kRate * 1000.0;
        INFO("TC " << static_cast<int>(timeConstant) << " release after gap " << releaseMs
                   << " ms (ceiling " << ballistics.sustainedReleaseMs << ")");
        // Must be well below the frozen-program (ceiling) release, proving the
        // history actually decayed during the silence.
        REQUIRE(releaseMs < 0.85 * ballistics.sustainedReleaseMs);
    }
}

TEST_CASE("Silence decays to rest without sleeping") {
    mesh_dsp::TimingNetwork network;
    const mesh_dsp::Ballistics ballistics = mesh_dsp::ballisticsFor(mesh_dsp::TimeConstant::Rc1);
    network.prepare(48000.0, ballistics);

    for (int i = 0; i < 24000; ++i) {
        network.process(1.0f);
    }
    float previous = network.value();
    REQUIRE(previous > 0.9f);

    for (int i = 0; i < 48000 * 5; ++i) {
        const float value = network.process(0.0f);
        REQUIRE(value <= previous + 1.0e-7f);
        previous = value;
    }
    REQUIRE(previous < 1.0e-4f);
}

TEST_CASE("Reset returns the network to rest") {
    mesh_dsp::TimingNetwork network;
    network.prepare(48000.0, mesh_dsp::ballisticsFor(mesh_dsp::TimeConstant::Rc1));
    for (int i = 0; i < 1000; ++i) {
        network.process(1.0f);
    }
    network.reset();
    REQUIRE(network.value() == 0.0f);
    REQUIRE(network.process(0.0f) < 1.0e-6f);
}

TEST_CASE("Non-finite targets do not produce non-finite state") {
    mesh_dsp::TimingNetwork network;
    network.prepare(48000.0, mesh_dsp::ballisticsFor(mesh_dsp::TimeConstant::Rc6));
    network.process(std::numeric_limits<float>::quiet_NaN());
    network.process(std::numeric_limits<float>::infinity());
    network.process(-1.0e30f);
    REQUIRE(std::isfinite(network.value()));
    REQUIRE(network.value() >= 0.0f);
}
