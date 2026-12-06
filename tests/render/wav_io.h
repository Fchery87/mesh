#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mesh_render {

// Interleaved audio, matching the WAV on-disk layout.
struct AudioBuffer {
    int sampleRate = 48000;
    int channels = 0;
    std::vector<float> interleaved;

    [[nodiscard]] int frames() const {
        return (channels > 0)
                   ? static_cast<int>(interleaved.size() / static_cast<std::size_t>(channels))
                   : 0;
    }

    [[nodiscard]] float* channelData(int channel) {
        return interleaved.data() + static_cast<std::size_t>(channel);
    }

    [[nodiscard]] const float* channelData(int channel) const {
        return interleaved.data() + static_cast<std::size_t>(channel);
    }
};

// Reads a RIFF/WAVE file containing PCM 16-bit, PCM 24-bit, or IEEE float32.
// Returns false and fills `error` when the file is missing, truncated,
// unsupported, or not a WAV file.
bool readWav(const std::string& path, AudioBuffer& out, std::string& error);

// Writes an IEEE float32 WAV with the buffer's channel count and sample rate.
bool writeWav(const std::string& path, const AudioBuffer& in, std::string& error);

} // namespace mesh_render
