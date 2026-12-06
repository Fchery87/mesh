#pragma once

#include <cstdint>

namespace mesh_dsp {

// Time-constant selector. RC1..RC6 are the fixed/program-dependent positions;
// Var1..Var4 are the continuous Attack/Release knob ranges (spec: Time Constant
// Target Table).
enum class TimeConstant : std::int32_t {
    Rc1 = 1,
    Rc2 = 2,
    Rc3 = 3,
    Rc4 = 4,
    Rc5 = 5,
    Rc6 = 6,
    Var1 = 7,
    Var2 = 8,
    Var3 = 9,
    Var4 = 10,
};

// Stereo processing topology. In MidSide, channel 0 is Mid and channel 1 Side.
enum class StereoTopology : std::int32_t {
    LeftRight = 0,
    MidSide = 1,
};

// Where the detector reads its control signal from.
enum class SidechainTap : std::int32_t {
    Feedback = 0,
    FeedForward = 1,
};

enum class SidechainSource : std::int32_t {
    Internal = 0,
    External = 1,
};

enum class OversamplingFactor : std::int32_t {
    Off = 1,
    X2 = 2,
    X4 = 4,
    X8 = 8,
};

enum class PhaseMode : std::int32_t {
    MinimumPhase = 0,
    LinearPhase = 1,
};

// Per-channel parameter ranges from the spec's VST3 parameter schema.
inline constexpr float kInputMinDb = -20.0f;
inline constexpr float kInputMaxDb = 20.0f;
inline constexpr float kThresholdMin = 0.0f;
inline constexpr float kThresholdMax = 10.0f;
inline constexpr float kBiasMin = 0.0f;
inline constexpr float kBiasMax = 10.0f;
inline constexpr float kOutputMinDb = -18.0f;
inline constexpr float kOutputMaxDb = 18.0f;
inline constexpr float kCalibrationMinDbfs = -24.0f;
inline constexpr float kCalibrationMaxDbfs = -10.0f;
inline constexpr float kSidechainHpfMaxHz = 400.0f;
inline constexpr float kSidechainTiltMaxDb = 6.0f;

struct ChannelParams {
    float inputDb = 0.0f;
    float threshold = 0.0f;
    float bias = 5.0f;
    float attack = 0.5f;  // normalized 0..1 over the active VAR range
    float release = 0.5f; // normalized 0..1 over the active VAR range
    float outputDb = 0.0f;
    TimeConstant timeConstant = TimeConstant::Rc1;
};

struct GlobalParams {
    float detectorLink = 1.0f;    // 0..1 (0..100%)
    float thdColor = 1.0f;        // 0..2 (0..200%)
    float sidechainHpfHz = 0.0f;  // 0 = off, otherwise 20..400 Hz
    float sidechainTiltDb = 0.0f; // -6..+6 dB around 1 kHz
    float mix = 1.0f;             // 0..1
    float balance = 0.0f;         // -1..+1
    float calibrationDbfs = -18.0f;
    StereoTopology topology = StereoTopology::LeftRight;
    SidechainTap tap = SidechainTap::Feedback;
    SidechainSource source = SidechainSource::Internal;
    bool sidechainListen = false;
    bool autoGain = false;
    bool trueBypass = false;
    bool delta = false;
    bool controlGang = true;
    // Measurement/voicing seam: false bypasses the transformer/output tone
    // chain while leaving the cell's own THD/Color curve active.
    bool toneChain = true;
};

// Non-automatable configuration that rides in the plugin state blob.
struct EngineConfig {
    bool calibrationLocked = true;
    std::int32_t unitSeed = 0;
    OversamplingFactor liveOversampling = OversamplingFactor::X2;
    OversamplingFactor renderOversampling = OversamplingFactor::X4;
    PhaseMode phaseMode = PhaseMode::MinimumPhase;
    // Phase 0 experiment seam: 1st-order ADAA on the tube output stage.
    bool outputAdaa = false;
};

struct EngineParams {
    ChannelParams channel[2];
    GlobalParams global;
    EngineConfig config;
};

} // namespace mesh_dsp
