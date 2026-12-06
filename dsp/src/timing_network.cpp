#include "mesh_dsp/timing_network.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {

constexpr float kLn9 = 2.1972245773362196f; // 10-90% of a one-pole step

// Program history reference depth from the spec's PDR acceptance criterion
// ("a 2 s sustained burst at 12 dB GR"). The history capacitor integrates
// target / kProgramReferenceDb so it measures sustained activity rather than
// absolute depth, which keeps the mapping independent of the operating point.
constexpr float kProgramReferenceDb = 12.0f;

// Time constant of the program-history capacitor. Independent of the RC row so
// a "sustained" burst means the same wall-clock duration at every position.
constexpr float kProgramHistoryTauMs = 2000.0f;

// 10-90% of a one-pole is ln(9) time constants.
float attackTauMs(float attackMs) noexcept {
    return std::max(attackMs, 1.0e-3f) / kLn9;
}

float clampNormalized(float value) noexcept {
    if (!std::isfinite(value)) {
        return 0.5f;
    }
    return std::clamp(value, 0.0f, 1.0f);
}

float logLerp(float low, float high, float normalized) noexcept {
    const float t = clampNormalized(normalized);
    return low * std::pow(high / low, t);
}

void setCoefficients(float& a, float& b, float tauSeconds, float sampleRate) noexcept {
    const float tau = std::max(tauSeconds, 1.0e-9f);
    const float k = 2.0f * tau * sampleRate;
    a = (1.0f - k) / (1.0f + k);
    b = 1.0f / (1.0f + k);
}

} // namespace

Ballistics ballisticsFor(TimeConstant timeConstant, float attackNormalized,
                         float releaseNormalized) noexcept {
    Ballistics ballistics{};
    switch (timeConstant) {
    case TimeConstant::Rc1:
        ballistics = {0.2f, 300.0f, 0.0f};
        break;
    case TimeConstant::Rc2:
        ballistics = {0.2f, 800.0f, 0.0f};
        break;
    case TimeConstant::Rc3:
        ballistics = {0.4f, 2000.0f, 0.0f};
        break;
    case TimeConstant::Rc4:
        ballistics = {0.8f, 5000.0f, 0.0f};
        break;
    case TimeConstant::Rc5:
        ballistics = {0.4f, 2000.0f, 10000.0f};
        break;
    case TimeConstant::Rc6:
        ballistics = {0.2f, 300.0f, 25000.0f};
        break;
    case TimeConstant::Var1:
        ballistics = {logLerp(0.1f, 4.5f, attackNormalized),
                      logLerp(30.0f, 1200.0f, releaseNormalized), 0.0f};
        break;
    case TimeConstant::Var2:
        ballistics = {logLerp(0.2f, 9.0f, attackNormalized),
                      logLerp(50.0f, 2400.0f, releaseNormalized), 0.0f};
        break;
    case TimeConstant::Var3:
        ballistics = {logLerp(0.4f, 18.0f, attackNormalized),
                      logLerp(110.0f, 4800.0f, releaseNormalized), 0.0f};
        break;
    case TimeConstant::Var4:
        ballistics = {logLerp(0.8f, 36.0f, attackNormalized),
                      logLerp(200.0f, 9600.0f, releaseNormalized), 0.0f};
        break;
    }
    return ballistics;
}

float TimingNetwork::OnePole::process(float input) noexcept {
    const bool attacking = input > state;
    const float a = attacking ? attackA : releaseA;
    const float b = attacking ? attackB : releaseB;
    const float next = (b * (input + previousInput)) - (a * state);
    previousInput = input;
    state = std::clamp(next, 0.0f, 1.0e6f);
    return state;
}

void TimingNetwork::OnePole::reset() noexcept {
    state = 0.0f;
    previousInput = 0.0f;
}

void TimingNetwork::prepare(double sampleRate, const Ballistics& ballistics) noexcept {
    sampleRate_ = static_cast<float>((sampleRate > 0.0) ? sampleRate : 48000.0);
    const float attackTau = attackTauMs(ballistics.attackMs) * 1.0e-3f;
    baseReleaseTau_ = std::max(ballistics.releaseMs, 0.1f) * 1.0e-3f;
    maxReleaseTau_ = std::max(ballistics.sustainedReleaseMs, 0.0f) * 1.0e-3f;

    setCoefficients(fast_.attackA, fast_.attackB, attackTau, sampleRate_);
    setCoefficients(fast_.releaseA, fast_.releaseB, baseReleaseTau_, sampleRate_);

    programDependent_ = (maxReleaseTau_ > (baseReleaseTau_ * 1.05f));
    if (programDependent_) {
        // Program history: charges over a fixed 2 s time constant and discharges
        // over 25x the row's ceiling, so a long burst reaches the "up to" value
        // while the memory still decays over minutes of silence. Coefficients
        // are exponential and kept in double: the bilinear pole rounds to -1 in
        // float for these time constants.
        const double historyAttackTau = kProgramHistoryTauMs * 1.0e-3;
        const double historyReleaseTau = 25.0 * static_cast<double>(maxReleaseTau_);
        historyAttackAlpha_ = 1.0 - std::exp(-1.0 / (historyAttackTau * sampleRate_));
        historyReleaseAlpha_ = 1.0 - std::exp(-1.0 / (historyReleaseTau * sampleRate_));
        // Full history reaches the row's "up to" ceiling; the release ratio is
        // 1 + programExtra * history^2 so a short burst contributes almost
        // nothing while a 2 s burst clears the spec's 2x minimum.
        programExtra_ = (maxReleaseTau_ / baseReleaseTau_) - 1.0f;
    } else {
        programExtra_ = 0.0f;
        historyAttackAlpha_ = 0.0;
        historyReleaseAlpha_ = 0.0;
    }
    reset();
}

float TimingNetwork::processHistory(float input) noexcept {
    const double activity = std::clamp(static_cast<double>(input), 0.0, 1.0);
    const double alpha = (activity > historyState_) ? historyAttackAlpha_ : historyReleaseAlpha_;
    historyState_ += alpha * (activity - historyState_);
    historyState_ = std::clamp(historyState_, 0.0, 1.0);
    return static_cast<float>(historyState_);
}

void TimingNetwork::reset() noexcept {
    fast_.reset();
    historyState_ = 0.0;
    last_ = 0.0f;
}

float TimingNetwork::process(float target) noexcept {
    const float clamped = std::clamp(std::isfinite(target) ? target : 0.0f, 0.0f, 1.0e6f);

    if (!programDependent_) {
        last_ = fast_.process(clamped);
        return last_;
    }

    // Track normalized compression activity, not absolute dB, so the program
    // detector behaves the same at any operating depth.
    const float history = processHistory(std::clamp(clamped / kProgramReferenceDb, 0.0f, 1.0f));
    const float releaseTau =
        std::min(baseReleaseTau_ * (1.0f + (programExtra_ * history * history)), maxReleaseTau_);
    setCoefficients(fast_.releaseA, fast_.releaseB, releaseTau, sampleRate_);
    last_ = fast_.process(clamped);
    return last_;
}

} // namespace mesh_dsp
