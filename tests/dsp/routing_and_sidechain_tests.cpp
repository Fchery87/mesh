#include <algorithm>
#include <cmath>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRate = 48000;

mesh_dsp::EngineParams baseParams() {
    mesh_dsp::EngineParams params;
    params.global.calibrationDbfs = -18.0f;
    params.global.thdColor = 0.0f; // isolate routing/detector from the tone chain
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

std::vector<float> tone(int frames, double amplitude, double frequency) {
    std::vector<float> values(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        values[static_cast<std::size_t>(i)] =
            static_cast<float>(amplitude * std::sin((2.0 * kPi * frequency * i) / kRate));
    }
    return values;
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

void render(mesh_dsp::MeshEngine& engine, std::vector<float>& left, std::vector<float>& right,
            const std::vector<float>* sideLeft, const std::vector<float>* sideRight,
            int blockSize) {
    const int frames = static_cast<int>(left.size());
    for (int offset = 0; offset < frames; offset += blockSize) {
        const int count = std::min(blockSize, frames - offset);
        float* channels[2] = {left.data() + offset, right.data() + offset};
        const float* sidechain[2] = {sideLeft != nullptr ? sideLeft->data() + offset : nullptr,
                                     sideRight != nullptr ? sideRight->data() + offset : nullptr};
        engine.processWithSidechain(channels, 2, sidechain, 2, count);
    }
}

double settledReduction(mesh_dsp::VarMuCell& cell, mesh_dsp::MeshEngine& engine,
                        const mesh_dsp::EngineParams& params, const std::vector<float>& main,
                        const std::vector<float>& sideLeft, const std::vector<float>& sideRight) {
    engine.prepare(kRate, 256);
    engine.setParams(params);
    engine.setGainCell(&cell);
    std::vector<float> left = main;
    std::vector<float> right = main;
    render(engine, left, right, &sideLeft, &sideRight, 256);
    return cell.gainReductionDb(0);
}

} // namespace

TEST_CASE("Sidechain HPF at 200 Hz removes the 60 Hz key and recovers GR") {
    constexpr int frames = kRate;
    const mesh_dsp::EngineParams params = baseParams();
    const std::vector<float> quiet = tone(frames, 0.01, 1000.0);
    const std::vector<float> key = [&]() {
        std::vector<float> values = tone(frames, 1.0, 60.0);         // 0 dBFS low key
        const std::vector<float> high = tone(frames, 0.125, 1000.0); // -18 dBFS probe
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] += high[i];
        }
        return values;
    }();

    mesh_dsp::EngineParams offParams = params;
    offParams.global.source = mesh_dsp::SidechainSource::External;
    offParams.channel[0].threshold = 9.0f;
    mesh_dsp::VarMuCell offCell;
    mesh_dsp::MeshEngine offEngine;
    const double offGr = settledReduction(offCell, offEngine, offParams, quiet, key, key);

    mesh_dsp::EngineParams onParams = offParams;
    onParams.global.sidechainHpfHz = 200.0f;
    mesh_dsp::VarMuCell onCell;
    mesh_dsp::MeshEngine onEngine;
    const double onGr = settledReduction(onCell, onEngine, onParams, quiet, key, key);

    INFO("HPF off " << offGr << " dB, HPF 200 Hz " << onGr << " dB");
    REQUIRE(offGr > 12.0);
    REQUIRE(offGr - onGr > 12.0);
}

TEST_CASE("Sidechain tilt raises 5 kHz GR and lowers 200 Hz GR") {
    constexpr int frames = kRate;
    const mesh_dsp::EngineParams params = baseParams();
    const std::vector<float> quiet = tone(frames, 0.01, 1000.0);

    const auto measure = [&](double frequency, float tiltDb) {
        mesh_dsp::EngineParams p = params;
        p.global.source = mesh_dsp::SidechainSource::External;
        p.global.sidechainTiltDb = tiltDb;
        p.channel[0].threshold = 8.0f;
        const std::vector<float> key = tone(frames, 0.5, frequency);
        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        return settledReduction(cell, engine, p, quiet, key, key);
    };

    const double lowAtMinus = measure(200.0, -6.0f);
    const double lowAtPlus = measure(200.0, 6.0f);
    const double highAtMinus = measure(5000.0, -6.0f);
    const double highAtPlus = measure(5000.0, 6.0f);
    INFO("200 Hz: -6 " << lowAtMinus << " +6 " << lowAtPlus << "; 5 kHz: -6 " << highAtMinus
                       << " +6 " << highAtPlus);
    REQUIRE(highAtPlus > highAtMinus);
    REQUIRE(lowAtPlus < lowAtMinus);
}

