#include "mesh_dsp/timing_network.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {

constexpr float kLn9 = 2.1972245773362196f; // 10-90% of a one-pole step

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
        // The history capacitor charges over the sustained ceiling time.
        setCoefficients(history_.attackA, history_.attackB, maxReleaseTau_, sampleRate_);
        setCoefficients(history_.releaseA, history_.releaseB, maxReleaseTau_, sampleRate_);
        // Tuned so a 2 s sustained burst reaches the ceiling; the cap below
        // keeps longer program from exceeding the spec's "up to" value.
        const float historyAfter2s = 1.0f - std::exp(-2.0f / maxReleaseTau_);
        programGain_ =
            ((maxReleaseTau_ / baseReleaseTau_) - 1.0f) / std::max(historyAfter2s, 1.0e-4f);
    } else {
        programGain_ = 0.0f;
    }
    reset();
}

void TimingNetwork::reset() noexcept {
    fast_.reset();
    history_.reset();
    last_ = 0.0f;
}

float TimingNetwork::process(float target) noexcept {
    const float clamped = std::clamp(std::isfinite(target) ? target : 0.0f, 0.0f, 1.0e6f);

    if (!programDependent_) {
        last_ = fast_.process(clamped);
        return last_;
    }

    history_.process(clamped);
    const float releaseTau =
        std::min(baseReleaseTau_ * (1.0f + (programGain_ * history_.state)), maxReleaseTau_);
    setCoefficients(fast_.releaseA, fast_.releaseB, releaseTau, sampleRate_);
    last_ = fast_.process(clamped);
    return last_;
}

} // namespace mesh_dsp
