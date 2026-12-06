#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

mesh_dsp::EngineParams benchParams() {
    mesh_dsp::EngineParams params;
    params.global.calibrationDbfs = -18.0f;
    // The spec's CPU workload is the linear operating point (Color 0), where
    // the ballistics and parallel criteria are defined. Color 100% adds the
    // optional transformer/output coloration; that cost is measured separately.
    params.global.thdColor = 0.0f;
    params.global.mix = 1.0f;
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::X2;
    params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;
    for (auto& channel : params.channel) {
        channel.bias = 5.0f;
        channel.threshold = 10.0f;
        channel.timeConstant = mesh_dsp::TimeConstant::Rc1;
    }
    return params;
}

double medianSeconds(std::vector<double>& values) {
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

} // namespace

TEST_CASE("CPU breakdown probe") {
    constexpr int rate = 48000;
    constexpr int blockSize = 512;
    constexpr double audioSeconds = 1.0;
    const int frames = static_cast<int>(rate * audioSeconds);

    std::vector<float> source(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        source[static_cast<std::size_t>(i)] =
            static_cast<float>(0.35 * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(i) / rate));
    }

    const auto measure = [&](mesh_dsp::OversamplingFactor factor, float color, bool withCell,
                             bool external) {
        mesh_dsp::EngineParams params = benchParams();
        params.config.liveOversampling = factor;
        params.global.thdColor = color;
        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        engine.prepare(rate, blockSize);
        engine.setParams(params);
        if (withCell) {
            engine.setGainCell(&cell);
            if (external) {
                cell.setControlVoltage(0.0f);
            }
        }
        std::vector<float> left(static_cast<std::size_t>(frames));
        std::vector<float> right(static_cast<std::size_t>(frames));
        const auto run = [&]() {
            std::copy(source.begin(), source.end(), left.begin());
            std::copy(source.begin(), source.end(), right.begin());
            for (int offset = 0; offset < frames; offset += blockSize) {
                const int count = std::min(blockSize, frames - offset);
                float* channels[2] = {left.data() + offset, right.data() + offset};
                engine.process(channels, 2, count);
            }
        };
        run();
        std::vector<double> seconds;
        for (int i = 0; i < 5; ++i) {
            const auto start = std::chrono::steady_clock::now();
            run();
            seconds.push_back(
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        }
        return (medianSeconds(seconds) / audioSeconds) * 100.0;
    };

    INFO("Off Color0 no cell: " << measure(mesh_dsp::OversamplingFactor::Off, 0.0f, false, false));
    INFO(
        "X2 min Color0 no cell: " << measure(mesh_dsp::OversamplingFactor::X2, 0.0f, false, false));
    INFO("X2 min Color0 cell internal: " << measure(mesh_dsp::OversamplingFactor::X2, 0.0f, true,
                                                    false));
    INFO("X2 min Color0 cell external: " << measure(mesh_dsp::OversamplingFactor::X2, 0.0f, true,
                                                    true));
    INFO("X2 min Color1 cell internal: " << measure(mesh_dsp::OversamplingFactor::X2, 1.0f, true,
                                                    false));
    INFO("X2 min Color1 cell external: " << measure(mesh_dsp::OversamplingFactor::X2, 1.0f, true,
                                                    true));
    REQUIRE(true);
}

TEST_CASE("Release CPU budget: 10 s stereo 48 kHz 2x Min-Phase at <= 1% real time") {
    constexpr int rate = 48000;
    constexpr int blockSize = 512;
    constexpr double audioSeconds = 10.0;
    const int frames = static_cast<int>(rate * audioSeconds);
    const int blockCount = (frames + blockSize - 1) / blockSize;

    std::vector<float> source(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        source[static_cast<std::size_t>(i)] =
            static_cast<float>(0.35 * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(i) / rate));
    }

    mesh_dsp::EngineParams params = benchParams();
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(rate, blockSize);
    engine.setParams(params);
    engine.setGainCell(&cell);

    std::vector<float> left(static_cast<std::size_t>(frames));
    std::vector<float> right(static_cast<std::size_t>(frames));

    const auto runOnce = [&]() {
        std::copy(source.begin(), source.end(), left.begin());
        std::copy(source.begin(), source.end(), right.begin());
        for (int block = 0; block < blockCount; ++block) {
            const int offset = block * blockSize;
            const int count = std::min(blockSize, frames - offset);
            float* channels[2] = {left.data() + offset, right.data() + offset};
            engine.process(channels, 2, count);
        }
    };

    // Warm up tables, caches and the detector.
    runOnce();
    runOnce();

    std::vector<double> seconds;
    seconds.reserve(10);
    for (int run = 0; run < 10; ++run) {
        const auto start = std::chrono::steady_clock::now();
        runOnce();
        const auto finish = std::chrono::steady_clock::now();
        seconds.push_back(std::chrono::duration<double>(finish - start).count());
    }

    const double median = medianSeconds(seconds);
    const double percentOfRealTime = (median / audioSeconds) * 100.0;
    INFO("median " << median << " s for " << audioSeconds << " s audio = " << percentOfRealTime
                   << "% real time; steady GR " << cell.gainReductionDb(0) << " dB");

    REQUIRE(cell.gainReductionDb(0) > 0.0f);
#if defined(NDEBUG)
    REQUIRE(percentOfRealTime <= 1.0);
#endif
}

TEST_CASE("Full analog chain CPU is measured at Color 100%") {
    constexpr int rate = 48000;
    constexpr int blockSize = 512;
    constexpr double audioSeconds = 2.0;
    const int frames = static_cast<int>(rate * audioSeconds);
    const int blockCount = (frames + blockSize - 1) / blockSize;

    std::vector<float> source(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        source[static_cast<std::size_t>(i)] =
            static_cast<float>(0.35 * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(i) / rate));
    }

    mesh_dsp::EngineParams params = benchParams();
    params.global.thdColor = 1.0f;
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(rate, blockSize);
    engine.setParams(params);
    engine.setGainCell(&cell);

    std::vector<float> left(static_cast<std::size_t>(frames));
    std::vector<float> right(static_cast<std::size_t>(frames));
    const auto runOnce = [&]() {
        std::copy(source.begin(), source.end(), left.begin());
        std::copy(source.begin(), source.end(), right.begin());
        for (int block = 0; block < blockCount; ++block) {
            const int offset = block * blockSize;
            const int count = std::min(blockSize, frames - offset);
            float* channels[2] = {left.data() + offset, right.data() + offset};
            engine.process(channels, 2, count);
        }
    };
    runOnce();
    std::vector<double> seconds;
    for (int run = 0; run < 5; ++run) {
        const auto start = std::chrono::steady_clock::now();
        runOnce();
        seconds.push_back(
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    }
    const double percentOfRealTime = (medianSeconds(seconds) / audioSeconds) * 100.0;
    INFO("Color 100% chain: " << percentOfRealTime << "% real time");
#if defined(NDEBUG)
    REQUIRE(percentOfRealTime < 2.5); // regression guard; core budget is the 1% gate
#endif
}
