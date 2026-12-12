#include "ParameterLayout.h"

#include "mesh_dsp/params.h"

using namespace juce;

namespace {

void addChannelParameters(AudioProcessorValueTreeState::ParameterLayout& layout, int channel) {
    const String prefix = "Ch" + String(channel + 1) + " ";
    const auto automatable = AudioParameterFloatAttributes().withAutomatable(true);
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::chInput[channel], 1}, prefix + "Input",
        NormalisableRange<float>(mesh_dsp::kInputMinDb, mesh_dsp::kInputMaxDb, 0.01f), 0.0f,
        automatable.withLabel("dB")));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::chThreshold[channel], 1}, prefix + "Threshold",
        NormalisableRange<float>(mesh_dsp::kThresholdMin, mesh_dsp::kThresholdMax, 0.01f), 0.0f,
        automatable));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::chBias[channel], 1}, prefix + "Bias",
        NormalisableRange<float>(mesh_dsp::kBiasMin, mesh_dsp::kBiasMax, 0.01f), 5.0f,
        automatable));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::chAttack[channel], 1}, prefix + "Attack",
        NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f, automatable));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::chRelease[channel], 1}, prefix + "Release",
        NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f, automatable));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::chOutput[channel], 1}, prefix + "Output",
        NormalisableRange<float>(mesh_dsp::kOutputMinDb, mesh_dsp::kOutputMaxDb, 0.01f), 0.0f,
        automatable.withLabel("dB")));
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID{mesh_ids::chTime[channel], 1}, prefix + "Time",
        StringArray{"1", "2", "3", "4", "5", "6", "VAR1", "VAR2", "VAR3", "VAR4"}, 0));
}

} // namespace

AudioProcessorValueTreeState::ParameterLayout createMeshParameterLayout() {
    AudioProcessorValueTreeState::ParameterLayout layout;
    for (int channel = 0; channel < 2; ++channel) {
        addChannelParameters(layout, channel);
    }

    const auto automatable = AudioParameterFloatAttributes().withAutomatable(true);
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::detectorLink, 1}, "Detector Link",
        NormalisableRange<float>(0.0f, 100.0f, 0.1f), 100.0f, automatable.withLabel("%")));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::thdColor, 1}, "THD/Color",
        NormalisableRange<float>(0.0f, 200.0f, 0.1f), 100.0f, automatable.withLabel("%")));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::sidechainHpf, 1}, "Sidechain HPF",
        NormalisableRange<float>(0.0f, mesh_dsp::kSidechainHpfMaxHz, 1.0f), 0.0f,
        automatable.withLabel("Hz")));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::sidechainTilt, 1}, "Sidechain Tilt",
        NormalisableRange<float>(-mesh_dsp::kSidechainTiltMaxDb, mesh_dsp::kSidechainTiltMaxDb,
                                 0.1f),
        0.0f, automatable.withLabel("dB")));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID{mesh_ids::mix, 1}, "Mix",
                                                     NormalisableRange<float>(0.0f, 100.0f, 0.1f),
                                                     100.0f, automatable.withLabel("%")));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::balance, 1}, "Balance",
        NormalisableRange<float>(-100.0f, 100.0f, 0.1f), 0.0f, automatable.withLabel("%")));

    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID{mesh_ids::topology, 1}, "Stereo Topology", StringArray{"L/R", "M/S"}, 0));
    layout.add(std::make_unique<AudioParameterChoice>(ParameterID{mesh_ids::tap, 1},
                                                      "Sidechain Tap",
                                                      StringArray{"Feedback", "Feed-Forward"}, 0));
    layout.add(std::make_unique<AudioParameterChoice>(ParameterID{mesh_ids::source, 1},
                                                      "Sidechain Source",
                                                      StringArray{"Internal", "External"}, 0));
    layout.add(std::make_unique<AudioParameterBool>(ParameterID{mesh_ids::listen, 1},
                                                    "Sidechain Listen", false));
    layout.add(std::make_unique<AudioParameterBool>(ParameterID{mesh_ids::autoGain, 1}, "Auto Gain",
                                                    false));
    layout.add(
        std::make_unique<AudioParameterBool>(ParameterID{mesh_ids::delta, 1}, "Delta", false));
    layout.add(std::make_unique<AudioParameterBool>(ParameterID{mesh_ids::bypass, 1}, "True Bypass",
                                                    false));
    layout.add(std::make_unique<AudioParameterBool>(
        ParameterID{mesh_ids::controlGang, 1}, "Control Gang", true,
        AudioParameterBoolAttributes().withAutomatable(false)));

    const auto configFloat = AudioParameterFloatAttributes().withAutomatable(false);
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{mesh_ids::calibration, 1}, "Calibration",
        NormalisableRange<float>(mesh_dsp::kCalibrationMinDbfs, mesh_dsp::kCalibrationMaxDbfs,
                                 0.1f),
        -18.0f, configFloat.withLabel("dBFS")));
    layout.add(std::make_unique<AudioParameterBool>(
        ParameterID{mesh_ids::calibrationLock, 1}, "Calibration Lock", true,
        AudioParameterBoolAttributes().withAutomatable(false)));
    layout.add(std::make_unique<AudioParameterInt>(
        ParameterID{mesh_ids::unitSeed, 1}, "Unit Seed", 0, mesh_dsp::kUnitSeedMax, 0,
        AudioParameterIntAttributes().withAutomatable(false)));
    layout.add(std::make_unique<AudioParameterBool>(
        ParameterID{mesh_ids::seedLock, 1}, "Unit Seed Lock", true,
        AudioParameterBoolAttributes().withAutomatable(false)));
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID{mesh_ids::liveOversampling, 1}, "Live Oversampling",
        StringArray{"Off", "2x", "4x", "8x"}, 1,
        AudioParameterChoiceAttributes().withAutomatable(false)));
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID{mesh_ids::renderOversampling, 1}, "Render Oversampling",
        StringArray{"Same", "2x", "4x", "8x"}, 2,
        AudioParameterChoiceAttributes().withAutomatable(false)));
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID{mesh_ids::phaseMode, 1}, "Phase Mode", StringArray{"Min-Phase", "Linear-Phase"},
        0, AudioParameterChoiceAttributes().withAutomatable(false)));

    return layout;
}
