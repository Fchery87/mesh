#pragma once

#include "audio_buffer.h"
#include "mesh_dsp/mesh_engine.h"

namespace mesh_render {

// Renders an interleaved buffer through the engine in planar blocks.
//
// mesh_dsp::process expects one contiguous array per channel; WAV data is
// interleaved. This deinterleaves each block into pre-allocated scratch
// buffers, processes, then writes the result back interleaved. Doing the copy
// in one place is what keeps an interleaved buffer from ever reaching the
// planar API as if it were a channel.
void processInterleaved(AudioBuffer& audio, mesh_dsp::MeshEngine& engine, int blockSize);

} // namespace mesh_render
