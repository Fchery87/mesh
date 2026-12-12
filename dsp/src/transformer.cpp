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
    const float invDrive = 1.0f / drive;

#if MESH_DSP_SSE2
    if ((left != nullptr) && (right != nullptr) && (left != right)) {
        const __m128 dcCoeff = _mm_set1_ps(dcCoefficient_);
        const __m128 lp1b0 = _mm_set1_ps(lowPass1_.b0);
        const __m128 lp1b1 = _mm_set1_ps(lowPass1_.b1);
        const __m128 lp1b2 = _mm_set1_ps(lowPass1_.b2);
        const __m128 lp1a1 = _mm_set1_ps(lowPass1_.a1);
        const __m128 lp1a2 = _mm_set1_ps(lowPass1_.a2);

        const __m128 lp2b0 = _mm_set1_ps(lowPass2_.b0);
        const __m128 lp2b1 = _mm_set1_ps(lowPass2_.b1);
        const __m128 lp2b2 = _mm_set1_ps(lowPass2_.b2);
        const __m128 lp2a1 = _mm_set1_ps(lowPass2_.a1);
        const __m128 lp2a2 = _mm_set1_ps(lowPass2_.a2);

        const __m128 fluxCoeff = _mm_set1_ps(fluxCoefficient_);
        const __m128 driveVec = _mm_set1_ps(drive);
        const __m128 invDriveVec = _mm_set1_ps(invDrive);

        __m128 dcPrevIn = _mm_set_ps(0.0f, 0.0f, dcPreviousInput_[1], dcPreviousInput_[0]);
        __m128 dcPrevOut = _mm_set_ps(0.0f, 0.0f, dcPreviousOutput_[1], dcPreviousOutput_[0]);
        __m128 lp1z1 = _mm_set_ps(0.0f, 0.0f, lowPass1State_[1].z1, lowPass1State_[0].z1);
        __m128 lp1z2 = _mm_set_ps(0.0f, 0.0f, lowPass1State_[1].z2, lowPass1State_[0].z2);
        __m128 lp2z1 = _mm_set_ps(0.0f, 0.0f, lowPass2State_[1].z1, lowPass2State_[0].z1);
        __m128 lp2z2 = _mm_set_ps(0.0f, 0.0f, lowPass2State_[1].z2, lowPass2State_[0].z2);
        __m128 flux = _mm_set_ps(0.0f, 0.0f, flux_[1], flux_[0]);

        for (int i = 0; i < numSamples; ++i) {
            const __m128 in = _mm_unpacklo_ps(_mm_load_ss(&left[i]), _mm_load_ss(&right[i]));
            const __m128 hp = _mm_add_ps(_mm_sub_ps(in, dcPrevIn), _mm_mul_ps(dcCoeff, dcPrevOut));
            dcPrevIn = in;
            dcPrevOut = hp;

            const __m128 y1 = _mm_add_ps(_mm_mul_ps(lp1b0, hp), lp1z1);
            lp1z1 = _mm_add_ps(_mm_sub_ps(_mm_mul_ps(lp1b1, hp), _mm_mul_ps(lp1a1, y1)), lp1z2);
            lp1z2 = _mm_sub_ps(_mm_mul_ps(lp1b2, hp), _mm_mul_ps(lp1a2, y1));

            const __m128 x = _mm_add_ps(_mm_mul_ps(lp2b0, y1), lp2z1);
            lp2z1 = _mm_add_ps(_mm_sub_ps(_mm_mul_ps(lp2b1, y1), _mm_mul_ps(lp2a1, x)), lp2z2);
            lp2z2 = _mm_sub_ps(_mm_mul_ps(lp2b2, y1), _mm_mul_ps(lp2a2, x));

            flux = _mm_add_ps(flux, _mm_mul_ps(fluxCoeff, _mm_sub_ps(x, flux)));
            const __m128 sat = _mm_mul_ps(fastTanh4(_mm_mul_ps(flux, driveVec)), invDriveVec);
            const __m128 out = _mm_add_ps(_mm_sub_ps(x, flux), sat);

            _mm_store_ss(&left[i], out);
            _mm_store_ss(&right[i], _mm_shuffle_ps(out, out, 1));
        }

        alignas(16) float s[4];
        _mm_store_ps(s, dcPrevIn);
        dcPreviousInput_[0] = s[0];
        dcPreviousInput_[1] = s[1];
        _mm_store_ps(s, dcPrevOut);
        dcPreviousOutput_[0] = s[0];
        dcPreviousOutput_[1] = s[1];
        _mm_store_ps(s, lp1z1);
        lowPass1State_[0].z1 = s[0];
        lowPass1State_[1].z1 = s[1];
        _mm_store_ps(s, lp1z2);
        lowPass1State_[0].z2 = s[0];
        lowPass1State_[1].z2 = s[1];
        _mm_store_ps(s, lp2z1);
        lowPass2State_[0].z1 = s[0];
        lowPass2State_[1].z1 = s[1];
        _mm_store_ps(s, lp2z2);
        lowPass2State_[0].z2 = s[0];
        lowPass2State_[1].z2 = s[1];
        _mm_store_ps(s, flux);
        flux_[0] = s[0];
        flux_[1] = s[1];
        return;
    }
#endif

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
            const float saturated = fastTanh(flux * drive) * invDrive;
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
