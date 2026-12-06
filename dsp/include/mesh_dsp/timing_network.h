#pragma once

#include "mesh_dsp/params.h"

namespace mesh_dsp {

// Ballistics for one Time Constant position.
struct Ballistics {
    float attackMs = 0.2f;
    float releaseMs = 300.0f;
    // Program-dependent release: a second capacitor accumulates program
    // history and lengthens the release up to this ceiling. 0 disables it.
    float sustainedReleaseMs = 0.0f;
};

// Maps a Time Constant position plus the normalized VAR knobs to ballistics.
// RC1-RC6 are fixed; VAR1-VAR4 interpolate logarithmically between the spec's
// endpoints.
[[nodiscard]] Ballistics ballisticsFor(TimeConstant timeConstant, float attackNormalized = 0.5f,
                                       float releaseNormalized = 0.5f) noexcept;

// Bilinear (trapezoidal) RC integrator, one or two capacitors.
//
// Rate-independent by construction: the one-pole is discretized with the
// bilinear transform, so the measured 10-90% attack and 63.2% release stay the
// same from 44.1 to 192 kHz. No allocation, no transcendentals in process().
//
// Two-capacitor mode: the fast capacitor holds the gain reduction, while a
// slow history capacitor integrates a normalized activity signal (target /
// 12 dB, clamped to 1) so the program detector is depth-independent. The
// squared history lengthens the fast capacitor's release from the base rate up
// to the ballistics' sustained ceiling. A 50 ms burst barely charges the
// history and releases at the base rate; a multi-second burst approaches the
// ceiling. The 12 dB reference is the spec's PDR acceptance depth.
class TimingNetwork {
public:
    void prepare(double sampleRate, const Ballistics& ballistics) noexcept;
    void reset() noexcept;

    // Audio thread. `target` is the rectified sidechain level in volts.
    float process(float target) noexcept;

    [[nodiscard]] float value() const noexcept { return last_; }
    [[nodiscard]] bool isProgramDependent() const noexcept { return programDependent_; }

private:
    struct OnePole {
        float attackA = 0.0f;
        float attackB = 0.0f;
        float releaseA = 0.0f;
        float releaseB = 0.0f;
        float state = 0.0f;
        float previousInput = 0.0f;

        float process(float input) noexcept;
        void reset() noexcept;
    };

    OnePole fast_{};
    bool programDependent_ = false;
    float sampleRate_ = 48000.0f;
    float baseReleaseTau_ = 0.3f;
    float maxReleaseTau_ = 0.3f;
    // Extra release range at full program history, as a multiple of the base
    // tau: (ceiling / base) - 1. Multiplied by the squared, normalized history.
    float programExtra_ = 0.0f;
    // Program history runs in double with an exponential (rather than bilinear)
    // coefficient: the bilinear pole rounds to -1 in float for a multi-minute
    // time constant, which would make the history a pure integrator that never
    // discharges.
    double historyState_ = 0.0;
    double historyAttackAlpha_ = 0.0;
    double historyReleaseAlpha_ = 0.0;
    [[nodiscard]] float processHistory(float input) noexcept;
    float last_ = 0.0f;
};

} // namespace mesh_dsp
