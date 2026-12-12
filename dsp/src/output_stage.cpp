#include "mesh_dsp/output_stage.h"

#include <algorithm>
#include <cmath>

#include "mesh_dsp/fast_math.h"

namespace mesh_dsp {

void TubeOutputStage::prepare(double sampleRate) noexcept {
    const double rate = (sampleRate > 0.0) ? sampleRate : 48000.0;
    constexpr double kAttackSeconds = 0.05;
    constexpr double kReleaseSeconds = 0.4;
    sagAttack_ = static_cast<float>(1.0 - std::exp(-1.0 / (kAttackSeconds * rate)));
    sagRelease_ = static_cast<float>(1.0 - std::exp(-1.0 / (kReleaseSeconds * rate)));
    reset();
    prepared_ = true;
}

void TubeOutputStage::reset() noexcept {
    sag_[0] = 0.0f;
    sag_[1] = 0.0f;
    previousInput_[0] = 0.0f;
    previousInput_[1] = 0.0f;
    previousAntiderivative_[0] = 0.0f;
    previousAntiderivative_[1] = 0.0f;
    hasPrevious_[0] = false;
    hasPrevious_[1] = false;
}

void TubeOutputStage::process(float* left, float* right, int numSamples, float color) noexcept {
    if (!prepared_ || (color <= 0.0f) || (numSamples <= 0)) {
        return;
    }
    const float drive = 0.5f + (0.5f * color);

#if MESH_DSP_SSE2
    if (!adaa_ && (left != nullptr) && (right != nullptr) && (left != right)) {
        const __m128 driveVec = _mm_set1_ps(drive);
        const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));

        // Bias sag has a 50 ms attack / 400 ms release (~4,800 samples at 96 kHz).
        // Refreshing sagBias, tanh(sagBias), and 1/(drive*slope) every 16 samples
        // (0.16 ms) is acoustically identical while processing 2 stereo frames
        // (4 samples) per single fastTanh4 call with zero per-sample division.
        constexpr int kSagStride = 16;
        float sag0 = sag_[0];
        float sag1 = sag_[1];

        int i = 0;
        while (i < numSamples) {
            const int end = std::min(i + kSagStride, numSamples);
            const int span = end - i;

            const float bias0 = std::max(0.0f, kBias - (kSagDepth * sag0));
            const float bias1 = std::max(0.0f, kBias - (kSagDepth * sag1));
            const __m128 bias4 = _mm_set_ps(bias1, bias0, bias1, bias0);
            const __m128 tb4 = fastTanh4(bias4);
            const float tb0 = _mm_cvtss_f32(tb4);
            const float tb1 = _mm_cvtss_f32(_mm_shuffle_ps(tb4, tb4, 1));
            const float invDen0 = 1.0f / (drive * std::max(1.0e-3f, 1.0f - (tb0 * tb0)));
            const float invDen1 = 1.0f / (drive * std::max(1.0e-3f, 1.0f - (tb1 * tb1)));
            const __m128 invDen4 = _mm_set_ps(invDen1, invDen0, invDen1, invDen0);
            __m128 sumAbs = _mm_setzero_ps();

            int j = i;
            for (; j + 1 < end; j += 2) {
                // Pack [L[j], R[j], L[j+1], R[j+1]] into one 4-lane vector.
                const __m128 lPair =
                    _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64*>(&left[j]));
                const __m128 rPair =
                    _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64*>(&right[j]));
                const __m128 x = _mm_unpacklo_ps(lPair, rPair);
                const __m128 shaped = _mm_mul_ps(
                    _mm_sub_ps(fastTanh4(_mm_add_ps(_mm_mul_ps(x, driveVec), bias4)), tb4),
                    invDen4);
                sumAbs = _mm_add_ps(sumAbs, _mm_and_ps(shaped, absMask));

