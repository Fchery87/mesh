#include <algorithm>
#include <cmath>
#include <vector>

#include <doctest/doctest.h>

#include "mesh_dsp/oversampler.h"

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRate = 48000;
constexpr int kBlock = 4096;

std::vector<float> render(const mesh_dsp::OversamplingFactor factor,
                          const std::vector<float>& input, int blockSize = kBlock,
                          mesh_dsp::PhaseMode phase = mesh_dsp::PhaseMode::MinimumPhase) {
    mesh_dsp::Oversampler oversampler;
    oversampler.prepare(kRate, kBlock, factor, phase);
    REQUIRE(oversampler.isPrepared());

    std::vector<float> left = input;
    std::vector<float> right = input;
    std::vector<float> outLeft(input.size(), 0.0f);
    std::vector<float> outRight(input.size(), 0.0f);
    const int frames = static_cast<int>(input.size());
    for (int offset = 0; offset < frames; offset += blockSize) {
        const int block = std::min(blockSize, frames - offset);
        const float* inPtrs[2] = {left.data() + offset, right.data() + offset};
        float* const* os = oversampler.upsample(inPtrs, 2, block);
        REQUIRE(os != nullptr);
        float* outPtrs[2] = {outLeft.data() + offset, outRight.data() + offset};
        oversampler.downsample(outPtrs, 2, block);
    }
    return outLeft;
}

double rms(const std::vector<float>& values, int start) {
    double sum = 0.0;
    int count = 0;
    for (int i = start; i < static_cast<int>(values.size()); ++i) {
        sum += static_cast<double>(values[static_cast<std::size_t>(i)]) *
               values[static_cast<std::size_t>(i)];
        ++count;
    }
    return std::sqrt(sum / std::max(count, 1));
}

} // namespace

TEST_CASE("Oversampler reports a zero-latency Off mode and integer latency otherwise") {
    mesh_dsp::Oversampler oversampler;
    oversampler.prepare(kRate, kBlock, mesh_dsp::OversamplingFactor::Off,
                        mesh_dsp::PhaseMode::MinimumPhase);
    REQUIRE(oversampler.latencySamples() == 0);

    for (const auto factor : {mesh_dsp::OversamplingFactor::X2, mesh_dsp::OversamplingFactor::X4,
                              mesh_dsp::OversamplingFactor::X8}) {
        oversampler.prepare(kRate, kBlock, factor, mesh_dsp::PhaseMode::MinimumPhase);
        REQUIRE(oversampler.latencySamples() > 0);
        REQUIRE(oversampler.latencySamples() <= 96); // <= 2 ms at 48 kHz
    }
}

TEST_CASE("Oversampler round trip delays an impulse by the reported latency") {
    for (const auto factor : {mesh_dsp::OversamplingFactor::X2, mesh_dsp::OversamplingFactor::X4,
                              mesh_dsp::OversamplingFactor::X8}) {
        mesh_dsp::Oversampler oversampler;
        oversampler.prepare(kRate, kBlock, factor, mesh_dsp::PhaseMode::MinimumPhase);
        const int latency = oversampler.latencySamples();

        constexpr int frames = 512;
        constexpr int impulseAt = 100;
        std::vector<float> input(frames, 0.0f);
        input[impulseAt] = 1.0f;
        const std::vector<float> output = render(factor, input);

        int peak = 0;
        for (int i = 0; i < frames; ++i) {
            if (std::fabs(output[static_cast<std::size_t>(i)]) >
                std::fabs(output[static_cast<std::size_t>(peak)])) {
                peak = i;
            }
        }
        INFO("factor " << static_cast<int>(factor) << " peak " << peak << " expected "
                       << impulseAt + latency);
        REQUIRE(std::abs(peak - (impulseAt + latency)) <= 1);
    }
}

