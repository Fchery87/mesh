#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/fast_math.h"
#include "mesh_dsp/loudness_meter.h"
#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/timing_network.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRate = 48000;

mesh_dsp::EngineParams defaultParams() {
    mesh_dsp::EngineParams params;
    params.global.calibrationDbfs = -18.0f;
    params.global.thdColor = 0.0f;
    params.global.mix = 1.0f;
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::Off;
    params.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;
    for (auto& ch : params.channel) {
        ch.bias = 5.0f;
        ch.threshold = 8.0f;
        ch.timeConstant = mesh_dsp::TimeConstant::Rc1;
    }
    return params;
}

std::vector<float> makeTone(int frames, double amplitude, double frequency, int rate = kRate) {
    std::vector<float> values(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        values[static_cast<std::size_t>(i)] =
            static_cast<float>(amplitude * std::sin((2.0 * kPi * frequency * i) / rate));
    }
    return values;
}

double rmsDb(const std::vector<float>& values, int start = 0) {
    double sum = 0.0;
    int count = 0;
    for (int i = start; i < static_cast<int>(values.size()); ++i) {
        const double v = static_cast<double>(values[static_cast<std::size_t>(i)]);
        sum += v * v;
        ++count;
    }
    return 20.0 * std::log10(std::max(std::sqrt(sum / std::max(count, 1)), 1.0e-12));
}

void processBlocks(mesh_dsp::MeshEngine& engine, std::vector<float>& left,
                   std::vector<float>& right, int blockSize = 256) {
    const int frames = static_cast<int>(left.size());
    for (int offset = 0; offset < frames; offset += blockSize) {
        const int count = std::min(blockSize, frames - offset);
        float* channels[2] = {left.data() + offset, right.data() + offset};
        engine.process(channels, 2, count);
    }
}

} // namespace

TEST_CASE("Ticket 10: Default stereo linked detector responds to Right-only signal") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.detectorLink = 1.0f;

    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setGainCell(&cell);
    engine.setParams(params);

    std::vector<float> left(kRate / 2, 0.0f);
    std::vector<float> right = makeTone(kRate / 2, 0.8, 1000.0);
    processBlocks(engine, left, right);

    INFO("Right-only GR: ch0=" << cell.gainReductionDb(0) << " ch1=" << cell.gainReductionDb(1));
    CHECK(cell.gainReductionDb(0) > 4.0f);
    CHECK(cell.gainReductionDb(1) > 4.0f);
}

TEST_CASE("Ticket 10: Sidechain HPF converges after single dirty-block setParams") {
    // Keep liveOversampling at X2 (default) so configChanged is false when
    // setParams runs once after setGainCell (matching PluginProcessor runtime).
    mesh_dsp::EngineParams params = defaultParams();
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::X2;
    params.global.source = mesh_dsp::SidechainSource::External;
    params.channel[0].threshold = 9.0f;
    params.channel[1].threshold = 9.0f;

    std::vector<float> key = makeTone(kRate, 1.0, 60.0);
    const std::vector<float> probe = makeTone(kRate, 0.125, 1000.0);
    for (std::size_t i = 0; i < key.size(); ++i) {
        key[i] += probe[i];
    }

    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setGainCell(&cell);
    // Simulate PluginProcessor: setParams runs once after setGainCell, then many blocks run
    // without calling setParams again.
    params.global.sidechainHpfHz = 200.0f;
    engine.setParams(params);

    std::vector<float> left = makeTone(kRate, 0.01, 1000.0);
    std::vector<float> right = left;
    for (int offset = 0; offset < kRate; offset += 256) {
        const int count = std::min(256, kRate - offset);
        float* channels[2] = {left.data() + offset, right.data() + offset};
        const float* side[2] = {key.data() + offset, key.data() + offset};
        engine.processWithSidechain(channels, 2, side, 2, count);
    }
    const float hpfOnGr = cell.gainReductionDb(0);

    // Compare against HPF off.
    mesh_dsp::VarMuCell offCell;
    mesh_dsp::MeshEngine offEngine;
    offEngine.prepare(kRate, 256);
    offEngine.setGainCell(&offCell);
    params.global.sidechainHpfHz = 0.0f;
    offEngine.setParams(params);
    std::vector<float> offLeft = makeTone(kRate, 0.01, 1000.0);
    std::vector<float> offRight = offLeft;
    for (int offset = 0; offset < kRate; offset += 256) {
        const int count = std::min(256, kRate - offset);
        float* channels[2] = {offLeft.data() + offset, offRight.data() + offset};
        const float* side[2] = {key.data() + offset, key.data() + offset};
        offEngine.processWithSidechain(channels, 2, side, 2, count);
    }
    const float hpfOffGr = offCell.gainReductionDb(0);

    INFO("HPF off GR=" << hpfOffGr << " dB, single-setParams HPF 200 Hz GR=" << hpfOnGr << " dB");
    CHECK(hpfOffGr - hpfOnGr > 12.0f);
}

