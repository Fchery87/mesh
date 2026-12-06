#pragma once

#include "mesh_dsp/params.h"

namespace mesh_dsp {

// One stereo-pair block handed to a gain cell.
//
// Audio is processed in place and is planar: `audio[ch]` points at
// `numSamples` contiguous floats for that channel. `sidechain` carries the already-conditioned
// detector signal (sidechain HPF/tilt applied, tap selected); in Internal mode
// it points at the same buffers as `audio`. `gainReductionDb` is written by the
// cell and reports per-channel reduction in dB (0 = no reduction, positive
// values mean output level fell by that many dB).
//
// Pointers are non-owning and only valid for the duration of process().
struct GainCellBlock {
    float* audio[2] = {nullptr, nullptr};
    const float* sidechain[2] = {nullptr, nullptr};
    // Optional conditioned-key output for Sidechain Listen. When non-null the
    // cell writes the post-EQ detector signal here for the engine to monitor.
    float* listen[2] = {nullptr, nullptr};
    float gainReductionDb[2] = {0.0f, 0.0f};
    int numSamples = 0;
    float detectorLink = 1.0f; // 0..1 blend between the two detector channels
    bool mono = false;         // mono bus: Ch1 controls, ignore M/S and Link
};

// Swappable gain-cell seam (ADR 0003). v1 implements VarMuCell; a future v2
// Opto (T4) cell slots in behind the same interface.
//
// The cell is designed to run entirely at the oversampled rate so a 0.2 ms
// attack stays stable inside the feedback loop. Until ticket 03 inserts the
// oversampler into MeshEngine, it is called at the base rate: `prepare` always
// receives the rate the cell will actually be called at.
//
// Implementations must not allocate, lock or perform I/O inside process().
class IGainCell {
public:
    virtual ~IGainCell() = default;

    // Called off the audio thread. `runRate` is the sample rate the cell's
    // process() will see, and `maxBlockSize` the largest frame count per call.
    virtual void prepare(double runRate, int maxBlockSize) = 0;

    // Returns every state variable and timing capacitor to rest.
    virtual void reset() noexcept = 0;

    // Called off the audio thread whenever the parameter tree changes. Cells
    // that do not use parameters keep the default no-op. This may rebuild a
    // lookup table, so it must never be called from process().
    virtual void setParams(const EngineParams& /*params*/) noexcept {}

    // Audio thread. Processes `block.numSamples` frames in place.
    virtual void process(GainCellBlock& block) noexcept = 0;

    // True when every state variable has decayed within the silence-gating
    // epsilon. Cells that do not expose state keep the default true.
    [[nodiscard]] virtual bool isAtRest() const noexcept { return true; }
};

} // namespace mesh_dsp
