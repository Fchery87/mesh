#pragma once

#include <cmath>

#include <juce_core/juce_core.h>

namespace mesh::ui {

struct TimeModeInfo {
    const char* id;
    float attackMinMs;
    float attackMaxMs;
    float releaseMinMs;
    float releaseMaxMs;
    bool programDependent;
    bool variable;
};

inline constexpr TimeModeInfo kTimeModes[10] = {
    {"1", 0.2f, 0.2f, 300.0f, 300.0f, false, false},
    {"2", 0.2f, 0.2f, 800.0f, 800.0f, false, false},
    {"3", 0.4f, 0.4f, 2000.0f, 2000.0f, false, false},
    {"4", 0.8f, 0.8f, 5000.0f, 5000.0f, false, false},
    {"5", 0.4f, 0.4f, 2000.0f, 10000.0f, true, false},
    {"6", 0.2f, 0.2f, 300.0f, 25000.0f, true, false},
    {"VAR1", 0.1f, 4.5f, 30.0f, 1200.0f, false, true},
    {"VAR2", 0.2f, 9.0f, 50.0f, 2400.0f, false, true},
    {"VAR3", 0.4f, 18.0f, 110.0f, 4800.0f, false, true},
    {"VAR4", 0.8f, 36.0f, 200.0f, 9600.0f, false, true},
};

inline int clampTimeMode(float rawValue) {
    return juce::jlimit(0, 9, static_cast<int>(std::lround(rawValue)));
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
    return value < 20.0f ? juce::String("Off")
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
    const auto& mode = kTimeModes[clampTimeMode(static_cast<float>(modeIndex))];
    const float ms = mode.attackMinMs +
                     ((mode.attackMaxMs - mode.attackMinMs) * juce::jlimit(0.0f, 1.0f, normalized));
    return juce::String(ms, 1) + " ms";
}

inline juce::String formatReleaseMs(int modeIndex, float normalized) {
    const auto& mode = kTimeModes[clampTimeMode(static_cast<float>(modeIndex))];
    const float ms = mode.releaseMinMs + ((mode.releaseMaxMs - mode.releaseMinMs) *
                                          juce::jlimit(0.0f, 1.0f, normalized));
    if (ms >= 1000.0f) {
        return juce::String(ms / 1000.0f, 2) + " s";
    }
    return juce::String(static_cast<int>(std::lround(ms))) + " ms";
}

inline juce::String formatFixedRelease(float ms) {
    if (ms >= 1000.0f) {
        return juce::String(ms / 1000.0f, 1) + "s";
    }
    return juce::String(static_cast<int>(std::lround(ms))) + "ms";
}

inline juce::String formatTimeSummary(int modeIndex, float attack, float release) {
    const auto& mode = kTimeModes[clampTimeMode(static_cast<float>(modeIndex))];
    if (mode.variable) {
        return juce::String(mode.id) + dotSeparator() + formatAttackMs(modeIndex, attack) + " / " +
               formatReleaseMs(modeIndex, release);
    }
    juce::String releaseText;
    if (mode.releaseMinMs == mode.releaseMaxMs) {
        releaseText = formatFixedRelease(mode.releaseMinMs);
    } else {
        releaseText = juce::String(mode.releaseMinMs / 1000.0f, 1) + "-" +
                      juce::String(static_cast<int>(std::lround(mode.releaseMaxMs / 1000.0f))) +
                      "s";
    }
    return juce::String("TC ") + mode.id + dotSeparator() + juce::String(mode.attackMinMs, 1) +
           "ms / " + releaseText;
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
    if (hpfSnap && (clamped > 0.0f) && (clamped < 20.0f)) {
        clamped = 20.0f;
    }
    result = clamped;
    return true;
}

} // namespace mesh::ui
