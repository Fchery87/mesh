#include "mesh_dsp/mesh_engine.h"

#include <algorithm>
#include <cstring>

#include "mesh_dsp/ftz.h"
#include "mesh_dsp/sanitize.h"

namespace mesh_dsp {
namespace {
constexpr int kMaxChannels = 2;
}

void MeshEngine::prepare(double sampleRate, int maxBlockSize) {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = std::max(maxBlockSize, 0);
    monoScratch_.assign(static_cast<std::size_t>(maxBlockSize_), 0.0f);
    prepared_ = true;

    if (gainCell_ != nullptr) {
        // The cell is prepared with the rate it will actually be called at.
        // Today that is the base rate; ticket 03 inserts the oversampler and
        // this call becomes base x factor.
        gainCell_->prepare(sampleRate_, maxBlockSize_);
        gainCell_->reset();
    }
}

void MeshEngine::reset() noexcept {
    if (gainCell_ != nullptr) {
        gainCell_->reset();
    }
}

void MeshEngine::setGainCell(IGainCell* gainCell) noexcept {
    gainCell_ = gainCell;
    if ((gainCell_ != nullptr) && prepared_) {
        gainCell_->prepare(sampleRate_, maxBlockSize_);
        gainCell_->setParams(params_);
        gainCell_->reset();
    }
}

void MeshEngine::setParams(const EngineParams& params) noexcept {
    params_ = params;
    if (gainCell_ != nullptr) {
        gainCell_->setParams(params_);
    }
}

void MeshEngine::process(float* const* channels, int numChannels, int numSamples) noexcept {
    if ((channels == nullptr) || (numChannels <= 0) || (numSamples <= 0) ||
        (channels[0] == nullptr)) {
        return;
    }

    // Denormal-producing arithmetic must be flushed for every audio-thread
    // entry point; the guard restores the host thread's MXCSR on exit.
    const ScopedFlushToZero flushGuard;

    const int activeChannels = std::min(numChannels, kMaxChannels);

    // Sanitize before any processing so a poisoned sample cannot reach the
    // feedback loop. Null channel pointers are skipped, never dereferenced.
    for (int channel = 0; channel < activeChannels; ++channel) {
        sanitizeBuffer(channels[channel], numSamples);
    }

    if (gainCell_ == nullptr) {
        return; // scaffold passthrough
    }

    // Never hand the cell more frames than it was prepared for.
    int chunkLimit = (maxBlockSize_ > 0) ? maxBlockSize_ : numSamples;
    if (activeChannels < 2) {
        const int scratchCapacity = static_cast<int>(monoScratch_.size());
        chunkLimit = std::min(chunkLimit, scratchCapacity > 0 ? scratchCapacity : numSamples);
    }
    if (chunkLimit <= 0) {
        return;
    }

    for (int offset = 0; offset < numSamples; offset += chunkLimit) {
        const int chunk = std::min(chunkLimit, numSamples - offset);

        GainCellBlock block{};
        block.numSamples = chunk;
        block.detectorLink = params_.global.detectorLink;

        if ((activeChannels >= 2) && (channels[1] != nullptr)) {
            block.audio[0] = channels[0] + offset;
            block.audio[1] = channels[1] + offset;
        } else {
            // Mono is presented to the stereo-pair cell as dual-mono using a
            // pre-allocated scratch buffer; channel 0 carries the result.
            if (monoScratch_.size() < static_cast<std::size_t>(chunk)) {
                return;
            }
            std::memcpy(monoScratch_.data(), channels[0] + offset,
                        sizeof(float) * static_cast<std::size_t>(chunk));
            block.audio[0] = channels[0] + offset;
            block.audio[1] = monoScratch_.data();
        }

        // Internal detector: the cell sees the processed audio as its key input.
        block.sidechain[0] = block.audio[0];
        block.sidechain[1] = block.audio[1];

        gainCell_->process(block);
    }

    // Defensive: a buggy cell must never emit a non-finite sample downstream.
    for (int channel = 0; channel < activeChannels; ++channel) {
        sanitizeBuffer(channels[channel], numSamples);
    }
}

} // namespace mesh_dsp
