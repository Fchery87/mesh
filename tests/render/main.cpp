#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/params.h"
#include "signal_gen.h"
#include "wav_io.h"

namespace {

constexpr int kBlockSize = 512;

enum ExitCode {
    kOk = 0,
    kUsageError = 2,
    kIoError = 3,
};

struct Options {
    mesh_render::SignalSpec spec{};
    mesh_dsp::EngineParams engineParams{};
    std::string outputPath;
    std::string inputPath;
    bool signalSpecified = false;
    bool help = false;
};

void printUsage() {
    std::cout << "mesh_render - headless Mesh DSP render CLI\n"
              << "\n"
              << "Usage:\n"
              << "  mesh_render --signal <kind> --out <file.wav> [options]\n"
              << "  mesh_render --in <input.wav> --out <file.wav> [options]\n"
              << "\n"
              << "Signals: sine | step | sweep | pink | silence\n"
              << "\n"
              << "Signal options:\n"
              << "  --rate <hz>          Sample rate (8000..384000, default 48000)\n"
              << "  --seconds <s>        Duration in seconds (default 2)\n"
              << "  --channels <1|2>     Channel count (default 2)\n"
              << "  --db <dbfs>          Sine/step/sweep/pink level (default -18)\n"
              << "  --freq <hz>          Sine/step frequency (default 1000)\n"
              << "  --sweep-start <hz>   Sweep start frequency (default 20)\n"
              << "  --sweep-end <hz>     Sweep end frequency (default 20000)\n"
              << "  --burst-ms <ms>      Step burst length (0 = middle half, default)\n"
              << "  --seed <n>           Pink noise seed (default 1)\n"
              << "\n"
              << "Engine options (honored from ticket 02/03 onward; accepted now):\n"
              << "  --input-db <db>      Input trim, -20..+20\n"
              << "  --threshold <0..10>  Detector threshold\n"
              << "  --bias <0..10>       Tube bias\n"
              << "  --output-db <db>     Output trim, -18..+18\n"
              << "  --mix <0..1>         Dry/wet blend\n"
              << "  --thd <0..2>         THD/Color, 1 = 100%\n"
              << "  --link <0..1>        Detector Link\n"
              << "  --calibration <dbfs> Calibration reference, -24..-10\n"
              << "  --delta              Enable Delta monitoring\n"
              << "  --bypass             Enable True Bypass\n"
              << "\n"
              << "Exit codes: 0 ok, 2 usage error, 3 I/O error\n";
}

bool parseDouble(const std::string& text, double& out) {
    try {
        std::size_t used = 0;
        const double value = std::stod(text, &used);
        if ((used != text.size()) || !std::isfinite(value)) {
            return false;
        }
        out = value;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool parseInt(const std::string& text, int& out) {
    try {
        std::size_t used = 0;
        const long value = std::stol(text, &used);
        if (used != text.size()) {
            return false;
        }
        out = static_cast<int>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool parseUint32(const std::string& text, std::uint32_t& out) {
    try {
        std::size_t used = 0;
        const unsigned long long value = std::stoull(text, &used);
        if ((used != text.size()) || (value > 0xFFFFFFFFull)) {
            return false;
        }
        out = static_cast<std::uint32_t>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool inRange(double value, double low, double high) {
    return (value >= low) && (value <= high);
}

// Returns false with a message on the first bad argument.
bool parseArgs(int argc, char** argv, Options& options, std::string& error) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];

        auto takeValue = [&](const char* name, std::string& value) {
            if (i + 1 >= argc) {
                error = std::string("missing value for ") + name;
                return false;
            }
            value = argv[++i];
            return true;
        };

        auto takeDouble = [&](const char* name, double& target) {
            std::string text;
            if (!takeValue(name, text)) {
                return false;
            }
            if (!parseDouble(text, target)) {
                error = std::string("invalid number for ") + name + ": '" + text + "'";
                return false;
            }
            return true;
        };

        auto takeInt = [&](const char* name, int& target) {
            std::string text;
            if (!takeValue(name, text)) {
                return false;
            }
            if (!parseInt(text, target)) {
                error = std::string("invalid integer for ") + name + ": '" + text + "'";
                return false;
            }
            return true;
        };

        auto takeFloat = [&](const char* name, float& target) {
            double value = 0.0;
            if (!takeDouble(name, value)) {
                return false;
            }
            target = static_cast<float>(value);
            return true;
        };

        if (arg == "--help" || arg == "-h") {
            options.help = true;
        } else if (arg == "--out") {
            if (!takeValue("--out", options.outputPath)) {
                return false;
            }
        } else if (arg == "--in") {
            if (!takeValue("--in", options.inputPath)) {
                return false;
            }
        } else if (arg == "--signal") {
            std::string text;
            if (!takeValue("--signal", text)) {
                return false;
            }
            if (!mesh_render::parseSignalKind(text, options.spec.kind)) {
                error = "unknown signal '" + text + "' (expected sine, step, sweep, pink, silence)";
                return false;
            }
            options.signalSpecified = true;
        } else if (arg == "--rate") {
            if (!takeInt("--rate", options.spec.sampleRate)) {
                return false;
            }
        } else if (arg == "--seconds") {
            if (!takeDouble("--seconds", options.spec.seconds)) {
                return false;
            }
        } else if (arg == "--channels") {
            if (!takeInt("--channels", options.spec.channels)) {
                return false;
            }
        } else if (arg == "--db") {
            if (!takeDouble("--db", options.spec.levelDbfs)) {
                return false;
            }
        } else if (arg == "--freq") {
            if (!takeDouble("--freq", options.spec.frequencyHz)) {
                return false;
            }
        } else if (arg == "--sweep-start") {
            if (!takeDouble("--sweep-start", options.spec.sweepStartHz)) {
                return false;
            }
        } else if (arg == "--sweep-end") {
            if (!takeDouble("--sweep-end", options.spec.sweepEndHz)) {
                return false;
            }
        } else if (arg == "--burst-ms") {
            if (!takeDouble("--burst-ms", options.spec.burstMs)) {
                return false;
            }
        } else if (arg == "--seed") {
            std::string text;
            if (!takeValue("--seed", text)) {
                return false;
            }
            if (!parseUint32(text, options.spec.seed)) {
                error = "invalid --seed value: '" + text + "'";
                return false;
            }
        } else if (arg == "--input-db") {
            if (!takeFloat("--input-db", options.engineParams.channel[0].inputDb)) {
                return false;
            }
            options.engineParams.channel[1].inputDb = options.engineParams.channel[0].inputDb;
        } else if (arg == "--threshold") {
            if (!takeFloat("--threshold", options.engineParams.channel[0].threshold)) {
                return false;
            }
            options.engineParams.channel[1].threshold = options.engineParams.channel[0].threshold;
        } else if (arg == "--bias") {
            if (!takeFloat("--bias", options.engineParams.channel[0].bias)) {
                return false;
            }
            options.engineParams.channel[1].bias = options.engineParams.channel[0].bias;
        } else if (arg == "--output-db") {
            if (!takeFloat("--output-db", options.engineParams.channel[0].outputDb)) {
                return false;
            }
            options.engineParams.channel[1].outputDb = options.engineParams.channel[0].outputDb;
        } else if (arg == "--mix") {
            if (!takeFloat("--mix", options.engineParams.global.mix)) {
                return false;
            }
        } else if (arg == "--thd") {
            if (!takeFloat("--thd", options.engineParams.global.thdColor)) {
                return false;
            }
        } else if (arg == "--link") {
            if (!takeFloat("--link", options.engineParams.global.detectorLink)) {
                return false;
            }
        } else if (arg == "--calibration") {
            if (!takeFloat("--calibration", options.engineParams.global.calibrationDbfs)) {
                return false;
            }
        } else if (arg == "--delta") {
            options.engineParams.global.delta = true;
        } else if (arg == "--bypass") {
            options.engineParams.global.trueBypass = true;
        } else {
            error = "unknown argument '" + arg + "'";
            return false;
        }
    }

    if (options.help) {
        return true;
    }

    if (options.outputPath.empty()) {
        error = "--out is required";
        return false;
    }
    if (!options.inputPath.empty() && options.signalSpecified) {
        error = "--in and --signal are mutually exclusive";
        return false;
    }

    if (!inRange(options.spec.sampleRate, 8000, 384000)) {
        error = "--rate must be between 8000 and 384000";
        return false;
    }
    if (!inRange(options.spec.seconds, 0.001, 600.0)) {
        error = "--seconds must be between 0.001 and 600";
        return false;
    }
    if (options.spec.channels != 1 && options.spec.channels != 2) {
        error = "--channels must be 1 or 2";
        return false;
    }
    if (!inRange(options.spec.levelDbfs, -120.0, 0.0)) {
        error = "--db must be between -120 and 0 dBFS";
        return false;
    }
    // Only validate the parameters the selected signal actually uses, and allow
    // up to 47.5% of the rate, which is where the generator clamps (95% of Nyquist).
    const double nyquistLimit = 0.475 * static_cast<double>(options.spec.sampleRate);
    const bool pitched = (options.spec.kind == mesh_render::SignalKind::Sine) ||
                         (options.spec.kind == mesh_render::SignalKind::Step);
    if (pitched && !inRange(options.spec.frequencyHz, 1.0, nyquistLimit)) {
        error = "--freq must be between 1 Hz and 47.5% of the sample rate";
        return false;
    }
    if (options.spec.kind == mesh_render::SignalKind::Sweep) {
        if (!inRange(options.spec.sweepStartHz, 1.0, nyquistLimit) ||
            !inRange(options.spec.sweepEndHz, options.spec.sweepStartHz, nyquistLimit)) {
            error = "--sweep-start/--sweep-end must satisfy 1 Hz <= start <= end <= 47.5% of rate";
            return false;
        }
    }
    if (!inRange(options.spec.burstMs, 0.0, 600000.0)) {
        error = "--burst-ms must be zero or positive";
        return false;
    }

    const auto& global = options.engineParams.global;
    if (!inRange(options.engineParams.channel[0].inputDb, mesh_dsp::kInputMinDb,
                 mesh_dsp::kInputMaxDb)) {
        error = "--input-db must be between -20 and +20";
        return false;
    }
    if (!inRange(options.engineParams.channel[0].threshold, mesh_dsp::kThresholdMin,
                 mesh_dsp::kThresholdMax)) {
        error = "--threshold must be between 0 and 10";
        return false;
    }
    if (!inRange(options.engineParams.channel[0].bias, mesh_dsp::kBiasMin, mesh_dsp::kBiasMax)) {
        error = "--bias must be between 0 and 10";
        return false;
    }
    if (!inRange(options.engineParams.channel[0].outputDb, mesh_dsp::kOutputMinDb,
                 mesh_dsp::kOutputMaxDb)) {
        error = "--output-db must be between -18 and +18";
        return false;
    }
    if (!inRange(global.mix, 0.0, 1.0)) {
        error = "--mix must be between 0 and 1";
        return false;
    }
    if (!inRange(global.thdColor, 0.0, 2.0)) {
        error = "--thd must be between 0 and 2";
        return false;
    }
    if (!inRange(global.detectorLink, 0.0, 1.0)) {
        error = "--link must be between 0 and 1";
        return false;
    }
    if (!inRange(global.calibrationDbfs, mesh_dsp::kCalibrationMinDbfs,
                 mesh_dsp::kCalibrationMaxDbfs)) {
        error = "--calibration must be between -24 and -10 dBFS";
        return false;
    }

    return true;
}

[[nodiscard]] double peakDbfs(const mesh_render::AudioBuffer& audio) {
    float peak = 0.0f;
    for (const float sample : audio.interleaved) {
        peak = std::max(peak, std::fabs(sample));
    }
    if (peak <= 0.0f) {
        return -std::numeric_limits<double>::infinity();
    }
    return 20.0 * std::log10(static_cast<double>(peak));
}

int runRender(const Options& options, std::string& error) {
    mesh_render::AudioBuffer audio;

    if (!options.inputPath.empty()) {
        if (!mesh_render::readWav(options.inputPath, audio, error)) {
            return kIoError;
        }
    } else {
        audio = mesh_render::generate(options.spec);
        if (audio.frames() <= 0) {
            error = "generated signal is empty; check --seconds and --rate";
            return kUsageError;
        }
    }

    if (audio.channels < 1 || audio.channels > 2) {
        error = "input must be mono or stereo";
        return kIoError;
    }

    mesh_dsp::MeshEngine engine;
    engine.prepare(static_cast<double>(audio.sampleRate), kBlockSize);
    engine.setParams(options.engineParams);

    const int frames = audio.frames();
    std::vector<float*> channels(static_cast<std::size_t>(audio.channels), nullptr);
    for (int offset = 0; offset < frames; offset += kBlockSize) {
        const int blockFrames = std::min(kBlockSize, frames - offset);
        for (int channel = 0; channel < audio.channels; ++channel) {
            channels[static_cast<std::size_t>(channel)] =
                audio.channelData(channel) + static_cast<std::size_t>(offset);
        }
        engine.process(channels.data(), audio.channels, blockFrames);
    }

    if (!mesh_render::writeWav(options.outputPath, audio, error)) {
        return kIoError;
    }

    const double peak = peakDbfs(audio);
    std::cout << "wrote " << frames << " frames @ " << audio.sampleRate << " Hz, " << audio.channels
              << " ch, peak " << (std::isfinite(peak) ? std::to_string(peak) : std::string("-inf"))
              << " dBFS -> " << options.outputPath << "\n";
    return kOk;
}

} // namespace

int main(int argc, char** argv) {
    Options options;
    std::string error;

    if (!parseArgs(argc, argv, options, error)) {
        std::cerr << "error: " << error << "\n\n";
        printUsage();
        return kUsageError;
    }

    if (options.help) {
        printUsage();
        return kOk;
    }

    const int result = runRender(options, error);
    if (result != kOk) {
        std::cerr << "error: " << error << "\n";
    }
    return result;
}
