#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace mesh_ids {
inline constexpr const char* kStateType = "MeshState";
inline constexpr int kStateVersion = 1;

inline constexpr const char* chInput[2] = {"ch1_input", "ch2_input"};
inline constexpr const char* chThreshold[2] = {"ch1_threshold", "ch2_threshold"};
inline constexpr const char* chBias[2] = {"ch1_bias", "ch2_bias"};
inline constexpr const char* chAttack[2] = {"ch1_attack", "ch2_attack"};
inline constexpr const char* chRelease[2] = {"ch1_release", "ch2_release"};
inline constexpr const char* chOutput[2] = {"ch1_output", "ch2_output"};
inline constexpr const char* chTime[2] = {"ch1_time", "ch2_time"};

inline constexpr const char* detectorLink = "link";
inline constexpr const char* thdColor = "thd";
inline constexpr const char* sidechainHpf = "hpf";
inline constexpr const char* sidechainTilt = "tilt";
inline constexpr const char* mix = "mix";
inline constexpr const char* balance = "balance";
inline constexpr const char* topology = "topology";
inline constexpr const char* tap = "tap";
inline constexpr const char* source = "source";
inline constexpr const char* listen = "listen";
inline constexpr const char* autoGain = "auto_gain";
inline constexpr const char* delta = "delta";
inline constexpr const char* bypass = "bypass";
inline constexpr const char* controlGang = "control_gang";

inline constexpr const char* calibration = "calibration";
inline constexpr const char* calibrationLock = "calibration_lock";
inline constexpr const char* unitSeed = "unit_seed";
inline constexpr const char* seedLock = "unit_seed_lock";
inline constexpr const char* liveOversampling = "live_os";
inline constexpr const char* renderOversampling = "render_os";
inline constexpr const char* phaseMode = "phase";
} // namespace mesh_ids

// Complete static VST3 parameter schema from the v1 spec, including the
// host-visible True Bypass parameter.
juce::AudioProcessorValueTreeState::ParameterLayout createMeshParameterLayout();
