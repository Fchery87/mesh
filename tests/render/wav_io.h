#pragma once

#include <string>

#include "audio_buffer.h"

namespace mesh_render {

// Reads a RIFF/WAVE file containing PCM 16-bit, PCM 24-bit, or IEEE float32.
// Returns false and fills `error` when the file is missing, truncated,
// unsupported, or not a WAV file.
bool readWav(const std::string& path, AudioBuffer& out, std::string& error);

// Writes an IEEE float32 WAV with the buffer's channel count and sample rate.
bool writeWav(const std::string& path, const AudioBuffer& in, std::string& error);

} // namespace mesh_render
