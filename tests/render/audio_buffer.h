#pragma once

#include <cstddef>
#include <vector>

namespace mesh_render {

// Safety limit shared by the WAV reader, writer, and the render CLI.
inline constexpr std::size_t kMaxAudioBytes = 512ull * 1024ull * 1024ull;

// Interleaved audio, matching the WAV on-disk layout.
//
// Access is always through sample(frame, channel); there is deliberately no
// raw per-channel pointer, because an interleaved buffer cannot be handed to
// the planar mesh_dsp API without deinterleaving first.
struct AudioBuffer {
    int sampleRate = 48000;
    int channels = 0;
    std::vector<float> interleaved;

    [[nodiscard]] int frames() const {
        return (channels > 0)
                   ? static_cast<int>(interleaved.size() / static_cast<std::size_t>(channels))
                   : 0;
    }

    [[nodiscard]] float* sample(int frame, int channel) {
        return interleaved.data() +
               (static_cast<std::size_t>(frame) * static_cast<std::size_t>(channels) +
                static_cast<std::size_t>(channel));
    }

    [[nodiscard]] const float* sample(int frame, int channel) const {
        return interleaved.data() +
               (static_cast<std::size_t>(frame) * static_cast<std::size_t>(channels) +
                static_cast<std::size_t>(channel));
    }
};

} // namespace mesh_render
