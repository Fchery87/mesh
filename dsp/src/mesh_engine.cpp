#include "mesh_dsp/mesh_engine.h"

#include <algorithm>
#include <cstring>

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
        gainCell_->reset();
    }
}

void MeshEngine::process(float* const* channels, int numChannels, int numSamples) noexcept {
    if ((channels == nullptr) || (numChannels <= 0) || (numSamples <= 0)) {
        return;
    }

    const int activeChannels = std::min(numChannels, kMaxChannels);

    // Sanitize before any processing so a poisoned sample cannot reach the
    // feedback loop, and drop channels with null pointers rather than crashing.
    for (int channel = 0; channel < activeChannels; ++channel) {
        sanitizeBuffer(channels[channel], numSamples);
    }

    if (gainCell_ == nullptr) {
        return; // scaffold passthrough
    }

    GainCellBlock block{};
    block.numSamples = numSamples;
    block.detectorLink = params_.global.detectorLink;

    if (activeChannels >= 2) {
        block.audio[0] = channels[0];
        block.audio[1] = channels[1];
    } else {
        // Mono is presented to the stereo-pair cell as dual-mono using a
        // pre-allocated scratch buffer; channel 0 carries the result.
        if (monoScratch_.size() < static_cast<std::size_t>(numSamples)) {
            return;
        }
        std::memcpy(monoScratch_.data(), channels[0],
                    sizeof(float) * static_cast<std::size_t>(numSamples));
        block.audio[0] = channels[0];
        block.audio[1] = monoScratch_.data();
    }

    // Internal detector: the cell sees the processed audio as its key input.
    block.sidechain[0] = block.audio[0];
    block.sidechain[1] = block.audio[1];

    gainCell_->process(block);

    // Defensive: a buggy cell must never emit a non-finite sample downstream.
    for (int channel = 0; channel < activeChannels; ++channel) {
        sanitizeBuffer(channels[channel], numSamples);
    }
}

} // namespace mesh_dsp
