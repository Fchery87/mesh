#pragma once

#include <algorithm>
#include <cmath>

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
//
// process() and OnePole::process() are inline so the gain cell's per-sample
// loop can inline them; ticket 05's CPU budget is tight enough that the
// cross-translation-unit call was measurable.
class TimingNetwork {
public:
    void prepare(double sampleRate, const Ballistics& ballistics) noexcept;
    // Update coefficients without resetting the capacitors; used for
    // automation/time-constant changes mid-stream.
    void retune(const Ballistics& ballistics) noexcept;
    void reset() noexcept;

    // Audio thread. `target` is the rectified sidechain level in volts.
    float process(float target) noexcept {
        const float clamped = std::clamp(std::isfinite(target) ? target : 0.0f, 0.0f, 1.0e6f);
        if (!programDependent_) {
            last_ = fast_.process(clamped);
            return last_;
        }

        // Track normalized compression activity, not absolute dB, so the program
        // detector behaves the same at any operating depth.
        const double history =
            processHistory(std::clamp(clamped / kProgramReferenceDb, 0.0f, 1.0f));
        const double releaseTau =
            std::min(baseReleaseTau_ * (1.0 + (programExtra_ * history * history)), maxReleaseTau_);
        setCoefficients(fast_.releaseA, fast_.releaseB, releaseTau, sampleRate_);
        last_ = fast_.process(clamped);
        return last_;
    }

    // Fast path for non-PDR modes when targetDb is already finite and >= 0.
    [[nodiscard]] float processFixedFinite(float targetDb) noexcept {
        last_ = fast_.process(targetDb);
        return last_;
    }

    [[nodiscard]] float value() const noexcept { return last_; }
    [[nodiscard]] bool isProgramDependent() const noexcept { return programDependent_; }
    [[nodiscard]] bool isAtRest(float epsilon = 1.0e-4f) const noexcept {
        const double eps = static_cast<double>(epsilon);
        return (std::fabs(last_) <= epsilon) && (std::fabs(fast_.state) <= eps) &&
               (std::fabs(fast_.previousInput) <= eps) && (std::fabs(historyState_) <= eps);
    }

private:
    static constexpr float kProgramReferenceDb = 12.0f;

    struct OnePole {
        double attackA = 0.0;
        double attackB = 0.0;
        double releaseA = 0.0;
        double releaseB = 0.0;
        double state = 0.0;
        double previousInput = 0.0;

        float process(float input) noexcept {
            const double x = static_cast<double>(input);
            const bool attacking = x > state;
            const double a = attacking ? attackA : releaseA;
            const double b = attacking ? attackB : releaseB;
            const double next = (b * (x + previousInput)) - (a * state);
            previousInput = x;
            state = std::clamp(next, 0.0, 1.0e6);
            return static_cast<float>(state);
        }

        void reset() noexcept {
            state = 0.0;
            previousInput = 0.0;
        }
    };

    static void setCoefficients(double& a, double& b, double tauSeconds,
                                double sampleRate) noexcept {
        const double tau = std::max(tauSeconds, 1.0e-9);
        const double k = 2.0 * tau * sampleRate;
        a = (1.0 - k) / (1.0 + k);
        b = 1.0 / (1.0 + k);
    }

    double processHistory(float input) noexcept {
        const double activity = std::clamp(static_cast<double>(input), 0.0, 1.0);
        const double alpha =
            (activity > historyState_) ? historyAttackAlpha_ : historyReleaseAlpha_;
        historyState_ += alpha * (activity - historyState_);
        historyState_ = std::clamp(historyState_, 0.0, 1.0);
        return historyState_;
    }

    OnePole fast_{};
    bool programDependent_ = false;
    double sampleRate_ = 48000.0;
    double baseReleaseTau_ = 0.3;
    double maxReleaseTau_ = 0.3;
    // Extra release range at full program history, as a multiple of the base
    // tau: (ceiling / base) - 1. Multiplied by the squared, normalized history.
    double programExtra_ = 0.0;
    // Program history runs in double with an exponential (rather than bilinear)
    // coefficient: the bilinear pole rounds to -1 in float for a multi-minute
    // time constant, which would make the history a pure integrator that never
    // discharges.
    double historyState_ = 0.0;
    double historyAttackAlpha_ = 0.0;
    double historyReleaseAlpha_ = 0.0;
    float last_ = 0.0f;
};

} // namespace mesh_dsp
