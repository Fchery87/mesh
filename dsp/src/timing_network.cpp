#include "mesh_dsp/timing_network.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {

constexpr float kLn9 = 2.1972245773362196f; // 10-90% of a one-pole step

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

void TimingNetwork::reset() noexcept {
    fast_.reset();
    historyState_ = 0.0;
    last_ = 0.0f;
}

} // namespace mesh_dsp
