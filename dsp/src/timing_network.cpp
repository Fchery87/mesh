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
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    retune(ballistics);
    reset();
}

void TimingNetwork::retune(const Ballistics& ballistics) noexcept {
    const double attackTau = static_cast<double>(attackTauMs(ballistics.attackMs)) * 1.0e-3;
    baseReleaseTau_ = static_cast<double>(std::max(ballistics.releaseMs, 0.1f)) * 1.0e-3;
    maxReleaseTau_ = static_cast<double>(std::max(ballistics.sustainedReleaseMs, 0.0f)) * 1.0e-3;

    setCoefficients(fast_.attackA, fast_.attackB, attackTau, sampleRate_);
    setCoefficients(fast_.releaseA, fast_.releaseB, baseReleaseTau_, sampleRate_);

    programDependent_ = (maxReleaseTau_ > (baseReleaseTau_ * 1.05));
    if (programDependent_) {
        // Program history: charges over a fixed 2 s time constant and discharges
        // over 25x the row's ceiling.
        const double historyAttackTau = static_cast<double>(kProgramHistoryTauMs) * 1.0e-3;
        const double historyReleaseTau = 25.0 * maxReleaseTau_;
        historyAttackAlpha_ = 1.0 - std::exp(-1.0 / (historyAttackTau * sampleRate_));
        historyReleaseAlpha_ = 1.0 - std::exp(-1.0 / (historyReleaseTau * sampleRate_));
        programExtra_ = (maxReleaseTau_ / baseReleaseTau_) - 1.0;
    } else {
        programExtra_ = 0.0;
        historyAttackAlpha_ = 0.0;
        historyReleaseAlpha_ = 0.0;
    }
}

void TimingNetwork::reset() noexcept {
    fast_.reset();
    historyState_ = 0.0;
    last_ = 0.0f;
}

} // namespace mesh_dsp