TEST_CASE("Ticket 10: True Bypass and Mix 0% null even when Input and Output are non-zero") {
    const std::vector<float> dry = makeTone(8192, 0.25, 1000.0);

    for (const bool bypass : {true, false}) {
        mesh_dsp::EngineParams params = defaultParams();
        params.config.liveOversampling = mesh_dsp::OversamplingFactor::X2;
        params.config.phaseMode = mesh_dsp::PhaseMode::LinearPhase;
        params.channel[0].inputDb = 9.0f;
        params.channel[1].inputDb = 9.0f;
        params.channel[0].outputDb = 6.0f;
        params.channel[1].outputDb = 6.0f;
        params.global.trueBypass = bypass;
        params.global.mix = bypass ? 1.0f : 0.0f;

        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        engine.prepare(kRate, 256);
        engine.setGainCell(&cell);
        engine.setParams(params);
        const int latency = engine.latencySamples();

        std::vector<float> left = dry;
        std::vector<float> right = dry;
        processBlocks(engine, left, right);

        float maxDiff = 0.0f;
        for (int i = latency; i < 8192; ++i) {
            maxDiff = std::max(maxDiff, std::fabs(left[static_cast<std::size_t>(i)] -
                                                  dry[static_cast<std::size_t>(i - latency)]));
        }
        INFO("bypass=" << bypass << " maxDiff=" << maxDiff);
        CHECK(maxDiff < 1.0e-6f);
    }
}

TEST_CASE(
    "Ticket 10: Sidechain Listen works at Mix 0% and outputs pre-GR key in Internal Feedback") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.mix = 0.0f;
    params.global.sidechainListen = true;
    params.global.sidechainHpfHz = 200.0f;
    params.channel[0].threshold = 10.0f;
    params.channel[1].threshold = 10.0f;

    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setGainCell(&cell);
    engine.setParams(params);

    // 60 Hz tone should be strongly attenuated by 200 Hz HPF when listening, even at Mix 0%.
    const std::vector<float> input60 = makeTone(kRate / 2, 0.5, 60.0);
    std::vector<float> left = input60;
    std::vector<float> right = input60;
    processBlocks(engine, left, right);

    const double inDb = rmsDb(input60, 4096);
    const double outDb = rmsDb(left, 4096);
    INFO("60 Hz Listen at Mix 0%: in=" << inDb << " out=" << outDb);
    CHECK(inDb - outDb > 15.0);

    // 1 kHz tone above threshold with HPF off should pass at unity (zero GR) during Listen.
    params.global.sidechainHpfHz = 0.0f;
    engine.setParams(params);
    const std::vector<float> input1k = makeTone(kRate / 2, 0.5, 1000.0);
    std::vector<float> left1k = input1k;
    std::vector<float> right1k = input1k;
    processBlocks(engine, left1k, right1k);

    const double in1kDb = rmsDb(input1k, 4096);
    const double out1kDb = rmsDb(left1k, 4096);
    INFO("1 kHz Internal Feedback Listen: in=" << in1kDb << " out=" << out1kDb);
    CHECK(std::abs(out1kDb - in1kDb) < 0.5);
}

