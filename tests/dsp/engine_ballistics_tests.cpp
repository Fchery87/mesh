#include <algorithm>
#include <cmath>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/var_mu_cell.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

mesh_dsp::EngineParams paramsFor(mesh_dsp::TimeConstant timeConstant, float threshold = 10.0f,
                                 float balance = 0.0f) {
    mesh_dsp::EngineParams params;
    params.global.calibrationDbfs = -18.0f;
    // The ballistics table is defined at Color 0, where the tube/transformer
    // chain is bypassed and the reported GR equals the audio gain reduction.
    params.global.thdColor = 0.0f;
    params.global.balance = balance;
    params.config.liveOversampling = mesh_dsp::OversamplingFactor::Off;
    for (auto& channel : params.channel) {
        channel.bias = 5.0f;
        channel.threshold = threshold;
        channel.timeConstant = timeConstant;
    }
    return params;
}

// Stereo tone with an amplitude step: `high` for `burstMs` in the middle of the
// render, `low` elsewhere. The step starts at a zero crossing so the envelope
// rise is not artificially sharpened.
void makeStepTone(std::vector<float>& left, std::vector<float>& right, int rate, double totalMs,
                  double highDbfs, double lowDbfs, double burstMs, double frequency) {
    const int frames = static_cast<int>(rate * totalMs / 1000.0);
    const int burst = static_cast<int>(rate * burstMs / 1000.0);
    const int rise = (frames - burst) / 2;
    const double high = std::pow(10.0, highDbfs / 20.0);
    const double low = std::pow(10.0, lowDbfs / 20.0);
    left.assign(static_cast<std::size_t>(frames), 0.0f);
    right.assign(static_cast<std::size_t>(frames), 0.0f);
    for (int i = 0; i < frames; ++i) {
        const double amplitude = (i >= rise && i < rise + burst) ? high : low;
        const auto value =
            static_cast<float>(amplitude * std::sin(2.0 * kPi * frequency * i / rate));
        left[static_cast<std::size_t>(i)] = value;
        right[static_cast<std::size_t>(i)] = value;
    }
}

struct Rendered {
    std::vector<float> left;
    std::vector<float> gainReduction; // block-end value repeated across the block
};

Rendered render(int rate, int blockSize, const mesh_dsp::EngineParams& params,
                const std::vector<float>& inputLeft, const std::vector<float>& inputRight) {
    mesh_dsp::VarMuCell cell;
    mesh_dsp::MeshEngine engine;
    engine.prepare(rate, blockSize);
    engine.setGainCell(&cell);
    engine.setParams(params);

    std::vector<float> left = inputLeft;
    std::vector<float> right = inputRight;
    Rendered out;
    out.left.assign(left.size(), 0.0f);
    out.gainReduction.assign(left.size(), 0.0f);

    const int frames = static_cast<int>(left.size());
    for (int offset = 0; offset < frames; offset += blockSize) {
        const int block = std::min(blockSize, frames - offset);
        float* channels[2] = {left.data() + offset, right.data() + offset};
        engine.process(channels, 2, block);
        const float reduction = cell.gainReductionDb(0);
        for (int i = 0; i < block; ++i) {
            out.left[static_cast<std::size_t>(offset + i)] =
                left[static_cast<std::size_t>(offset + i)];
            out.gainReduction[static_cast<std::size_t>(offset + i)] = reduction;
        }
    }
    return out;
}

// 63.2% release crossing of the reported GR after the burst ends.
double releaseMs(const Rendered& rendered, int rate, double burstMs) {
    const int frames = static_cast<int>(rendered.left.size());
    const int burst = static_cast<int>(rate * burstMs / 1000.0);
    const int rise = (frames - burst) / 2;
    const int fall = rise + burst;
    const float plateau = rendered.gainReduction[static_cast<std::size_t>(fall - 1)];
    if (plateau < 0.5f) {
        return -1.0;
    }
    const float threshold = 0.368f * plateau;
    for (int i = fall; i < frames; ++i) {
        if (rendered.gainReduction[static_cast<std::size_t>(i)] <= threshold) {
            return (i - fall) / static_cast<double>(rate) * 1000.0;
        }
    }
    return -1.0;
}

float peak(const std::vector<float>& values) {
    float result = 0.0f;
    for (const float value : values) {
        if (!std::isfinite(value)) {
            return value;
        }
        result = std::max(result, std::fabs(value));
    }
    return result;
}

} // namespace