TEST_CASE("M/S Link 0 gives independent Mid and Side gain reduction") {
    constexpr int frames = kRate;
    mesh_dsp::EngineParams params = baseParams();
    params.global.topology = mesh_dsp::StereoTopology::MidSide;
    params.global.detectorLink = 0.0f;
    params.channel[0].threshold = 5.0f;
    params.channel[1].threshold = 5.0f;

    const std::vector<float> mid = tone(frames, 0.6, 200.0); // L == R -> Mid only
    std::vector<float> left = mid;
    std::vector<float> right = mid;

    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setParams(params);
    engine.setGainCell(&cell);
    render(engine, left, right, nullptr, nullptr, 256);

    INFO("Mid GR " << cell.gainReductionDb(0) << " Side GR " << cell.gainReductionDb(1));
    REQUIRE(cell.gainReductionDb(0) > 2.0f);
    REQUIRE(cell.gainReductionDb(1) < 1.0e-3f);
}

TEST_CASE("Detector Link sweeps Ch2 GR from 0 to Ch1") {
    constexpr int frames = kRate;
    mesh_dsp::EngineParams params = baseParams();
    params.channel[0].threshold = 9.0f;
    params.channel[1].threshold = 9.0f;
    const std::vector<float> signal = tone(frames, 0.6, 200.0);
    const std::vector<float> silence(static_cast<std::size_t>(frames), 0.0f);

    const auto measure = [&](float link) {
        mesh_dsp::EngineParams p = params;
        p.global.detectorLink = link;
        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        engine.prepare(kRate, 256);
        engine.setParams(p);
        engine.setGainCell(&cell);
        std::vector<float> left = signal;
        std::vector<float> right = silence;
        render(engine, left, right, nullptr, nullptr, 256);
        return std::pair<float, float>{cell.gainReductionDb(0), cell.gainReductionDb(1)};
    };

    const auto zero = measure(0.0f);
    const auto half = measure(0.5f);
    const auto full = measure(1.0f);
    INFO("link 0: " << zero.first << "/" << zero.second << " 0.5: " << half.first << "/"
                    << half.second << " 1: " << full.first << "/" << full.second);
    REQUIRE(zero.second < 0.01f);
    REQUIRE(half.second > zero.second + 0.5f);
    REQUIRE(full.second > half.second);
    REQUIRE(std::abs(full.second - full.first) < 1.0f);
}

TEST_CASE("Mono uses Ch1 controls and ignores Ch2/M-S") {
    constexpr int frames = kRate;
    const std::vector<float> input = tone(frames, 0.5, 200.0);

    mesh_dsp::EngineParams wild = baseParams();
    wild.global.topology = mesh_dsp::StereoTopology::MidSide;
    wild.channel[1].bias = 0.0f;
    wild.channel[1].threshold = 0.0f;

    mesh_dsp::EngineParams reference = wild;
    reference.channel[1] = wild.channel[0];

    const auto renderMono = [&](const mesh_dsp::EngineParams& params) {
        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        engine.prepare(kRate, 256);
        engine.setMono(true);
        engine.setParams(params);
        engine.setGainCell(&cell);
        std::vector<float> mono = input;
        for (int offset = 0; offset < frames; offset += 256) {
            const int count = std::min(256, frames - offset);
            float* channels[1] = {mono.data() + offset};
            engine.process(channels, 1, count);
        }
        return mono;
    };

    const std::vector<float> wildOut = renderMono(wild);
    const std::vector<float> referenceOut = renderMono(reference);
    float maxDifference = 0.0f;
    for (int i = 0; i < frames; ++i) {
        REQUIRE(std::isfinite(wildOut[static_cast<std::size_t>(i)]));
        maxDifference =
            std::max(maxDifference, std::fabs(wildOut[static_cast<std::size_t>(i)] -
                                              referenceOut[static_cast<std::size_t>(i)]));
    }
    REQUIRE(maxDifference < 1.0e-6f);
}