TEST_CASE(
    "Ticket 10: TimingNetwork releases cleanly at high oversampled rates (no float32 latch)") {
    // VAR4 max release = 9.6 s at 192 kHz * 8x = 1,536,000 Hz.
    const double highRate = 192000.0 * 8.0;
    mesh_dsp::TimingNetwork network;
    network.prepare(highRate, mesh_dsp::ballisticsFor(mesh_dsp::TimeConstant::Var4, 0.5f, 1.0f));
    for (int i = 0; i < 100000; ++i) {
        (void)network.process(10.0f);
    }
    const float charged = network.value();
    REQUIRE(charged > 5.0f);

    // 2 seconds of silence must visibly decay (not latch at charged).
    for (int i = 0; i < static_cast<int>(highRate * 2.0); ++i) {
        (void)network.process(0.0f);
    }
    const float decayed = network.value();
    INFO("VAR4 @ 1.536 MHz: charged=" << charged << " after 2s=" << decayed);
    CHECK(decayed < charged * 0.85f);

    // RC6 sustained 25 s release at 384 kHz (exact float32 k = 19,200,000 latch case).
    mesh_dsp::TimingNetwork rc6;
    rc6.prepare(384000.0, mesh_dsp::ballisticsFor(mesh_dsp::TimeConstant::Rc6));
    for (int i = 0; i < 384000 * 3; ++i) {
        (void)rc6.process(12.0f);
    }
    const float rc6Charged = rc6.value();
    REQUIRE(rc6Charged > 10.0f);
    for (int i = 0; i < 384000 * 3; ++i) {
        (void)rc6.process(0.0f);
    }
    INFO("RC6 @ 384 kHz: charged=" << rc6Charged << " after 3s=" << rc6.value());
    CHECK(rc6.value() < rc6Charged * 0.90f);
    CHECK(!rc6.isAtRest());
}

TEST_CASE("Ticket 10: Closed-loop Bias sweep shifts onset and ratio with unity rest gain") {
    auto steadyOutputDb = [](float bias, double inputDbfs) {
        mesh_dsp::EngineParams params = defaultParams();
        params.channel[0].bias = bias;
        params.channel[1].bias = bias;
        params.channel[0].threshold = 6.0f;
        params.channel[1].threshold = 6.0f;
        mesh_dsp::VarMuCell cell;
        mesh_dsp::MeshEngine engine;
        engine.prepare(kRate, 256);
        engine.setGainCell(&cell);
        engine.setParams(params);
        const double amp = std::pow(10.0, inputDbfs / 20.0);
        std::vector<float> left = makeTone(kRate / 2, amp, 1000.0);
        std::vector<float> right = left;
        processBlocks(engine, left, right);
        return rmsDb(left, kRate / 4);
    };

    // Unity rest gain well below threshold (-40 dBFS) for all Bias values.
    for (const float bias : {0.0f, 5.0f, 10.0f}) {
        const double outDb = steadyOutputDb(bias, -40.0);
        const double expectedRmsDb = -40.0 - 3.0103;
        INFO("Bias " << bias << " rest out=" << outDb << " expected=" << expectedRmsDb);
        CHECK(std::abs(outDb - expectedRmsDb) < 0.25);
    }

    // At moderate drive (-10 dBFS), higher Bias compresses earlier -> lower output.
    const double midB0 = steadyOutputDb(0.0f, -10.0);
    const double midB5 = steadyOutputDb(5.0f, -10.0);
    const double midB10 = steadyOutputDb(10.0f, -10.0);
    INFO("Mid (-10 dBFS) out: B0=" << midB0 << " B5=" << midB5 << " B10=" << midB10);
    CHECK(midB10 < midB5 - 0.5);
    CHECK(midB5 < midB0 - 0.5);

    // High-level slope (dOut / dIn between -6 and 0 dBFS) gets steeper (smaller dOut) with Bias.
    const double slopeB0 = steadyOutputDb(0.0f, 0.0) - steadyOutputDb(0.0f, -6.0);
    const double slopeB5 = steadyOutputDb(5.0f, 0.0) - steadyOutputDb(5.0f, -6.0);
    const double slopeB10 = steadyOutputDb(10.0f, 0.0) - steadyOutputDb(10.0f, -6.0);
    INFO("High-level dOut/6dB: B0=" << slopeB0 << " B5=" << slopeB5 << " B10=" << slopeB10);
    CHECK(slopeB10 < slopeB5 - 0.15);
    CHECK(slopeB5 < slopeB0 - 0.15);
}

