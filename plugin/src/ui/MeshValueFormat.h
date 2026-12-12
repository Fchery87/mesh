#pragma once

#include <cmath>

#include <juce_core/juce_core.h>

#include "mesh_dsp/params.h"
#include "mesh_dsp/timing_network.h"

namespace mesh::ui {

struct TimeModeInfo {
    const char* id;
    bool programDependent;
    bool variable;
};

inline constexpr TimeModeInfo kTimeModes[10] = {
    {"1", false, false},   {"2", false, false},   {"3", false, false},   {"4", false, false},
    {"5", true, false},    {"6", true, false},    {"VAR1", false, true}, {"VAR2", false, true},
    {"VAR3", false, true}, {"VAR4", false, true},
};

inline int clampTimeMode(float rawValue) {
    return juce::jlimit(0, 9, static_cast<int>(std::lround(rawValue)));
}

inline mesh_dsp::Ballistics timeModeBallistics(int modeIndex, float attackNormalized,
                                               float releaseNormalized) {
    const int clamped = clampTimeMode(static_cast<float>(modeIndex));
    return mesh_dsp::ballisticsFor(static_cast<mesh_dsp::TimeConstant>(clamped + 1),
                                   juce::jlimit(0.0f, 1.0f, attackNormalized),
                                   juce::jlimit(0.0f, 1.0f, releaseNormalized));
}

inline juce::String formatSignedDb(float value) {
    return juce::String(value >= 0.0f ? "+" : "") + juce::String(value, 1) + " dB";
}

inline juce::String dotSeparator() {
    return juce::String::fromUTF8(" \xC2\xB7 ");
}

inline juce::String formatUnitless(float value) {
    return juce::String::formatted("%.2f", value);
}

inline juce::String formatPercent(float value) {
    return juce::String(static_cast<int>(std::lround(value))) + "%";
}

inline juce::String formatHpf(float value) {
    return value < mesh_dsp::kSidechainHpfMinHz
               ? juce::String("Off")
               : juce::String(static_cast<int>(std::lround(value))) + " Hz";
}

inline juce::String formatCalibration(float value) {
    return juce::String(value, 1) + " dBFS";
}

inline juce::String formatBalance(float value) {
    if (std::abs(value) < 0.5f) {
        return "0% (NULL)";
    }
    return juce::String(value > 0.0f ? "+" : "") +
           juce::String(static_cast<int>(std::lround(value))) + "%";
}

inline juce::String formatAttackMs(int modeIndex, float normalized) {
    const auto b = timeModeBallistics(modeIndex, normalized, 0.5f);
    return juce::String(b.attackMs, 1) + " ms";
}

inline juce::String formatReleaseMs(int modeIndex, float normalized) {
    const auto b = timeModeBallistics(modeIndex, 0.5f, normalized);
    if (b.releaseMs >= 1000.0f) {
        return juce::String(b.releaseMs / 1000.0f, 2) + " s";
    }
    return juce::String(static_cast<int>(std::lround(b.releaseMs))) + " ms";
}

inline juce::String formatFixedRelease(float ms) {
    if (ms >= 1000.0f) {
        return juce::String(ms / 1000.0f, 1) + "s";
    }
    return juce::String(static_cast<int>(std::lround(ms))) + "ms";
}

inline juce::String formatTimeSummary(int modeIndex, float attack, float release) {
    const int clamped = clampTimeMode(static_cast<float>(modeIndex));
    const auto& mode = kTimeModes[clamped];
    const auto b = timeModeBallistics(clamped, attack, release);
    if (mode.variable) {
        return juce::String(mode.id) + dotSeparator() + formatAttackMs(clamped, attack) + " / " +
               formatReleaseMs(clamped, release);
    }
    juce::String releaseText;
    if (b.sustainedReleaseMs > b.releaseMs) {
        releaseText = juce::String(b.releaseMs / 1000.0f, 1) + "-" +
                      juce::String(static_cast<int>(std::lround(b.sustainedReleaseMs / 1000.0f))) +
                      "s";
    } else {
        releaseText = formatFixedRelease(b.releaseMs);
    }
    return juce::String("TC ") + mode.id + dotSeparator() + juce::String(b.attackMs, 1) + "ms / " +
           releaseText;
}

inline juce::String formatLatency(int samples, double sampleRate) {
    const double ms =
        (sampleRate > 0.0) ? (static_cast<double>(samples) * 1000.0 / sampleRate) : 0.0;
    return juce::String(samples) + " smp (" + juce::String(ms, 2) + " ms)";
}

// Shared by every rotary knob and by mesh_plugin_tests. Strips unit suffixes,
// parses the number, clamps it and applies the HPF Off/20 Hz snap.
inline bool parseParameterText(const juce::String& text, float minimum, float maximum, bool hpfSnap,
                               float& result) {
    juce::String filtered;
    for (const auto character : text) {
        if (juce::CharacterFunctions::isDigit(character) || (character == '.') ||
            (character == '-') || (character == '+')) {
            filtered += character;
        }
    }
    if (filtered.isEmpty() || (filtered == "-") || (filtered == "+") || (filtered == ".")) {
        return false;
    }
    const float parsed = filtered.getFloatValue();
    if (!std::isfinite(parsed)) {
        return false;
    }
    float clamped = juce::jlimit(minimum, maximum, parsed);
    if (hpfSnap && (clamped > 0.0f) && (clamped < mesh_dsp::kSidechainHpfMinHz)) {
        clamped = mesh_dsp::kSidechainHpfMinHz;
    }
    result = clamped;
    return true;
}

} // namespace mesh::ui
