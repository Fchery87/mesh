#pragma once

#include <cstdint>
#include <string>

#include "audio_buffer.h"

namespace mesh_render {

enum class SignalKind {
    Sine,
    Step,
    Sweep,
    PinkNoise,
    Silence,
};

[[nodiscard]] bool parseSignalKind(const std::string& text, SignalKind& out);
[[nodiscard]] const char* signalKindName(SignalKind kind);

struct SignalSpec {
    SignalKind kind = SignalKind::Sine;
    int sampleRate = 48000;
    int channels = 2;
    double seconds = 2.0;
    // Peak amplitude in dBFS for sine/step/sweep; RMS level in dBFS for pink
    // noise, so a "steady -18 dBFS pink" render does not drift with duration.
    double levelDbfs = -18.0;
    double frequencyHz = 1000.0;
    double sweepStartHz = 20.0;
    double sweepEndHz = 20000.0;
    double burstMs = 0.0; // 0 = the middle half of the file is high level
    std::uint32_t seed = 1;
};

// Deterministically renders a test signal into an interleaved buffer.
[[nodiscard]] AudioBuffer generate(const SignalSpec& spec);

} // namespace mesh_render
