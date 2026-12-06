#include "pipeline.h"

#include <algorithm>
#include <vector>

namespace mesh_render {

void processInterleaved(AudioBuffer& audio, mesh_dsp::MeshEngine& engine, int blockSize) {
    const int channels = audio.channels;
    const int frames = audio.frames();
    if ((channels < 1) || (frames <= 0)) {
        return;
    }

    const int limit = std::max(1, blockSize);
    const auto scratchFrames = static_cast<std::size_t>(std::min(limit, frames));

    // Allocated once per render, never on the audio thread of a host.
    std::vector<std::vector<float>> planar(static_cast<std::size_t>(channels),
                                           std::vector<float>(scratchFrames, 0.0f));
    std::vector<float*> pointers(static_cast<std::size_t>(channels), nullptr);

    for (int offset = 0; offset < frames; offset += limit) {
        const int blockFrames = std::min(limit, frames - offset);

        for (int channel = 0; channel < channels; ++channel) {
            float* destination = planar[static_cast<std::size_t>(channel)].data();
            for (int i = 0; i < blockFrames; ++i) {
                destination[i] = *audio.sample(offset + i, channel);
            }
            pointers[static_cast<std::size_t>(channel)] = destination;
        }

        engine.process(pointers.data(), channels, blockFrames);

        for (int channel = 0; channel < channels; ++channel) {
            const float* source = planar[static_cast<std::size_t>(channel)].data();
            for (int i = 0; i < blockFrames; ++i) {
                *audio.sample(offset + i, channel) = source[i];
            }
        }
    }
}

} // namespace mesh_render