TEST_CASE("Ticket 10: Calibration preserves unity gain at 0 dB GR") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.calibrationDbfs = -12.0f;
    params.channel[0].threshold = 0.0f;
    params.channel[1].threshold = 0.0f;

    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setGainCell(&cell);
    engine.setParams(params);

    const std::vector<float> input = makeTone(8192, 0.01, 1000.0);
    std::vector<float> left = input;
    std::vector<float> right = input;
    processBlocks(engine, left, right);

    const double inDb = rmsDb(input, 2048);
    const double outDb = rmsDb(left, 2048);
    INFO("Cal -12 dBFS unity check: in=" << inDb << " out=" << outDb);
    CHECK(std::abs(outDb - inDb) < 0.1);
}

TEST_CASE("Ticket 10: Static analytical Auto Gain has zero live pumping on transient burst") {
    mesh_dsp::EngineParams params = defaultParams();
    params.global.autoGain = true;
    params.channel[0].threshold = 8.0f;
    params.channel[1].threshold = 8.0f;

    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setGainCell(&cell);
    engine.setParams(params);

    std::vector<float> steadyL = makeTone(kRate, 0.25, 1000.0);
    std::vector<float> steadyR = steadyL;
    processBlocks(engine, steadyL, steadyR);
    const float before = engine.autoGainDb();

    std::vector<float> burstL = makeTone(kRate / 10, 1.0, 1000.0);
    std::vector<float> burstR = burstL;
    processBlocks(engine, burstL, burstR);
    const float after = engine.autoGainDb();

    INFO("AutoGain before=" << before << " after 100ms burst=" << after);
    CHECK(before > 1.0f);
    CHECK(std::fabs(after - before) < 1.0e-4f);
}

TEST_CASE("Ticket 10: BS.1770 K-weighting is sample-rate invariant from 48 to 192 kHz") {
    auto measureLufs = [](int rate, double freqHz) {
        mesh_dsp::LoudnessMeter meter;
        meter.prepare(rate);
        const std::vector<float> sig = makeTone(rate * 4, 0.125, freqHz, rate);
        meter.process(sig.data(), sig.data(), static_cast<int>(sig.size()));
        return meter.lufs();
    };

    const float low48 = measureLufs(48000, 100.0);
    const float low192 = measureLufs(192000, 100.0);
    const float high48 = measureLufs(48000, 4000.0);
    const float high192 = measureLufs(192000, 4000.0);
    INFO("100 Hz: 48k=" << low48 << " 192k=" << low192 << " | 4 kHz: 48k=" << high48
                        << " 192k=" << high192);
    CHECK(std::abs(low48 - low192) < 0.25f);
    CHECK(std::abs(high48 - high192) < 0.25f);
}