TEST_CASE("Oversampler DC gain is unity") {
    for (const auto factor : {mesh_dsp::OversamplingFactor::X2, mesh_dsp::OversamplingFactor::X4,
                              mesh_dsp::OversamplingFactor::X8}) {
        std::vector<float> input(4096, 0.5f);
        const std::vector<float> output = render(factor, input);
        double sum = 0.0;
        for (int i = 256; i < 4096; ++i) {
            sum += output[static_cast<std::size_t>(i)];
        }
        const double gain = (sum / (4096 - 256)) / 0.5;
        INFO("factor " << static_cast<int>(factor) << " DC gain " << gain);
        REQUIRE(std::abs(gain - 1.0) < 1.0e-3);
    }
}

TEST_CASE("Oversampler preserves the amplitude of a passband tone") {
    for (const auto factor : {mesh_dsp::OversamplingFactor::X2, mesh_dsp::OversamplingFactor::X4,
                              mesh_dsp::OversamplingFactor::X8}) {
        constexpr int frames = 4096;
        for (const double tone : {100.0, 1000.0}) {
            std::vector<float> input(frames);
            for (int i = 0; i < frames; ++i) {
                input[static_cast<std::size_t>(i)] = static_cast<float>(
                    0.5 * std::sin(2.0 * kPi * tone * static_cast<double>(i) / kRate));
            }
            const std::vector<float> output = render(factor, input);
            const double db = 20.0 * std::log10(rms(output, 256) / rms(input, 256));
            INFO("factor " << static_cast<int>(factor) << " tone " << tone << " round-trip " << db
                           << " dB");
            REQUIRE(std::abs(db) < 0.1);
        }
    }
}

TEST_CASE("Oversampler output is independent of buffer size") {
    constexpr int frames = 2000;
    std::vector<float> input(frames);
    for (int i = 0; i < frames; ++i) {
        input[static_cast<std::size_t>(i)] =
            static_cast<float>(0.5 * std::sin(2.0 * kPi * 440.0 * static_cast<double>(i) / kRate));
    }
    const std::vector<float> reference = render(mesh_dsp::OversamplingFactor::X4, input, kBlock);
    for (const int blockSize : {32, 64, 128, 512}) {
        const std::vector<float> candidate =
            render(mesh_dsp::OversamplingFactor::X4, input, blockSize);
        INFO("block size " << blockSize);
        for (int i = 0; i < frames; ++i) {
            REQUIRE(candidate[static_cast<std::size_t>(i)] ==
                    doctest::Approx(reference[static_cast<std::size_t>(i)]).epsilon(1.0e-6));
        }
    }
}

TEST_CASE("Oversampler stays finite on hostile input") {
    mesh_dsp::Oversampler oversampler;
    oversampler.prepare(kRate, kBlock, mesh_dsp::OversamplingFactor::X2,
                        mesh_dsp::PhaseMode::MinimumPhase);
    std::vector<float> left(64, 1.0e30f);
    std::vector<float> right(64, -1.0e30f);
    const float* inPtrs[2] = {left.data(), right.data()};
    float* const* os = oversampler.upsample(inPtrs, 2, 64);
    for (int ch = 0; ch < 2; ++ch) {
        for (int i = 0; i < 128; ++i) {
            REQUIRE(std::isfinite(os[ch][i]));
        }
    }
}

namespace {

// Least-squares amplitude of a known-frequency sinusoid. Unlike an RMS window,
// this is stable even when the window holds only a few cycles (20 Hz).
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

} // namespace

TEST_CASE("Linear-phase latency is exact and within the 2 ms budget") {
    for (const auto factor : {mesh_dsp::OversamplingFactor::X2, mesh_dsp::OversamplingFactor::X4,
                              mesh_dsp::OversamplingFactor::X8}) {
        mesh_dsp::Oversampler oversampler;
        oversampler.prepare(kRate, kBlock, factor, mesh_dsp::PhaseMode::LinearPhase);
        REQUIRE(oversampler.isLinearPhase());
        const int latency = oversampler.latencySamples();
        REQUIRE(latency > 0);
        REQUIRE(latency <= 96); // <= 2 ms at 48 kHz

        constexpr int frames = 512;
        constexpr int impulseAt = 100;
        std::vector<float> input(frames, 0.0f);
        input[impulseAt] = 1.0f;
        const std::vector<float> output =
            render(factor, input, kBlock, mesh_dsp::PhaseMode::LinearPhase);
        int peak = 0;
        for (int i = 0; i < frames; ++i) {
            if (std::fabs(output[static_cast<std::size_t>(i)]) >
                std::fabs(output[static_cast<std::size_t>(peak)])) {
                peak = i;
            }
        }
        INFO("factor " << static_cast<int>(factor) << " latency " << latency << " peak " << peak);
        REQUIRE(peak == impulseAt + latency);
    }
}