TEST_CASE("Engine output is independent of buffer size and has no boundary clicks") {
    const mesh_dsp::EngineParams params = paramsFor(mesh_dsp::TimeConstant::Rc1);
    std::vector<float> left;
    std::vector<float> right;
    makeStepTone(left, right, 96000, 400.0, 0.0, -60.0, 80.0, 1000.0);

    const Rendered reference = render(96000, 4096, params, left, right);
    REQUIRE(peak(reference.left) < 4.0f);

    for (const int blockSize : {1, 7, 32, 64, 128, 512, 1024, 4096}) {
        const Rendered candidate = render(96000, blockSize, params, left, right);
        INFO("block size " << blockSize);
        REQUIRE(candidate.left.size() == reference.left.size());
        float maxDelta = 0.0f;
        for (std::size_t i = 0; i < candidate.left.size(); ++i) {
            maxDelta = std::max(maxDelta, std::fabs(candidate.left[i] - reference.left[i]));
        }
        // Per-sample processing cannot depend on how the host chunks the block,
        // so the buffers must agree to float rounding.
        REQUIRE(maxDelta < 1.0e-6f);
    }
}

TEST_CASE("Engine release is rate-invariant from 44.1 to 192 kHz") {
    // The timing network itself is verified rate-invariant in timing_tests.cpp;
    // this checks the release through the full detector/engine path.
    const mesh_dsp::EngineParams params = paramsFor(mesh_dsp::TimeConstant::Rc1);
    const double targetReleaseMs = 300.0;

    double reference = 0.0;
    for (const int rate : {44100, 48000, 88200, 96000, 192000}) {
        std::vector<float> left;
        std::vector<float> right;
        makeStepTone(left, right, rate, 2000.0, 0.0, -66.0, 200.0, 1000.0);
        const Rendered rendered = render(rate, 64, params, left, right);
        const double measured = releaseMs(rendered, rate, 200.0);
        INFO("rate " << rate << " release " << measured);
        REQUIRE(measured > 0.0);
        if (reference == 0.0) {
            reference = measured;
            REQUIRE(std::abs(measured - targetReleaseMs) / targetReleaseMs <= 0.10);
        } else {
            REQUIRE(std::abs(measured - reference) / reference <= 0.05);
        }
    }
}

TEST_CASE("Feedback loop is stable at 1x rate on TC1 with heavy gain reduction") {
    for (const int rate : {44100, 48000}) {
        const mesh_dsp::EngineParams params = paramsFor(mesh_dsp::TimeConstant::Rc1);
        std::vector<float> left;
        std::vector<float> right;
        makeStepTone(left, right, rate, 2000.0, 0.0, -60.0, 1900.0, 1000.0);

        const Rendered rendered = render(rate, 64, params, left, right);
        INFO("rate " << rate);
        for (const float value : rendered.left) {
            REQUIRE(std::isfinite(value));
        }
        REQUIRE(peak(rendered.left) < 4.0f);
        const float settled = rendered.gainReduction.back();
        REQUIRE(std::isfinite(settled));
        REQUIRE(settled > 5.0f);
        REQUIRE(settled < 30.0f);
    }
}