                // Unpack back to [L0, L1] and [R0, R1] with zero stack spills.
                const __m128 lOut = _mm_shuffle_ps(shaped, shaped, _MM_SHUFFLE(2, 0, 2, 0));
                const __m128 rOut = _mm_shuffle_ps(shaped, shaped, _MM_SHUFFLE(3, 1, 3, 1));
                _mm_storel_pi(reinterpret_cast<__m64*>(&left[j]), lOut);
                _mm_storel_pi(reinterpret_cast<__m64*>(&right[j]), rOut);
            }
            for (; j < end; ++j) {
                const __m128 x = _mm_unpacklo_ps(_mm_load_ss(&left[j]), _mm_load_ss(&right[j]));
                const __m128 shaped = _mm_mul_ps(
                    _mm_sub_ps(fastTanh4(_mm_add_ps(_mm_mul_ps(x, driveVec), bias4)), tb4),
                    invDen4);
                const __m128 absS = _mm_and_ps(shaped, absMask);
                sumAbs = _mm_add_ps(sumAbs, _mm_movelh_ps(absS, _mm_setzero_ps()));
                _mm_store_ss(&left[j], shaped);
                _mm_store_ss(&right[j], _mm_shuffle_ps(shaped, shaped, 1));
            }

            // Fold [sumL0, sumR0, sumL1, sumR1] into block-mean |L|, |R|.
            const __m128 folded = _mm_add_ps(sumAbs, _mm_movehl_ps(sumAbs, sumAbs));
            const float invSpan = 1.0f / static_cast<float>(span);
            const float lvl0 = _mm_cvtss_f32(folded) * invSpan;
            const float lvl1 = _mm_cvtss_f32(_mm_shuffle_ps(folded, folded, 1)) * invSpan;
            const float stepAtk = std::min(1.0f, sagAttack_ * static_cast<float>(span));
            const float stepRel = std::min(1.0f, sagRelease_ * static_cast<float>(span));
            sag0 = std::clamp(sag0 + (((lvl0 > sag0) ? stepAtk : stepRel) * (lvl0 - sag0)), 0.0f,
                              1.0f);
            sag1 = std::clamp(sag1 + (((lvl1 > sag1) ? stepAtk : stepRel) * (lvl1 - sag1)), 0.0f,
                              1.0f);
            i = end;
        }
        sag_[0] = sag0;
        sag_[1] = sag1;
        return;
    }
#endif

    for (int ch = 0; ch < 2; ++ch) {
        float* samples = (ch == 0) ? left : right;
        if (samples == nullptr) {
            continue;
        }
        float sag = sag_[ch];
        if (adaa_) {
            for (int i = 0; i < numSamples; ++i) {
                const float sample = samples[i];
                const float sagBias = std::max(0.0f, kBias - (kSagDepth * sag));
                const float tanhBias = fastTanh(sagBias);
                const float slope = std::max(1.0e-3f, 1.0f - (tanhBias * tanhBias));
                const float denominator = drive * slope;

                // First-order ADAA: G(x) is the antiderivative of the static
                // transfer (the sag bias is treated as locally constant).
                const float antiderivative =
                    ((fastLogCosh((sample * drive) + sagBias) / drive) - (sample * tanhBias)) /
                    denominator;
                float shaped = 0.0f;
                if (hasPrevious_[ch]) {
                    const float delta = sample - previousInput_[ch];
                    if (std::fabs(delta) > 1.0e-6f) {
                        shaped = (antiderivative - previousAntiderivative_[ch]) / delta;
                    } else {
                        const float midpoint = 0.5f * (sample + previousInput_[ch]);
                        shaped = (fastTanh((midpoint * drive) + sagBias) - tanhBias) / denominator;
                    }
                } else {
                    shaped = (fastTanh((sample * drive) + sagBias) - tanhBias) / denominator;
                    hasPrevious_[ch] = true;
                }
                previousInput_[ch] = sample;
                previousAntiderivative_[ch] = antiderivative;
                samples[i] = shaped;

                const float level = std::fabs(shaped);
                const float coefficient = (level > sag) ? sagAttack_ : sagRelease_;
                sag += coefficient * (level - sag);
                sag = std::clamp(sag, 0.0f, 1.0f);
            }
        } else {
            for (int i = 0; i < numSamples; ++i) {
                const float sample = samples[i];
                const float sagBias = std::max(0.0f, kBias - (kSagDepth * sag));
                const float tanhBias = fastTanh(sagBias);
                const float slope = std::max(1.0e-3f, 1.0f - (tanhBias * tanhBias));
                const float denominator = drive * slope;

                const float shaped =
                    (fastTanh((sample * drive) + sagBias) - tanhBias) / denominator;
                samples[i] = shaped;

                const float level = std::fabs(shaped);
                const float coefficient = (level > sag) ? sagAttack_ : sagRelease_;
                sag += coefficient * (level - sag);
                sag = std::clamp(sag, 0.0f, 1.0f);
            }
        }
        sag_[ch] = sag;
    }
}

bool TubeOutputStage::isAtRest() const noexcept {
    return (std::fabs(sag_[0]) <= kStateEpsilon) && (std::fabs(sag_[1]) <= kStateEpsilon) &&
           (std::fabs(previousInput_[0]) <= kStateEpsilon) &&
           (std::fabs(previousInput_[1]) <= kStateEpsilon);
}

} // namespace mesh_dsp
