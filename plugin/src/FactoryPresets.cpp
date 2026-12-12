#include "FactoryPresets.h"

#include <array>
#include <utility>
#include <vector>

#include "ParameterLayout.h"

namespace mesh::presets {
namespace {

struct ChannelValues {
    float input = 0.0f;
    float threshold = 0.0f;
    float bias = 5.0f;
    float time = 0.0f;
    float attack = 0.5f;
    float release = 0.5f;
    float output = 0.0f;
};

struct PresetValues {
    const char* name;
    ChannelValues ch1;
    ChannelValues ch2;
    float controlGang = 1.0f;
    float topology = 0.0f;
    float detectorLink = 100.0f;
    float thdColor = 100.0f;
    float sidechainHpf = 0.0f;
    float sidechainTilt = 0.0f;
    float tap = 0.0f;
    float source = 0.0f;
    float listen = 0.0f;
    float mix = 100.0f;
    float autoGain = 0.0f;
    float delta = 0.0f;
    float bypass = 0.0f;
    float balance = 0.0f;
    float calibration = -18.0f;
    float unitSeed = 0.0f;
    float liveOversampling = 1.0f;   // 2x
    float renderOversampling = 2.0f; // 4x
    float phaseMode = 0.0f;          // Min-Phase
};

constexpr std::array<PresetValues, 6> kPresets = {{
    {"Init",
     {},
     {},
     1.0f,
     0.0f,
     100.0f,
     100.0f,
     0.0f,
     0.0f,
     0.0f,
     0.0f,
     0.0f,
     100.0f,
     0.0f,
     0.0f,
     0.0f,
     0.0f,
     -18.0f,
     0.0f},
    {"Mix Bus Glue",
     {3.0f, 4.9f, 5.6f, 1.0f, 0.5f, 0.5f, 1.8f},
     {3.0f, 4.9f, 5.6f, 1.0f, 0.5f, 0.5f, 1.8f},
     1.0f,
     0.0f,
     100.0f,
     105.0f,
     90.0f,
     -1.0f,
     0.0f,
     0.0f,
     0.0f,
     100.0f,
     1.0f,
     0.0f,
     0.0f,
     0.0f,
     -18.0f,
     104.0f},
    {"Drum Bus Punch",
     {5.0f, 5.8f, 4.2f, 7.0f, 0.68f, 0.24f, 2.8f},
     {5.0f, 5.8f, 4.2f, 7.0f, 0.68f, 0.24f, 2.8f},
     1.0f,
     0.0f,
     85.0f,
     135.0f,
     120.0f,
     1.5f,
     1.0f,
     0.0f,
     0.0f,
     72.0f,
     0.0f,
     0.0f,
     0.0f,
     18.0f,
     -16.0f,
     407.0f},
    {"Vocal Smooth",
     {3.0f, 4.8f, 6.4f, 4.0f, 0.4f, 0.5f, 2.5f},
     {3.0f, 4.8f, 6.4f, 4.0f, 0.4f, 0.5f, 2.5f},
     1.0f,
     0.0f,
     100.0f,
     115.0f,
     140.0f,
     2.2f,
     0.0f,
     0.0f,
     0.0f,
     100.0f,
     1.0f,
     0.0f,
     0.0f,
     0.0f,
     -18.0f,
     220.0f},
    {"Parallel Smash",
     {9.0f, 8.2f, 7.4f, 0.0f, 0.2f, 0.2f, 5.2f},
     {9.0f, 8.2f, 7.4f, 0.0f, 0.2f, 0.2f, 5.2f},
     1.0f,
     0.0f,
     100.0f,
     175.0f,
     80.0f,
     0.0f,
     1.0f,
     0.0f,
     0.0f,
     34.0f,
     0.0f,
     0.0f,
     0.0f,
     -32.0f,
     -14.0f,
     812.0f},
    {"M/S Width",
     {2.0f, 4.6f, 5.2f, 2.0f, 0.5f, 0.5f, 1.5f},
     {3.0f, 2.8f, 4.0f, 5.0f, 0.5f, 0.5f, 2.4f},
     0.0f,
     1.0f,
     22.0f,
     110.0f,
     110.0f,
     -1.5f,
     0.0f,
     0.0f,
     0.0f,
     100.0f,
     0.0f,
     0.0f,
     0.0f,
     8.0f,
     -18.0f,
     519.0f},
}};

const PresetValues* findPreset(const juce::String& name) {
    for (const auto& preset : kPresets) {
        if (name == preset.name) {
            return &preset;
        }
    }
    return nullptr;
}

using Entry = std::pair<const char*, float>;

std::vector<Entry> buildValues(const PresetValues& preset) {
    std::vector<Entry> values;
    const ChannelValues channels[2] = {preset.ch1, preset.ch2};
    for (int channel = 0; channel < 2; ++channel) {
        const auto& ch = channels[channel];
        values.push_back({mesh_ids::chInput[channel], ch.input});
        values.push_back({mesh_ids::chThreshold[channel], ch.threshold});
        values.push_back({mesh_ids::chBias[channel], ch.bias});
        values.push_back({mesh_ids::chTime[channel], ch.time});
        values.push_back({mesh_ids::chAttack[channel], ch.attack});
        values.push_back({mesh_ids::chRelease[channel], ch.release});
        values.push_back({mesh_ids::chOutput[channel], ch.output});
    }
    values.push_back({mesh_ids::controlGang, preset.controlGang});
    values.push_back({mesh_ids::topology, preset.topology});
    values.push_back({mesh_ids::detectorLink, preset.detectorLink});
    values.push_back({mesh_ids::thdColor, preset.thdColor});
    values.push_back({mesh_ids::sidechainHpf, preset.sidechainHpf});
    values.push_back({mesh_ids::sidechainTilt, preset.sidechainTilt});
    values.push_back({mesh_ids::tap, preset.tap});
    values.push_back({mesh_ids::source, preset.source});
    values.push_back({mesh_ids::listen, preset.listen});
    values.push_back({mesh_ids::mix, preset.mix});
    values.push_back({mesh_ids::autoGain, preset.autoGain});
    values.push_back({mesh_ids::delta, preset.delta});
    values.push_back({mesh_ids::bypass, preset.bypass});
    values.push_back({mesh_ids::balance, preset.balance});
    values.push_back({mesh_ids::calibration, preset.calibration});
    values.push_back({mesh_ids::calibrationLock, 1.0f});
    values.push_back({mesh_ids::unitSeed, preset.unitSeed});
    values.push_back({mesh_ids::seedLock, 1.0f});
    values.push_back({mesh_ids::liveOversampling, preset.liveOversampling});
    values.push_back({mesh_ids::renderOversampling, preset.renderOversampling});
    values.push_back({mesh_ids::phaseMode, preset.phaseMode});
    return values;
}

} // namespace

juce::StringArray names() {
    juce::StringArray result;
    for (const auto& preset : kPresets) {
        result.add(preset.name);
    }
    return result;
}

juce::ValueTree create(const juce::String& name) {
    const auto* preset = findPreset(name);
    if (preset == nullptr) {
        return {};
    }

    juce::ValueTree state(mesh_ids::kStateType);
    for (const auto& [id, value] : buildValues(*preset)) {
        juce::ValueTree child("PARAM");
        child.setProperty("id", juce::String(id), nullptr);
        child.setProperty("value", value, nullptr);
        state.appendChild(child, nullptr);
    }
    state.setProperty("stateVersion", mesh_ids::kStateVersion, nullptr);
    return state;
}

} // namespace mesh::presets
