#pragma once

#include <vector>

#include "mesh_dsp/igain_cell.h"
#include "mesh_dsp/params.h"

namespace mesh_dsp {

// Top-level DSP shell.
//
// Ticket 01 ships a sanitizing passthrough so later stages (Koren transfer
// curve, oversampled feedback core, parallel mix) can be measured against a
// known-good baseline. The IGainCell seam is wired here; VarMuCell is installed
// by tickets 02 and 03.
class MeshEngine {
public:
    MeshEngine() noexcept = default;
    MeshEngine(const MeshEngine&) = delete;
    MeshEngine& operator=(const MeshEngine&) = delete;
    MeshEngine(MeshEngine&&) = delete;
    MeshEngine& operator=(MeshEngine&&) = delete;

    // Off the audio thread. Allocates the mono scratch buffer once so the
    // render path never allocates.
    void prepare(double sampleRate, int maxBlockSize);

    // Returns every stateful element to rest.
    void reset() noexcept;

    // Installs the gain cell. Pass nullptr for passthrough. Off the audio
    // thread; the pointer must stay valid for the engine's lifetime.
    void setGainCell(IGainCell* gainCell) noexcept;

    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] int maxBlockSize() const noexcept { return maxBlockSize_; }
    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }

    [[nodiscard]] const EngineParams& params() const noexcept { return params_; }
    // Message thread only: forwards to the installed cell, which may rebuild
    // state. Never call this from process().
    void setParams(const EngineParams& params) noexcept;

    // Audio thread. `channels` holds 1 (mono) or 2 (stereo) pointers of
    // numSamples floats each. Hostile input (NaN, +/-Inf, subnormal) is
    // sanitized on entry and output is always finite, so a passthrough preserves
    // every normal-range sample bit for bit.
    void process(float* const* channels, int numChannels, int numSamples) noexcept;

private:
    IGainCell* gainCell_ = nullptr;
    EngineParams params_{};
    std::vector<float> monoScratch_{};
    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 0;
    bool prepared_ = false;
};

} // namespace mesh_dsp
