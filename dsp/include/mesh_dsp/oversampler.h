#pragma once

#include <vector>

#include "mesh_dsp/params.h"

namespace mesh_dsp {

// Pre-allocated Off/2x/4x/8x oversampler for one stereo pair.
//
// Two filter families share one interface:
//   * Linear-Phase: a single-stage windowed-sinc polyphase FIR. The exact
//     integer latency is 2 * kFirBaseDelay base samples (0 for Off).
//   * Minimum-Phase: a cascade of elliptic biquads run at the oversampled
//     rate. It is causal with no pre-ringing and reports the rounded 1 kHz
//     passband group delay, which is much lower than the FIR's.
//
// prepare() allocates every filter state, coefficient table and the
// oversampled scratch buffer. upsample()/downsample() never allocate.
//
// The oversampler is mono-per-channel at its boundary (planar float pointers)
// and processes up to two channels, which is what the stereo IGainCell needs.
class Oversampler {
public:
    Oversampler() = default;

    void prepare(double sampleRate, int maxBlockSize, OversamplingFactor factor,
                 PhaseMode phaseMode) noexcept;
    void reset() noexcept;

    [[nodiscard]] int factor() const noexcept { return factor_; }
    [[nodiscard]] int latencySamples() const noexcept { return latency_; }
    [[nodiscard]] int maxOsBlockSize() const noexcept { return maxOsBlock_; }
    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }
    [[nodiscard]] bool isLinearPhase() const noexcept { return linearPhase_; }
    [[nodiscard]] int tapsPerPhase() const noexcept { return firTapsPerPhase_; }
    [[nodiscard]] bool isAtRest() const noexcept;

    // Upsamples `numSamples` frames of `in` into the internal oversampled
    // buffer and returns planar pointers to it. The caller may modify those
    // samples in place (the gain cell runs there). `numSamples` must be <= the
    // max block size passed to prepare().
    float* const* upsample(const float* const* in, int channels, int numSamples) noexcept;

    // Downsamples the internal oversampled buffer back to `out`.
    void downsample(float* const* out, int channels, int numSamples) noexcept;

    [[nodiscard]] float* const* osBuffer() noexcept { return osPtrs_; }
    [[nodiscard]] const float* const* osBuffer() const noexcept { return osPtrs_; }

private:
    static constexpr int kMaxChannels = 2;

    // FIR: prototype length 2 * factor * kFirBaseDelay + 1, so the upsampler
    // and decimator each delay by kFirBaseDelay base samples.
    static constexpr int kFirBaseDelay = 32;
    static constexpr double kFirKaiserBeta = 10.0;

    struct Biquad {
        double b0;
        double b1;
        double b2;
        double a1;
        double a2;
    };

    void prepareFir(int factor) noexcept;
    void prepareIir(int factor, PhaseMode phaseMode) noexcept;
    static double biquadGroupDelay(const Biquad& section, double omega) noexcept;

    int factor_ = 1;
    int latency_ = 0;
    int maxBlockSize_ = 0;
    int maxOsBlock_ = 0;
    double sampleRate_ = 48000.0;
    bool linearPhase_ = false;
    bool prepared_ = false;

    // ---- Linear-phase FIR ----
    int firTapsPerPhase_ = 0;
    int firPrototypeLength_ = 0;
    int firUpMask_ = 0;
    int firDownMask_ = 0;
    int firUpWrite_ = 0;
    int firDownWrite_ = 0;
    float firUpScale_ = 1.0f;
    std::vector<float> firPrototype_{};
    std::vector<float> firCoeffs_{}; // [p * firTapsPerPhase_ + k]
    std::vector<int> firTapCounts_{};
    std::vector<float> firUpHistory_[kMaxChannels]{};
    std::vector<float> firDownHistory_[kMaxChannels]{};

    // ---- Minimum-phase IIR ----
    std::vector<Biquad> iirSections_{};
    // Interleaved state for the two stereo lanes:
    //   [section*4 + 0/1] = lane 0/1 z1, [section*4 + 2/3] = lane 0/1 z2.
    // The SSE2 path loads both lanes with one unaligned 128-bit load.
    std::vector<double> iirUpState_{};
    std::vector<double> iirDownState_{};

    // ---- Shared scratch ----
    std::vector<float> os_[kMaxChannels]{};
    float* osPtrs_[kMaxChannels] = {nullptr, nullptr};
};

} // namespace mesh_dsp
