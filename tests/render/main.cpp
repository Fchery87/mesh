#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "audio_buffer.h"
#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/params.h"
#include "mesh_dsp/var_mu_cell.h"
#include "pipeline.h"
#include "reference_cell.h"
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
    std::string cell;
    float reductionDb = 0.0f;
    float controlVolts = 0.0f;
    bool reductionSpecified = false;
    bool controlSpecified = false;
    bool signalSpecified = false;
    bool signalShapeSpecified = false;
    bool engineParametersSpecified = false;
    bool unappliedParametersSpecified = false;
    bool inputFlagsIgnored = false;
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
              << "  --db is a peak level for sine/step/sweep and an RMS level for pink.\n"
              << "\n"
              << "Signal options:\n"
              << "  --rate <hz>          Sample rate (8000..384000, default 48000)\n"
              << "  --seconds <s>        Duration in seconds (default 2)\n"
              << "  --channels <1|2>     Channel count (default 2)\n"
              << "  --db <dbfs>          Level (peak, or RMS for pink; default -18)\n"
              << "  --freq <hz>          Sine/step frequency (default 1000)\n"
              << "  --sweep-start <hz>   Sweep start frequency (default 20)\n"
              << "  --sweep-end <hz>     Sweep end frequency (default 20000)\n"
              << "  --burst-ms <ms>      Step burst length (0 = middle half, default)\n"
              << "  --noise-seed <n>     Pink noise seed (default 1)\n"
              << "\n"
              << "Engine options:\n"
              << "  --input-db <db>      Input trim, -20..+20\n"
              << "  --threshold <0..10>  Detector threshold\n"
              << "  --bias <0..10>       Tube bias\n"
              << "  --output-db <db>     Output trim, -18..+18\n"
              << "  --time <1..10>       Time constant: 1-6 = RC, 7-10 = VAR1-VAR4\n"
              << "  --attack <0..1>      VAR attack knob\n"
              << "  --release <0..1>     VAR release knob\n"
              << "  --mix <0..1>         Dry/wet blend\n"
              << "  --balance <-1..1>    Push-pull balance trim\n"
              << "  --thd <0..2>         THD/Color, 1 = 100%\n"
              << "  --link <0..1>        Detector Link\n"
              << "  --calibration <dbfs> Calibration reference, -24..-10\n"
              << "  --topology <lr|ms>   Stereo topology\n"
              << "  --oversampling <1|2|4|8>\n"
              << "  --phase <min|linear>\n"
              << "  --source <internal|external>\n"
              << "  --hpf <hz>           Sidechain HPF, 0 (off) or 20..400\n"
              << "  --tilt <db>          Sidechain tilt, -6..+6\n"
              << "  --tap <feedback|feedforward>\n"
              << "  --listen             Sidechain listen\n"
              << "  --auto-gain          Auto Gain\n"
              << "  --unit-seed <0..9999> Unit Seed\n"
              << "  --delta              Delta monitoring\n"
              << "  --bypass             True Bypass\n"
              << "  --no-tone-chain      Bypass transformers/output stage (measurement)\n"
              << "  --adaa               Enable 1st-order ADAA on the output stage (experiment)\n"
              << "\n"
              << "Validation:\n"
              << "  --cell <none|rc1|varmu>  Gain cell for measurement (default none)\n"
              << "  --reduction-db <0..30>   Static operating point for the varmu cell\n"
              << "  --control <0..40>        Raw control voltage for the varmu cell\n"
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

bool parseTimeConstant(const std::string& text, mesh_dsp::TimeConstant& out) {
    int value = 0;
    if (!parseInt(text, value) || value < 1 || value > 10) {
        return false;
    }
    out = static_cast<mesh_dsp::TimeConstant>(value);
    return true;
}

bool parseOversampling(const std::string& text, mesh_dsp::OversamplingFactor& out) {
    int value = 0;
    if (!parseInt(text, value)) {
        return false;
    }
    switch (value) {
    case 1:
        out = mesh_dsp::OversamplingFactor::Off;
        return true;
    case 2:
        out = mesh_dsp::OversamplingFactor::X2;
        return true;
    case 4:
        out = mesh_dsp::OversamplingFactor::X4;
        return true;
    case 8:
        out = mesh_dsp::OversamplingFactor::X8;
        return true;
    default:
        return false;
    }
}

bool parsePhaseMode(const std::string& text, mesh_dsp::PhaseMode& out) {
    if (text == "min") {
        out = mesh_dsp::PhaseMode::MinimumPhase;
        return true;
    }
    if (text == "linear") {
        out = mesh_dsp::PhaseMode::LinearPhase;
        return true;
    }
    return false;
}

