#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace mesh::presets {

// Curated factory presets from docs/DESIGN.md. Each ValueTree is an APVTS
// "MeshState" payload that MeshAudioProcessor::loadPresetState() applies while
// preserving locked Calibration and Unit Seed.
[[nodiscard]] juce::StringArray names();
[[nodiscard]] juce::ValueTree create(const juce::String& name);

} // namespace mesh::presets
