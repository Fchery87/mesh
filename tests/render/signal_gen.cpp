#include "signal_gen.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace mesh_render {
namespace {

constexpr double kPi = 3.14159265358979323846;

double dbToLinear(double dbfs) {
    return std::pow(10.0, dbfs / 20.0);
}

// xorshift32, seeded per channel, so pink noise is repeatable run to run.
class XorShift32 {
public:
    explicit XorShift32(std::uint32_t seed) : state_(seed == 0u ? 0x9E3779B9u : seed) {}

    std::uint32_t nextUint() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }

    // Uniform in [-1, 1).
    double nextUnit() { return (static_cast<double>(nextUint() >> 8) / 8388608.0) - 1.0; }

private:
    std::uint32_t state_;
};

// Paul Kellet's economy pink filter: -3 dB/octave to within ~0.05 dB.
class PinkFilter {
public:
    double process(double white) {
        b0_ = (0.99765 * b0_) + (white * 0.0990460);
        b1_ = (0.96300 * b1_) + (white * 0.2965164);
        b2_ = (0.57000 * b2_) + (white * 1.0526913);
        return b0_ + b1_ + b2_ + (white * 0.1848);
    }

private:
    double b0_ = 0.0;
    double b1_ = 0.0;
    double b2_ = 0.0;
};

} // namespace

bool parseSignalKind(const std::string& text, SignalKind& out) {
    if (text == "sine") {
        out = SignalKind::Sine;
    } else if (text == "step") {
        out = SignalKind::Step;
    } else if (text == "sweep") {
        out = SignalKind::Sweep;
    } else if (text == "pink") {
        out = SignalKind::PinkNoise;
    } else if (text == "silence") {
        out = SignalKind::Silence;
    } else {
        return false;
    }
    return true;
}

const char* signalKindName(SignalKind kind) {
    switch (kind) {
    case SignalKind::Sine:
        return "sine";
    case SignalKind::Step:
        return "step";
    case SignalKind::Sweep:
        return "sweep";
    case SignalKind::PinkNoise:
        return "pink";
    case SignalKind::Silence:
        return "silence";
    }
    return "unknown";
}

AudioBuffer generate(const SignalSpec& spec) {
    const int channels = (spec.channels == 1) ? 1 : 2;
    const int sampleRate = (spec.sampleRate > 0) ? spec.sampleRate : 48000;
    const double seconds = (spec.seconds > 0.0) ? spec.seconds : 1.0;
    const auto frames = static_cast<int>(std::llround(seconds * static_cast<double>(sampleRate)));

    AudioBuffer buffer;
    buffer.sampleRate = sampleRate;
    buffer.channels = channels;
    buffer.interleaved.assign(static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels),
                              0.0f);

    if (frames <= 0) {
        return buffer;
    }

    const double amplitude = dbToLinear(spec.levelDbfs);
    const double frequency = (spec.frequencyHz > 0.0) ? spec.frequencyHz : 1000.0;
    const double pi = kPi;
    const double nyquist = 0.5 * static_cast<double>(sampleRate);
    const double clampedFrequency = std::fmin(frequency, nyquist * 0.95);

    for (int channel = 0; channel < channels; ++channel) {
        std::vector<double> samples(static_cast<std::size_t>(frames), 0.0);

        switch (spec.kind) {
        case SignalKind::Sine: {
            for (int i = 0; i < frames; ++i) {
                const double phase = 2.0 * pi * clampedFrequency * static_cast<double>(i) /
                                     static_cast<double>(sampleRate);
                samples[static_cast<std::size_t>(i)] = amplitude * std::sin(phase);
            }
            break;
        }

        case SignalKind::Step: {
            // Low-level tone -> full-level tone -> low-level tone. The
            // transitions are sample-accurate so attack/release timing can be
            // measured directly on the envelope. --burst-ms sets the high-level
            // segment length; 0 uses the middle half of the file.
            const double lowAmplitude = amplitude * dbToLinear(-60.0);
            const auto requestedBurst =
                (spec.burstMs > 0.0) ? static_cast<int>(std::llround(
                                           spec.burstMs * static_cast<double>(sampleRate) / 1000.0))
                                     : frames / 2;
            const int burst = std::min(std::max(requestedBurst, 1), frames);
            const int rise = (frames - burst) / 2;
            const int fall = rise + burst;
            for (int i = 0; i < frames; ++i) {
                const double level = (i >= rise && i < fall) ? amplitude : lowAmplitude;
                const double phase = 2.0 * pi * clampedFrequency * static_cast<double>(i) /
                                     static_cast<double>(sampleRate);
                samples[static_cast<std::size_t>(i)] = level * std::sin(phase);
            }
            break;
        }

        case SignalKind::Sweep: {
            const double start = std::fmax(1.0, std::fmin(spec.sweepStartHz, nyquist * 0.95));
            const double end = std::fmax(start, std::fmin(spec.sweepEndHz, nyquist * 0.95));
            const double duration = static_cast<double>(frames) / static_cast<double>(sampleRate);
            const double ratio = end / start;
            const double logRatio = std::log(ratio);
            for (int i = 0; i < frames; ++i) {
                const double t = static_cast<double>(i) / static_cast<double>(sampleRate);
                double phase = 2.0 * pi * start * t;
                if (std::fabs(logRatio) > 1.0e-12) {
                    phase = 2.0 * pi * start * duration / logRatio *
                            (std::exp((t / duration) * logRatio) - 1.0);
                }
                samples[static_cast<std::size_t>(i)] = amplitude * std::sin(phase);
            }
            break;
        }

        case SignalKind::PinkNoise: {
            XorShift32 rng(spec.seed + static_cast<std::uint32_t>(channel) * 7919u);
            PinkFilter pink;
            for (int i = 0; i < frames; ++i) {
                samples[static_cast<std::size_t>(i)] = pink.process(rng.nextUnit());
            }
            // Normalize to RMS, not peak: --db is an RMS level for pink so the
            // level stays put as duration changes.
            double sumOfSquares = 0.0;
            for (const double value : samples) {
                sumOfSquares += value * value;
            }
            const double measuredRms = std::sqrt(sumOfSquares / static_cast<double>(frames));
            if (measuredRms > 0.0) {
                const double scale = amplitude / measuredRms;
                for (double& value : samples) {
                    value *= scale;
                }
            }
            break;
        }

        case SignalKind::Silence:
            break;
        }

        // Clamp to a legal float WAV range; hostile sweep edges must not wrap.
        for (int i = 0; i < frames; ++i) {
            const double value = samples[static_cast<std::size_t>(i)];
            buffer.interleaved[static_cast<std::size_t>(i) * channels + channel] =
                static_cast<float>(std::fmax(-1.0, std::fmin(1.0, value)));
        }
    }

    return buffer;
}

} // namespace mesh_render