bool parseTopology(const std::string& text, mesh_dsp::StereoTopology& out) {
    if (text == "lr") {
        out = mesh_dsp::StereoTopology::LeftRight;
        return true;
    }
    if (text == "ms") {
        out = mesh_dsp::StereoTopology::MidSide;
        return true;
    }
    return false;
}

bool parseSource(const std::string& text, mesh_dsp::SidechainSource& out) {
    if (text == "internal") {
        out = mesh_dsp::SidechainSource::Internal;
        return true;
    }
    if (text == "external") {
        out = mesh_dsp::SidechainSource::External;
        return true;
    }
    return false;
}

bool parseTap(const std::string& text, mesh_dsp::SidechainTap& out) {
    if (text == "feedback") {
        out = mesh_dsp::SidechainTap::Feedback;
        return true;
    }
    if ((text == "feedforward") || (text == "feed-forward")) {
        out = mesh_dsp::SidechainTap::FeedForward;
        return true;
    }
    return false;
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

        if ((arg == "--help") || (arg == "-h")) {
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
        } else if (arg == "--cell") {
            std::string text;
            if (!takeValue("--cell", text)) {
                return false;
            }
            if ((text != "none") && (text != "rc1") && (text != "varmu")) {
                error = "--cell must be none, rc1, or varmu";
                return false;
            }
            options.cell = (text == "none") ? std::string() : text;
        } else if (arg == "--reduction-db") {
            if (!takeFloat("--reduction-db", options.reductionDb)) {
                return false;
            }
            options.reductionSpecified = true;
        } else if (arg == "--control") {
            if (!takeFloat("--control", options.controlVolts)) {
                return false;
            }
            options.controlSpecified = true;
        } else if (arg == "--rate") {
            if (!takeInt("--rate", options.spec.sampleRate)) {
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--seconds") {
            if (!takeDouble("--seconds", options.spec.seconds)) {
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--channels") {
            if (!takeInt("--channels", options.spec.channels)) {
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--db") {
            if (!takeDouble("--db", options.spec.levelDbfs)) {
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--freq") {
            if (!takeDouble("--freq", options.spec.frequencyHz)) {
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--sweep-start") {
            if (!takeDouble("--sweep-start", options.spec.sweepStartHz)) {
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--sweep-end") {
            if (!takeDouble("--sweep-end", options.spec.sweepEndHz)) {
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--burst-ms") {
            if (!takeDouble("--burst-ms", options.spec.burstMs)) {
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--noise-seed") {
            std::string text;
            if (!takeValue("--noise-seed", text)) {
                return false;
            }
            if (!parseUint32(text, options.spec.seed)) {
                error = "invalid --noise-seed value: '" + text + "'";
                return false;
            }
            options.signalShapeSpecified = true;
        } else if (arg == "--input-db") {
            if (!takeFloat("--input-db", options.engineParams.channel[0].inputDb)) {
                return false;
            }
            options.engineParams.channel[1].inputDb = options.engineParams.channel[0].inputDb;
            options.engineParametersSpecified = true;
            options.unappliedParametersSpecified = true;
        } else if (arg == "--threshold") {
            if (!takeFloat("--threshold", options.engineParams.channel[0].threshold)) {
                return false;
            }
            options.engineParams.channel[1].threshold = options.engineParams.channel[0].threshold;
            options.engineParametersSpecified = true;
        } else if (arg == "--bias") {
            if (!takeFloat("--bias", options.engineParams.channel[0].bias)) {
                return false;
            }
            options.engineParams.channel[1].bias = options.engineParams.channel[0].bias;
            options.engineParametersSpecified = true;
        } else if (arg == "--output-db") {
            if (!takeFloat("--output-db", options.engineParams.channel[0].outputDb)) {
                return false;
            }
            options.engineParams.channel[1].outputDb = options.engineParams.channel[0].outputDb;
            options.engineParametersSpecified = true;
            options.unappliedParametersSpecified = true;
        } else if (arg == "--attack") {
            if (!takeFloat("--attack", options.engineParams.channel[0].attack)) {
                return false;
            }
            options.engineParams.channel[1].attack = options.engineParams.channel[0].attack;
            options.engineParametersSpecified = true;
        } else if (arg == "--release") {
            if (!takeFloat("--release", options.engineParams.channel[0].release)) {
                return false;
            }
            options.engineParams.channel[1].release = options.engineParams.channel[0].release;
            options.engineParametersSpecified = true;
        } else if (arg == "--time") {
            std::string text;
            if (!takeValue("--time", text)) {
                return false;
            }
            if (!parseTimeConstant(text, options.engineParams.channel[0].timeConstant)) {
                error = "--time must be 1..10 (1-6 RC, 7-10 VAR1-VAR4)";
                return false;
            }
            options.engineParams.channel[1].timeConstant =
                options.engineParams.channel[0].timeConstant;
            options.engineParametersSpecified = true;
        } else if (arg == "--mix") {
            if (!takeFloat("--mix", options.engineParams.global.mix)) {
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--balance") {
            if (!takeFloat("--balance", options.engineParams.global.balance)) {
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--thd") {
            if (!takeFloat("--thd", options.engineParams.global.thdColor)) {
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--link") {
            if (!takeFloat("--link", options.engineParams.global.detectorLink)) {
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--calibration") {
            if (!takeFloat("--calibration", options.engineParams.global.calibrationDbfs)) {
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--topology") {
            std::string text;
            if (!takeValue("--topology", text)) {
                return false;
            }
            if (!parseTopology(text, options.engineParams.global.topology)) {
                error = "--topology must be lr or ms";
                return false;
            }
            options.engineParametersSpecified = true;
            options.unappliedParametersSpecified = true;
        } else if (arg == "--oversampling") {
            std::string text;
            if (!takeValue("--oversampling", text)) {
                return false;
            }
            if (!parseOversampling(text, options.engineParams.config.liveOversampling)) {
                error = "--oversampling must be 1, 2, 4, or 8";
                return false;
            }
            // An offline render is rendered, not monitored, so set both.
            options.engineParams.config.renderOversampling =
                options.engineParams.config.liveOversampling;
            options.engineParametersSpecified = true;
        } else if (arg == "--phase") {
            std::string text;
            if (!takeValue("--phase", text)) {
                return false;
            }
            if (!parsePhaseMode(text, options.engineParams.config.phaseMode)) {
                error = "--phase must be min or linear";
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--source") {
            std::string text;
            if (!takeValue("--source", text)) {
                return false;
            }
            if (!parseSource(text, options.engineParams.global.source)) {
                error = "--source must be internal or external";
                return false;
            }
            options.engineParametersSpecified = true;
            options.unappliedParametersSpecified = true;
        } else if (arg == "--hpf") {
            if (!takeFloat("--hpf", options.engineParams.global.sidechainHpfHz)) {
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--tilt") {
            if (!takeFloat("--tilt", options.engineParams.global.sidechainTiltDb)) {
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--tap") {
            std::string text;
            if (!takeValue("--tap", text)) {
                return false;
            }
            if (!parseTap(text, options.engineParams.global.tap)) {
                error = "--tap must be feedback or feedforward";
                return false;
            }
            options.engineParametersSpecified = true;
        } else if (arg == "--listen") {
            options.engineParams.global.sidechainListen = true;
            options.engineParametersSpecified = true;
            options.unappliedParametersSpecified = true;
        } else if (arg == "--auto-gain") {
            options.engineParams.global.autoGain = true;
            options.engineParametersSpecified = true;
            options.unappliedParametersSpecified = true;
        } else if (arg == "--unit-seed") {
            std::string text;
            if (!takeValue("--unit-seed", text)) {
                return false;
            }
            int value = 0;
            if (!parseInt(text, value) || value < 0 || value > 9999) {
                error = "--unit-seed must be between 0 and 9999";
                return false;
            }
            options.engineParams.config.unitSeed = value;
            options.engineParametersSpecified = true;
        } else if (arg == "--delta") {
            options.engineParams.global.delta = true;
            options.engineParametersSpecified = true;
        } else if (arg == "--bypass") {
            options.engineParams.global.trueBypass = true;
            options.engineParametersSpecified = true;
        } else if (arg == "--no-tone-chain") {
            options.engineParams.global.toneChain = false;
            options.engineParametersSpecified = true;
        } else if (arg == "--adaa") {
            options.engineParams.config.outputAdaa = true;
            options.engineParametersSpecified = true;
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
    // up to 47.5% of the rate, which is where the generator clamps.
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
    if (!inRange(options.reductionDb, 0.0, 30.0)) {
        error = "--reduction-db must be between 0 and 30";
        return false;
    }
    if (!inRange(options.controlVolts, 0.0, 40.0)) {
        error = "--control must be between 0 and 40 volts";
        return false;
    }
    if ((options.reductionSpecified || options.controlSpecified) && (options.cell != "varmu")) {
        error = "--reduction-db and --control require --cell varmu";
        return false;
    }
    if (options.reductionSpecified && options.controlSpecified) {
        error = "--reduction-db and --control are mutually exclusive";
        return false;
    }
    if ((options.spec.burstMs > 0.0) && (options.spec.burstMs > options.spec.seconds * 1000.0)) {
        error = "--burst-ms cannot exceed --seconds";
        return false;
    }
    if ((options.spec.kind == mesh_render::SignalKind::PinkNoise) && options.inputPath.empty() &&
        (options.spec.levelDbfs > -12.0)) {
        error = "pink noise has ~12 dB crest factor; --db above -12 dBFS would clip. "
                "Lower the level or use a different signal.";
        return false;
    }
    if (!options.inputPath.empty() && options.signalShapeSpecified) {
        // The file's own rate and channel count win; say so instead of letting
        // a caller believe --rate 96000 applied.
        options.inputFlagsIgnored = true;
    }
    if (options.inputPath.empty()) {
        const double estimatedBytes = options.spec.seconds *
                                      static_cast<double>(options.spec.sampleRate) *
                                      static_cast<double>(options.spec.channels) * sizeof(float);
        if (estimatedBytes > static_cast<double>(mesh_render::kMaxAudioBytes)) {
            error = "requested render exceeds the 512 MiB safety limit";
            return false;
        }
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
    if (!inRange(options.engineParams.channel[0].attack, 0.0, 1.0) ||
        !inRange(options.engineParams.channel[0].release, 0.0, 1.0)) {
        error = "--attack and --release must be between 0 and 1";
        return false;
    }
    if (!inRange(global.mix, 0.0, 1.0)) {
        error = "--mix must be between 0 and 1";
        return false;
    }
    if (!inRange(global.balance, -1.0, 1.0)) {
        error = "--balance must be between -1 and 1";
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
    if (!inRange(global.sidechainHpfHz, 0.0f, mesh_dsp::kSidechainHpfMaxHz) ||
        ((global.sidechainHpfHz > 0.0f) && (global.sidechainHpfHz < 20.0f))) {
        error = "--hpf must be 0 (off) or between 20 and 400 Hz";
        return false;
    }
    if (!inRange(global.sidechainTiltDb, -mesh_dsp::kSidechainTiltMaxDb,
                 mesh_dsp::kSidechainTiltMaxDb)) {
        error = "--tilt must be between -6 and +6 dB";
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

    if ((audio.channels < 1) || (audio.channels > 2)) {
        error = "input must be mono or stereo";
        return kIoError;
    }

    mesh_dsp::MeshEngine engine;
    engine.prepare(static_cast<double>(audio.sampleRate), kBlockSize);
    engine.setMono(audio.channels == 1);
    engine.setParams(options.engineParams);

    mesh_render::ReferenceGainCell referenceCell;
    mesh_dsp::VarMuCell varMuCell;
    if (options.cell == "rc1") {
        engine.setGainCell(&referenceCell);
    } else if (options.cell == "varmu") {
        engine.setGainCell(&varMuCell);
        // Reset() clears the control voltage, so apply it after installation.
        if (options.reductionSpecified) {
            varMuCell.setControlVoltage(
                varMuCell.controlVoltageForReductionDb(options.reductionDb));
        } else if (options.controlSpecified) {
            varMuCell.setControlVoltage(options.controlVolts);
        }
    }

    mesh_render::processInterleaved(audio, engine, kBlockSize);

    if (!mesh_render::writeWav(options.outputPath, audio, error)) {
        return kIoError;
    }

    const double peak = peakDbfs(audio);
    std::cout << "wrote " << audio.frames() << " frames @ " << audio.sampleRate << " Hz, "
              << audio.channels << " ch, latency " << engine.latencySamples() << " samples, peak "
              << (std::isfinite(peak) ? std::to_string(peak) : std::string("-inf")) << " dBFS -> "
              << options.outputPath << "\n";
    return kOk;
}

} // namespace

int main(int argc, char** argv) {
    Options options;
    std::string error;

    try {
        if (!parseArgs(argc, argv, options, error)) {
            std::cerr << "error: " << error << "\n\n";
            printUsage();
            return kUsageError;
        }

        if (options.help) {
            printUsage();
            return kOk;
        }

        if (options.inputFlagsIgnored) {
            std::cerr << "warning: signal-shaping flags (--rate/--channels/--db/--freq/"
                         "--seconds/--sweep-*/--burst-ms) are ignored with --in; the WAV's own "
                         "rate and channel count are used\n";
        }

        const int result = runRender(options, error);
        if (result != kOk) {
            std::cerr << "error: " << error << "\n";
        }
        return result;
    } catch (const std::exception& exception) {
        std::cerr << "error: " << exception.what() << "\n";
        return kIoError;
    } catch (...) {
        std::cerr << "error: unexpected failure while rendering\n";
        return kIoError;
    }
}