TEST_CASE("Ticket 10: NaN parameters in MeshEngine do not poison smoothers") {
    mesh_dsp::EngineParams params = defaultParams();
    params.channel[0].inputDb = std::numeric_limits<float>::quiet_NaN();
    params.channel[0].outputDb = std::numeric_limits<float>::quiet_NaN();
    params.global.mix = std::numeric_limits<float>::quiet_NaN();

    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 256);
    engine.setParams(params);

    std::vector<float> left = makeTone(512, 0.25, 1000.0);
    std::vector<float> right = left;
    processBlocks(engine, left, right);

    // Recover with valid params: output must be non-zero finite audio, not stuck at 0/NaN.
    params = defaultParams();
    engine.setParams(params);
    left = makeTone(2048, 0.25, 1000.0);
    right = left;
    processBlocks(engine, left, right);

    CHECK(rmsDb(left, 1024) > -20.0);
}

TEST_CASE("Ticket 10: fastTanh/fastLogCosh upper boundary & NaN and prepare(rate, 0) are safe") {
    const float nearEdge = std::nextafter(8.0f, 0.0f);
    CHECK(std::isfinite(mesh_dsp::fastTanh(nearEdge)));
    CHECK(std::isfinite(mesh_dsp::fastTanh(-nearEdge)));
    CHECK(std::isfinite(mesh_dsp::fastTanh(std::numeric_limits<float>::quiet_NaN())));
    CHECK(std::isfinite(mesh_dsp::fastLogCosh(std::nextafter(8.0f, 0.0f))));
    CHECK(std::isfinite(mesh_dsp::fastLogCosh(std::numeric_limits<float>::quiet_NaN())));

    mesh_dsp::MeshEngine engine;
    engine.prepare(kRate, 0);
    REQUIRE(engine.maxBlockSize() >= 1);
    std::vector<float> left = makeTone(256, 0.25, 1000.0);
    std::vector<float> right = left;
    float* ch[2] = {left.data(), right.data()};
    engine.process(ch, 2, 256);
    for (float v : left) {
        REQUIRE(std::isfinite(v));
    }

    // External sidechain NaN must not poison minimum-phase IIR sidechain oversampler.
    mesh_dsp::EngineParams extParams = defaultParams();
    extParams.config.liveOversampling = mesh_dsp::OversamplingFactor::X2;
    extParams.config.phaseMode = mesh_dsp::PhaseMode::MinimumPhase;
    extParams.global.source = mesh_dsp::SidechainSource::External;
    extParams.channel[0].threshold = 9.0f;
    extParams.channel[1].threshold = 9.0f;
    mesh_dsp::VarMuCell extCell;
    mesh_dsp::MeshEngine extEngine;
    extEngine.prepare(kRate, 256);
    extEngine.setGainCell(&extCell);
    extEngine.setParams(extParams);

    std::vector<float> mainL = makeTone(256, 0.2, 1000.0);
    std::vector<float> mainR = mainL;
    std::vector<float> poisonSc(256, std::numeric_limits<float>::quiet_NaN());
    float* mainCh[2] = {mainL.data(), mainR.data()};
    const float* scPoisonCh[2] = {poisonSc.data(), poisonSc.data()};
    extEngine.processWithSidechain(mainCh, 2, scPoisonCh, 2, 256);

    // Subsequent clean external key must still drive GR cleanly.
    std::vector<float> keyL = makeTone(kRate / 2, 0.8, 1000.0);
    std::vector<float> cleanMainL = makeTone(kRate / 2, 0.2, 1000.0);
    std::vector<float> cleanMainR = cleanMainL;
    for (int offset = 0; offset < kRate / 2; offset += 256) {
        const int count = std::min(256, (kRate / 2) - offset);
        float* c[2] = {cleanMainL.data() + offset, cleanMainR.data() + offset};
        const float* s[2] = {keyL.data() + offset, keyL.data() + offset};
        extEngine.processWithSidechain(c, 2, s, 2, count);
    }
    CHECK(extCell.gainReductionDb(0) > 4.0f);
}
