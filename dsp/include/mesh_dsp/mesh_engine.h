#pragma once

#include <vector>

#include "mesh_dsp/igain_cell.h"
#include "mesh_dsp/loudness_meter.h"
#include "mesh_dsp/output_stage.h"
#include "mesh_dsp/oversampler.h"
#include "mesh_dsp/params.h"
#include "mesh_dsp/smoothed_value.h"
#include "mesh_dsp/transformer.h"

namespace mesh_dsp {

struct MeterSnapshot {
    float inputRmsDb[2] = {-120.0f, -120.0f};
    float outputRmsDb[2] = {-120.0f, -120.0f};
    float gainReductionDb[2] = {0.0f, 0.0f};
};

// Top-level DSP shell.
//
// Ticket 04 inserts the oversampling engine. The installed IGainCell always
// runs at the oversampled rate; dry_os is tapped immediately after the input
// upsampler, and Mix/Delta are performed in the oversampled domain before the
// single shared downsampler (ADR 0003). At Mix = 0 or True Bypass the output is
// a pure integer-delay copy of the input, so latency-compensated nulls are
// exact.
class MeshEngine {
public:
    MeshEngine() noexcept = default;
    MeshEngine(const MeshEngine&) = delete;
    MeshEngine& operator=(const MeshEngine&) = delete;
    MeshEngine(MeshEngine&&) = delete;
    MeshEngine& operator=(MeshEngine&&) = delete;

    // Off the audio thread. Builds every oversampler configuration (Off/2x/4x/
    // 8x, Min-Phase and Linear-Phase) and all scratch buffers up to 8x, so a
    // live configuration switch never allocates on the audio thread.
    void prepare(double sampleRate, int maxBlockSize);

    // Returns every stateful element to rest.
    void reset() noexcept;

    // Installs the gain cell. Pass nullptr for passthrough. Off the audio
    // thread; the pointer must stay valid for the engine's lifetime.
    void setGainCell(IGainCell* gainCell) noexcept;

    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] int maxBlockSize() const noexcept { return maxBlockSize_; }
    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }
    [[nodiscard]] int latencySamples() const noexcept { return latency_; }
    [[nodiscard]] int latencyForConfig(OversamplingFactor factor, PhaseMode phase) const noexcept {
        return oversamplers_[configIndex(factor, phase)].latencySamples();
    }
    [[nodiscard]] bool isAtRest() const noexcept;
    [[nodiscard]] OversamplingFactor oversamplingFactor() const noexcept {
        return params_.config.liveOversampling;
    }
    [[nodiscard]] PhaseMode phaseMode() const noexcept { return params_.config.phaseMode; }

    [[nodiscard]] const EngineParams& params() const noexcept { return params_; }
    // Allocation-free; safe to call at a block boundary on the audio thread.
    // Selects a pre-built oversampler and re-prepares the cell for the new rate,
    // so latency must be re-queried off the audio thread. A live configuration
    // change crossfades the output over ~10 ms.
    void setParams(const EngineParams& params) noexcept;

    // Audio thread. `channels` holds 1 (mono) or 2 (stereo) pointers of
    // numSamples floats each. Hostile input (NaN, +/-Inf, subnormal) is
    // sanitized on entry and output is always finite.
    void process(float* const* channels, int numChannels, int numSamples) noexcept;

    // Same as process() with an external sidechain bus at the base rate.
    // `sidechain` may be null (treated as a silent/disconnected key). The
    // external buffers must be at least numSamples long.
    void processWithSidechain(float* const* channels, int numChannels,
                              const float* const* sidechain, int sidechainChannels,
                              int numSamples) noexcept;

    // Mono bus layout: uses Ch1 controls and ignores M/S and Detector Link.
    // Message thread.
    void setMono(bool mono) noexcept;
    [[nodiscard]] bool isMono() const noexcept { return mono_; }

    // K-weighted loudness metering for Level-Match. Off by default so the
    // realtime CPU budget does not pay for a meter that is not being watched.
    void setMetering(bool enabled) noexcept;
    void resetLevelMatch() noexcept;
    [[nodiscard]] bool levelMatchReady() const noexcept;
    [[nodiscard]] float inputLufs() const noexcept;
    [[nodiscard]] float outputLufs() const noexcept;
    // One-shot trim = input LUFS - output LUFS. Valid after ~3 s of metering.
    [[nodiscard]] float levelMatchTrimDb() const noexcept;
    [[nodiscard]] float autoGainDb() const noexcept { return autoGainDb_; }
    [[nodiscard]] const MeterSnapshot& meters() const noexcept { return meters_; }

private:
    static constexpr int kMaxChannels = 2;
    static constexpr int kConfigCount = 8; // 4 factors x 2 phase modes
    static constexpr int kBypassCapacity = 256;
    static constexpr double kCrossfadeSeconds = 0.010;
    static constexpr double kHoldSeconds = 0.001;
    static constexpr double kLevelMatchSeconds = 3.0;

    [[nodiscard]] static int configIndex(OversamplingFactor factor, PhaseMode phase) noexcept;
    [[nodiscard]] static int factorForConfig(int config) noexcept;
    void prepareCell() noexcept;
    void prepareChain() noexcept;
    void advanceBypass(const float* const* channels, int activeChannels, int offset,
                       int numSamples) noexcept;
    void processWet(float* const* channels, int activeChannels, int offset, int numSamples,
                    const float* const* externalSidechain, int externalChannels) noexcept;
    void applyCrossfade(float* const* channels, int activeChannels, int offset,
                        int numSamples) noexcept;

    IGainCell* gainCell_ = nullptr;
    EngineParams params_{};
    std::vector<float> monoInScratch_{};
    std::vector<float> monoOutScratch_{};
    std::vector<float> sidechainInScratch_[kMaxChannels]{};
    std::vector<float> dryOs_[kMaxChannels]{};
    std::vector<float> sidechainOs_[kMaxChannels]{};
    std::vector<float> listenOs_[kMaxChannels]{};
    std::vector<float> bypassOut_[kMaxChannels]{};
    std::vector<float> bypassDelay_[kMaxChannels]{};

    Oversampler oversamplers_[kConfigCount]{};
    Oversampler sidechainOversamplers_[kConfigCount]{};
    Transformer inputTransformer_{};
    Transformer outputTransformer_{};
    TubeOutputStage outputStage_{};
    LoudnessMeter inputMeter_{};
    LoudnessMeter outputMeter_{};
    SmoothedValue inputGain_[kMaxChannels]{};
    SmoothedValue outputGain_[kMaxChannels]{};
    SmoothedValue mixGain_{};
    SmoothedValue autoGainSmooth_{};
    SmoothedValue toneColorSmooth_{};
    MeterSnapshot meters_{};
    int activeConfig_ = 0;
    int latency_ = 0;
    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 0;
    bool prepared_ = false;
    bool hasProcessed_ = false;
    bool chainActive_ = false;
    bool mono_ = false;
    bool metering_ = false;
    float autoGainDb_ = 0.0f;

    int bypassWrite_ = 0;
    int crossfadeRemaining_ = 0;
    int crossfadeLength_ = 0;
    float lastOutput_[kMaxChannels] = {0.0f, 0.0f};
};

} // namespace mesh_dsp