TEST_CASE("Feed-forward tap gives more GR above threshold than feedback") {
    constexpr int frames = kRate;
    const std::vector<float> signal = tone(frames, 1.0, 200.0);

    const auto measure = [&](mesh_dsp::SidechainTap tap) {
        mesh_dsp::EngineParams params = baseParams();
        params.global.tap = tap;
        params.channel[0].threshold = 6.0f;
        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        engine.prepare(kRate, 256);
        engine.setParams(params);
        engine.setGainCell(&cell);
        std::vector<float> left = signal;
        std::vector<float> right = signal;
        render(engine, left, right, nullptr, nullptr, 256);
        return cell.gainReductionDb(0);
    };

    const double feedback = measure(mesh_dsp::SidechainTap::Feedback);
    const double feedForward = measure(mesh_dsp::SidechainTap::FeedForward);
    INFO("feedback " << feedback << " dB, feed-forward " << feedForward << " dB");
    REQUIRE(feedForward > feedback + 0.5);
}

TEST_CASE("Switching taps mid-audio stays finite and click-free") {
    constexpr int frames = kRate;
    mesh_dsp::EngineParams params = baseParams();
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setParams(params);
    engine.setGainCell(&cell);
    std::vector<float> left = tone(frames, 0.4, 200.0);
    std::vector<float> right = left;

    const int half = frames / 2;
    std::vector<float> first(left.begin(), left.begin() + half);
    std::vector<float> firstRight(right.begin(), right.begin() + half);
    render(engine, first, firstRight, nullptr, nullptr, 256);

    params.global.tap = mesh_dsp::SidechainTap::FeedForward;
    engine.setParams(params);
    std::vector<float> second(left.begin() + half, left.end());
    std::vector<float> secondRight(right.begin() + half, right.end());
    render(engine, second, secondRight, nullptr, nullptr, 256);

    std::vector<float> joined;
    joined.insert(joined.end(), first.begin(), first.end());
    joined.insert(joined.end(), second.begin(), second.end());
    float maxStep = 0.0f;
    for (int i = 1; i < static_cast<int>(joined.size()); ++i) {
        REQUIRE(std::isfinite(joined[static_cast<std::size_t>(i)]));
        maxStep = std::max(maxStep, std::fabs(joined[static_cast<std::size_t>(i)] -
                                              joined[static_cast<std::size_t>(i - 1)]));
    }
    INFO("max step " << maxStep);
    REQUIRE(maxStep < 0.25f);
}

TEST_CASE("Disconnected external sidechain produces 0 dB GR and passes main audio") {
    constexpr int frames = kRate;
    mesh_dsp::EngineParams params = baseParams();
    params.global.source = mesh_dsp::SidechainSource::External;
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setParams(params);
    engine.setGainCell(&cell);
    std::vector<float> left = tone(frames, 0.25, 1000.0);
    std::vector<float> right = left;
    render(engine, left, right, nullptr, nullptr, 256);
    INFO("GR " << cell.gainReductionDb(0) << " rms " << rms(left, 1024));
    REQUIRE(cell.gainReductionDb(0) < 0.01f);
    REQUIRE(rms(left, 1024) > 1.0e-3);
}

TEST_CASE("Sidechain Listen monitors the conditioned key with zero GR") {
    constexpr int frames = kRate;
    mesh_dsp::EngineParams params = baseParams();
    params.global.source = mesh_dsp::SidechainSource::External;
    params.global.sidechainListen = true;
    params.channel[0].threshold = 8.0f;
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setParams(params);
    engine.setGainCell(&cell);
    std::vector<float> left(static_cast<std::size_t>(frames), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(frames), 0.0f);
    const std::vector<float> key = tone(frames, 0.25, 1000.0);
    render(engine, left, right, &key, &key, 256);
    INFO("GR " << cell.gainReductionDb(0) << " engine GR " << engine.meters().gainReductionDb[0]
               << " listen rms " << rms(left, 1024));
    REQUIRE(cell.gainReductionDb(0) < 0.01f);
    REQUIRE(engine.meters().gainReductionDb[0] < 0.01f);
    REQUIRE(rms(left, 1024) > 0.05);
}
