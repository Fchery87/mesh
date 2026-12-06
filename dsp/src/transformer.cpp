#include "mesh_dsp/transformer.h"

#include <algorithm>
#include <cmath>

#include "mesh_dsp/fast_math.h"

namespace mesh_dsp {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr float kStateEpsilon = 1.0e-4f;
} // namespace

void Transformer::prepare(double sampleRate, float highPassHz, float saturationDrive) noexcept {
    const double rate = (sampleRate > 0.0) ? sampleRate : 48000.0;
    drive_ = saturationDrive;

    // Exact DC blocker: H(z) = (1 - z^-1)/(1 - a z^-1), so the DC zero is
    // structural and does not lose precision the way a low-frequency biquad's
    // coefficient cancellation does. 4 Hz leaves 20 Hz within +/-0.2 dB.
    dcCoefficient_ = static_cast<float>(std::exp((-2.0 * kPi * highPassHz) / rate));

    // Rate-independent elliptic low-pass, passband 0.84 Nyquist, stop 0.98
    // Nyquist, 0.05 dB ripple, 60 dB stopband (scipy.signal.ellip order 4).
    lowPass1_ = {0.56506130697517221f, 1.1283239853507914f, 0.5650613069751721f,
                 1.1910308797531406f, 0.39736558352903689f};
    lowPass2_ = {1.0f, 1.9820479938729534f, 0.99999999999999978f, 1.6690076961780402f,
                 0.8254961154723861f};

    // Flux extraction at ~150 Hz; the LF-weighted saturation only touches this
    // band, so the high frequencies remain linear.
    fluxCoefficient_ = static_cast<float>(1.0 - std::exp((-2.0 * kPi * 150.0) / rate));
    reset();
    prepared_ = true;
}

void Transformer::reset() noexcept {
    for (int ch = 0; ch < 2; ++ch) {
        lowPass1State_[ch] = {};
        lowPass2State_[ch] = {};
        dcPreviousInput_[ch] = 0.0f;
        dcPreviousOutput_[ch] = 0.0f;
        flux_[ch] = 0.0f;
    }
}

void Transformer::process(float* left, float* right, int numSamples, float color) noexcept {
    if (!prepared_ || (color <= 0.0f) || (numSamples <= 0)) {
        return;
    }
    const float drive = drive_ * color;
    if (drive <= 1.0e-6f) {
        return;
    }

    for (int ch = 0; ch < 2; ++ch) {
        float* samples = (ch == 0) ? left : right;
        if (samples == nullptr) {
            continue;
        }
        State& lowPass1State = lowPass1State_[ch];
        State& lowPass2State = lowPass2State_[ch];
        float flux = flux_[ch];
        for (int i = 0; i < numSamples; ++i) {
            const float input = samples[i];
            const float highPassed =
                input - dcPreviousInput_[ch] + (dcCoefficient_ * dcPreviousOutput_[ch]);
            dcPreviousInput_[ch] = input;
            dcPreviousOutput_[ch] = highPassed;
            float x = processBiquad(lowPass1_, lowPass1State, highPassed);
            x = processBiquad(lowPass2_, lowPass2State, x);
            flux += fluxCoefficient_ * (x - flux);
            const float saturated = fastTanh(flux * drive) / drive;
            samples[i] = x - flux + saturated;
        }
        flux_[ch] = flux;
    }
}

bool Transformer::isAtRest() const noexcept {
    for (int ch = 0; ch < 2; ++ch) {
        if ((std::fabs(lowPass1State_[ch].z1) > kStateEpsilon) ||
            (std::fabs(lowPass1State_[ch].z2) > kStateEpsilon) ||
            (std::fabs(lowPass2State_[ch].z1) > kStateEpsilon) ||
            (std::fabs(lowPass2State_[ch].z2) > kStateEpsilon) ||
            (std::fabs(dcPreviousInput_[ch]) > kStateEpsilon) ||
            (std::fabs(dcPreviousOutput_[ch]) > kStateEpsilon) ||
            (std::fabs(flux_[ch]) > kStateEpsilon)) {
            return false;
        }
    }
    return true;
}

} // namespace mesh_dsp