TEST_CASE("Passband is flat across 20 Hz-20 kHz in both phase modes") {
    constexpr int frames = 16384;
    for (const auto phase : {mesh_dsp::PhaseMode::MinimumPhase, mesh_dsp::PhaseMode::LinearPhase}) {
        for (const auto factor :
             {mesh_dsp::OversamplingFactor::X2, mesh_dsp::OversamplingFactor::X4,
              mesh_dsp::OversamplingFactor::X8}) {
            for (const double tone : {20.0, 100.0, 1000.0, 10000.0, 20000.0}) {
                std::vector<float> input(frames);
                for (int i = 0; i < frames; ++i) {
                    input[static_cast<std::size_t>(i)] = static_cast<float>(
                        0.5 * std::sin(2.0 * kPi * tone * static_cast<double>(i) / kRate));
                }
                const std::vector<float> output = render(factor, input, kBlock, phase);
                const double amplitude = fitAmplitude(output, 4096, tone, kRate);
                const double db = 20.0 * std::log10(amplitude / 0.5);
                INFO("phase " << static_cast<int>(phase) << " factor " << static_cast<int>(factor)
                              << " tone " << tone << " gain " << db << " dB");
                REQUIRE(std::abs(db) < 0.1);
            }
        }
    }
}

TEST_CASE("Linear-phase and minimum-phase images stay below -90 dBFS at 4x") {
    constexpr int frames = 48000;
    constexpr double tone = 10000.0;
    for (const auto phase : {mesh_dsp::PhaseMode::MinimumPhase, mesh_dsp::PhaseMode::LinearPhase}) {
        std::vector<float> input(frames);
        for (int i = 0; i < frames; ++i) {
            input[static_cast<std::size_t>(i)] = static_cast<float>(
                0.5 * std::sin(2.0 * kPi * tone * static_cast<double>(i) / kRate));
        }
        std::vector<float> output = render(mesh_dsp::OversamplingFactor::X4, input, 512, phase);
        output.resize(static_cast<std::size_t>(frames));

        // Remove the fundamental; a linear filter leaves only that component, so
        // the residual is the numerical and imaging floor.
        const double omega = (2.0 * kPi * tone) / static_cast<double>(kRate);
        // Fit the fundamental and subtract sample by sample.
        double sinSin = 0.0;
        double cosCos = 0.0;
        double sinCos = 0.0;
        double ySin = 0.0;
        double yCos = 0.0;
        for (int i = 4800; i < frames; ++i) {
            const double s = std::sin(omega * static_cast<double>(i));
            const double c = std::cos(omega * static_cast<double>(i));
            const double y = static_cast<double>(output[static_cast<std::size_t>(i)]);
            sinSin += s * s;
            cosCos += c * c;
            sinCos += s * c;
            ySin += y * s;
            yCos += y * c;
        }
        const double determinant = (sinSin * cosCos) - (sinCos * sinCos);
        const double a = ((ySin * cosCos) - (yCos * sinCos)) / determinant;
        const double b = ((yCos * sinSin) - (ySin * sinCos)) / determinant;
        double residual = 0.0;
        int count = 0;
        for (int i = 4800; i < frames; ++i) {
            const double s = std::sin(omega * static_cast<double>(i));
            const double c = std::cos(omega * static_cast<double>(i));
            const double fitted = (a * s) + (b * c);
            const double difference =
                static_cast<double>(output[static_cast<std::size_t>(i)]) - fitted;
            residual += difference * difference;
            ++count;
        }
        const double residualDbfs =
            20.0 * std::log10(std::max(std::sqrt(residual / static_cast<double>(count)), 1.0e-30));
        INFO("phase " << static_cast<int>(phase) << " residual " << residualDbfs << " dBFS");
        REQUIRE(residualDbfs < -90.0);
    }
}