TEST_CASE("Silence for 5 s on TC6 decays to rest with a clean resume") {
    constexpr int rate = 48000;
    const mesh_dsp::EngineParams params = paramsFor(mesh_dsp::TimeConstant::Rc6);

    // 0.5 s tone, 5 s silence, 0.5 s tone. The resumed tone starts at a peak
    // (not a zero crossing) so a gain discontinuity at the boundary would show
    // up as a step in the output.
    const int toneFrames = rate / 2;
    const int silentFrames = 5 * rate;
    std::vector<float> left(static_cast<std::size_t>(toneFrames * 2 + silentFrames), 0.0f);
    std::vector<float> right = left;
    for (int i = 0; i < toneFrames; ++i) {
        const auto value = static_cast<float>(std::sin(2.0 * kPi * 1000.0 * i / rate));
        left[static_cast<std::size_t>(i)] = value;
        right[static_cast<std::size_t>(i)] = value;
        const auto resume = static_cast<float>(
            std::sin((2.0 * kPi * 1000.0 * (i + silentFrames) / rate) + (0.5 * kPi)));
        left[static_cast<std::size_t>(toneFrames + silentFrames + i)] = resume;
        right[static_cast<std::size_t>(toneFrames + silentFrames + i)] = resume;
    }

    const Rendered rendered = render(rate, 1, params, left, right);
    for (const float value : rendered.left) {
        REQUIRE(std::isfinite(value));
    }

    // Gain reduction is active at the end of the first tone.
    REQUIRE(rendered.gainReduction[static_cast<std::size_t>(toneFrames - 1)] > 5.0f);

    // Silence is truly silent and the capacitor decays without sleeping.
    const int silenceStart = toneFrames;
    const int silenceEnd = toneFrames + silentFrames;
    REQUIRE(peak(rendered.left) < 4.0f);
    for (int i = silenceStart + rate; i < silenceEnd; ++i) { // after 1 s of silence
        REQUIRE(std::fabs(rendered.left[static_cast<std::size_t>(i)]) < 1.0e-6f);
    }
    const float rest = rendered.gainReduction[static_cast<std::size_t>(silenceEnd - 1)];
    INFO("GR at resume " << rest);
    REQUIRE(rest < 0.1f);

    // The gain resumes from rest and attacks smoothly instead of jumping to the
    // steady value. The resumed tone starts at a peak, so the first output
    // sample is the current gain: it must still be near unity (no click) rather
    // than the heavily reduced steady gain.
    const float steady = rendered.gainReduction[static_cast<std::size_t>(silenceEnd + rate / 100)];
    const float firstGain = rendered.gainReduction[static_cast<std::size_t>(silenceEnd)];
    const float resumeGain = rendered.left[static_cast<std::size_t>(silenceEnd)] /
                             left[static_cast<std::size_t>(silenceEnd)];
    INFO("GR at resume " << firstGain << ", first-sample gain " << resumeGain << ", steady "
                         << steady);
    REQUIRE(firstGain < 0.5f * steady);
    REQUIRE(resumeGain > 0.5f);
}

TEST_CASE("Balance produces a DC attack thump that Balance 0 cancels") {
    constexpr int rate = 48000;
    constexpr double totalMs = 300.0;
    constexpr double burstMs = 100.0;
    std::vector<float> left;
    std::vector<float> right;
    makeStepTone(left, right, rate, totalMs, 0.0, -66.0, burstMs, 200.0);

    const int frames = static_cast<int>(rate * totalMs / 1000.0);
    const int burst = static_cast<int>(rate * burstMs / 1000.0);
    const int rise = (frames - burst) / 2;
    const int fall = rise + burst;

    const auto burstMean = [&](float balance) {
        // Balance thump is a Color > 0 nonlinearity; run the cell directly so
        // the analog tone chain does not filter the DC we are measuring.
        mesh_dsp::EngineParams params = paramsFor(mesh_dsp::TimeConstant::Rc1, 10.0f, balance);
        params.global.thdColor = 1.0f;
        mesh_dsp::VarMuCell cell;
        cell.prepare(rate, 64);
        cell.setParams(params);
        std::vector<float> leftCopy = left;
        std::vector<float> rightCopy = right;
        for (int offset = 0; offset < frames; offset += 64) {
            const int count = std::min(64, frames - offset);
            mesh_dsp::GainCellBlock block{};
            block.numSamples = count;
            block.audio[0] = leftCopy.data() + offset;
            block.audio[1] = rightCopy.data() + offset;
            cell.process(block);
        }
        double sum = 0.0;
        for (int i = rise; i < fall; ++i) {
            sum += leftCopy[static_cast<std::size_t>(i)];
        }
        return sum / static_cast<double>(fall - rise);
    };

    const double centered = burstMean(0.0f);
    const double positive = burstMean(1.0f);
    const double negative = burstMean(-1.0f);
    const double difference = std::abs(positive - negative);
    const double smallest = std::min(std::abs(positive), std::abs(negative));
    INFO("burst DC: centered " << centered << ", +100% " << positive << ", -100% " << negative);
    // Balance 0 leaves only the residual gain-envelope transient; Balance at
    // either extreme adds a clear DC step during the attack.
    REQUIRE(smallest > 5.0 * std::abs(centered));
    REQUIRE(difference > 1.0e-3);
    REQUIRE(std::abs(centered) < 0.1 * smallest);
}
