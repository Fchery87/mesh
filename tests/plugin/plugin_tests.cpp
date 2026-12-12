#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>

#include <doctest/doctest.h>

#include "PluginProcessor.h"

namespace {

float rawValue(MeshAudioProcessor& processor, const char* id) {
    const auto* value = processor.valueTreeState().getRawParameterValue(id);
    REQUIRE(value != nullptr);
    return value->load();
}

void setValue(MeshAudioProcessor& processor, const char* id, float value) {
    auto* parameter = processor.valueTreeState().getParameter(id);
    REQUIRE(parameter != nullptr);
    // Mirror a UI gesture: ParameterAttachment starts a new undo transaction,
    // and APVTS flushes parameter atomics into the state tree on its 10 Hz timer.
    processor.undoManager().beginNewTransaction();
    parameter->beginChangeGesture();
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    parameter->endChangeGesture();
    processor.valueTreeState().copyState();
}

void fillSine(juce::AudioBuffer<float>& buffer, float amplitude = 0.25f) {
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
        for (int i = 0; i < buffer.getNumSamples(); ++i) {
            buffer.setSample(channel, i,
                             amplitude * std::sin(2.0f * juce::MathConstants<float>::pi * 1000.0f *
                                                  static_cast<float>(i) / 48000.0f));
        }
    }
}

bool bufferIsFinite(const juce::AudioBuffer<float>& buffer) {
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
        for (int i = 0; i < buffer.getNumSamples(); ++i) {
            if (!std::isfinite(buffer.getSample(channel, i))) {
                return false;
            }
        }
    }
    return true;
}

// Local mirror of the PreSonus interface for the extension query test.
struct HostGainReductionInfo {
    virtual std::int32_t queryInterface(const char[16], void** obj) = 0;
    virtual std::uint32_t addRef() = 0;
    virtual std::uint32_t release() = 0;
    virtual double getGainReductionValueInDb() = 0;
};

constexpr std::uint32_t kGainReductionIid[4] = {0x8e3c292c, 0x95924f9d, 0xb2590b1e, 0x100e4198};

void makeGainReductionIid(char iid[16]) {
    std::memcpy(iid, kGainReductionIid, sizeof(kGainReductionIid));
}

} // namespace

TEST_CASE("MeshAudioProcessor instantiates in under 50 ms") {
    const auto start = std::chrono::steady_clock::now();
    MeshAudioProcessor processor;
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto millis = std::chrono::duration<double, std::milli>(elapsed).count();
    INFO("instantiation " << millis << " ms");
    REQUIRE(millis < 50.0);
    REQUIRE(processor.getName() == "Mesh");
}

TEST_CASE("MeshAudioProcessor supports mono, stereo and optional sidechain buses") {
    MeshAudioProcessor processor;
    REQUIRE(processor.getBusCount(true) == 2);
    REQUIRE(processor.getBusCount(false) == 1);

    juce::AudioProcessor::BusesLayout mono;
    mono.inputBuses.add(juce::AudioChannelSet::mono());
    mono.inputBuses.add(juce::AudioChannelSet::disabled());
    mono.outputBuses.add(juce::AudioChannelSet::mono());
    REQUIRE(processor.setBusesLayout(mono));
    REQUIRE(processor.getBus(false, 0)->getNumberOfChannels() == 1);

    juce::AudioProcessor::BusesLayout stereo;
    stereo.inputBuses.add(juce::AudioChannelSet::stereo());
    stereo.inputBuses.add(juce::AudioChannelSet::disabled());
    stereo.outputBuses.add(juce::AudioChannelSet::stereo());
    REQUIRE(processor.setBusesLayout(stereo));

    juce::AudioProcessor::BusesLayout withSidechain;
    withSidechain.inputBuses.add(juce::AudioChannelSet::stereo());
    withSidechain.inputBuses.add(juce::AudioChannelSet::stereo());
    withSidechain.outputBuses.add(juce::AudioChannelSet::stereo());
    REQUIRE(processor.setBusesLayout(withSidechain));
    REQUIRE(processor.getBus(true, 1)->isEnabled());

    juce::AudioProcessor::BusesLayout invalid;
    invalid.inputBuses.add(juce::AudioChannelSet::mono());
    invalid.outputBuses.add(juce::AudioChannelSet::stereo());
    REQUIRE_FALSE(processor.isBusesLayoutSupported(invalid));
}

TEST_CASE("State round-trips every parameter and the A/B slots") {
    MeshAudioProcessor source;
    setValue(source, mesh_ids::chInput[0], 7.5f);
    setValue(source, mesh_ids::chBias[1], 2.25f);
    setValue(source, mesh_ids::chTime[1], 4.0f);
    setValue(source, mesh_ids::calibration, -12.0f);
    setValue(source, mesh_ids::unitSeed, 123.0f);
    setValue(source, mesh_ids::mix, 42.0f);

    juce::MemoryBlock block;
    source.getStateInformation(block);
    REQUIRE(block.getSize() > 0);

    MeshAudioProcessor destination;
    destination.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    REQUIRE(rawValue(destination, mesh_ids::chInput[0]) == doctest::Approx(7.5f));
    REQUIRE(rawValue(destination, mesh_ids::chBias[1]) == doctest::Approx(2.25f));
    REQUIRE(rawValue(destination, mesh_ids::chTime[1]) == doctest::Approx(4.0f));
    REQUIRE(rawValue(destination, mesh_ids::calibration) == doctest::Approx(-12.0f));
    REQUIRE(rawValue(destination, mesh_ids::unitSeed) == doctest::Approx(123.0f));
    REQUIRE(rawValue(destination, mesh_ids::mix) == doctest::Approx(42.0f));
}

TEST_CASE("A/B slots survive state serialization") {
    MeshAudioProcessor source;
    setValue(source, mesh_ids::chInput[0], 6.0f);
    source.copyAtoB();
    setValue(source, mesh_ids::chInput[0], -3.0f);

    juce::MemoryBlock block;
    source.getStateInformation(block);

    MeshAudioProcessor destination;
    destination.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    REQUIRE(rawValue(destination, mesh_ids::chInput[0]) == doctest::Approx(-3.0f));
    destination.toggleAB();
    REQUIRE(rawValue(destination, mesh_ids::chInput[0]) == doctest::Approx(6.0f));
    destination.toggleAB();
    REQUIRE(rawValue(destination, mesh_ids::chInput[0]) == doctest::Approx(-3.0f));
}

TEST_CASE("Preset loading preserves locked Calibration and Unit Seed") {
    MeshAudioProcessor target;
    setValue(target, mesh_ids::calibration, -12.0f);
    setValue(target, mesh_ids::calibrationLock, 1.0f);
    setValue(target, mesh_ids::unitSeed, 42.0f);
    setValue(target, mesh_ids::seedLock, 1.0f);

    MeshAudioProcessor presetSource;
    setValue(presetSource, mesh_ids::calibration, -20.0f);
    setValue(presetSource, mesh_ids::unitSeed, 7.0f);
    const auto preset = presetSource.currentStateTree();

    REQUIRE(target.loadPresetState(preset));
    REQUIRE(rawValue(target, mesh_ids::calibration) == doctest::Approx(-12.0f));
    REQUIRE(rawValue(target, mesh_ids::unitSeed) == doctest::Approx(42.0f));

    setValue(target, mesh_ids::calibrationLock, 0.0f);
    setValue(target, mesh_ids::seedLock, 0.0f);
    REQUIRE(target.loadPresetState(preset));
    REQUIRE(rawValue(target, mesh_ids::calibration) == doctest::Approx(-20.0f));
    REQUIRE(rawValue(target, mesh_ids::unitSeed) == doctest::Approx(7.0f));
}

TEST_CASE("A/B switching and Undo/Redo work cleanly") {
    MeshAudioProcessor processor;
    setValue(processor, mesh_ids::chInput[0], 6.0f);
    processor.copyAtoB();
    setValue(processor, mesh_ids::chInput[0], -3.0f);

    processor.toggleAB();
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(6.0f));
    processor.toggleAB();
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(-3.0f));

    setValue(processor, mesh_ids::chInput[0], 10.0f);
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(10.0f));
    processor.undoManager().undo();
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(-3.0f));
    processor.undoManager().redo();
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(10.0f));
}

TEST_CASE("Metadata, parameters and programs contain no forbidden trademarks") {
    const juce::StringArray banned{"cockos-effects", "Fairchild", "UnFairchild", "Teletronix",
                                   "LA-2A"};
    MeshAudioProcessor processor;
    for (const auto& name : banned) {
        REQUIRE_FALSE(processor.getName().containsIgnoreCase(name));
        for (auto* parameter : processor.getParameters()) {
            REQUIRE(parameter != nullptr);
            REQUIRE_FALSE(parameter->getName(128).containsIgnoreCase(name));
        }
        for (int program = 0; program < processor.getNumPrograms(); ++program) {
            REQUIRE_FALSE(processor.getProgramName(program).containsIgnoreCase(name));
        }
    }
}

TEST_CASE("Corrupt, truncated and future-version state falls back to defaults") {
    MeshAudioProcessor processor;
    setValue(processor, mesh_ids::chInput[0], 9.0f);

    const char garbage[17] = "not a mesh state";
    processor.setStateInformation(garbage, sizeof(garbage));
    processor.setStateInformation(nullptr, 0);
    processor.setStateInformation(garbage, 3);

    auto future = processor.currentStateTree();
    future.setProperty("stateVersion", 99, nullptr);
    if (auto xml = future.createXml()) {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary(*xml, block);
        processor.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    }

    auto malformedVersion = processor.currentStateTree();
    malformedVersion.setProperty("stateVersion", juce::String("not-a-version"), nullptr);
    if (auto xml = malformedVersion.createXml()) {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary(*xml, block);
        processor.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    }

    for (auto* parameter : processor.getParameters()) {
        REQUIRE(parameter != nullptr);
        REQUIRE(std::isfinite(parameter->getValue()));
    }

    processor.prepareToPlay(48000.0, 512);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    fillSine(buffer);
    processor.processBlock(buffer, midi);
    REQUIRE(bufferIsFinite(buffer));
}

TEST_CASE("Stereo, mono and external-sidechain processing stay finite") {
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    juce::MidiBuffer midi;

    juce::AudioBuffer<float> stereo(2, 512);
    fillSine(stereo);
    processor.processBlock(stereo, midi);
    REQUIRE(bufferIsFinite(stereo));

    juce::AudioProcessor::BusesLayout mono;
    mono.inputBuses.add(juce::AudioChannelSet::mono());
    mono.inputBuses.add(juce::AudioChannelSet::disabled());
    mono.outputBuses.add(juce::AudioChannelSet::mono());
    REQUIRE(processor.setBusesLayout(mono));
    processor.prepareToPlay(48000.0, 512);
    juce::AudioBuffer<float> monoBuffer(1, 512);
    fillSine(monoBuffer);
    processor.processBlock(monoBuffer, midi);
    REQUIRE(bufferIsFinite(monoBuffer));

    juce::AudioProcessor::BusesLayout withSidechain;
    withSidechain.inputBuses.add(juce::AudioChannelSet::stereo());
    withSidechain.inputBuses.add(juce::AudioChannelSet::stereo());
    withSidechain.outputBuses.add(juce::AudioChannelSet::stereo());
    REQUIRE(processor.setBusesLayout(withSidechain));
    processor.prepareToPlay(48000.0, 512);
    juce::AudioBuffer<float> sidechainBuffer(4, 512);
    fillSine(sidechainBuffer);
    processor.processBlock(sidechainBuffer, midi);
    REQUIRE(bufferIsFinite(sidechainBuffer));
}

TEST_CASE("Live OS/phase and setNonRealtime update latency off the audio thread") {
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    REQUIRE(processor.getLatencySamples() == processor.expectedLatencySamples());

    setValue(processor, mesh_ids::liveOversampling, 0.0f); // Off
    processor.flushAsyncUpdates();
    REQUIRE(processor.getLatencySamples() == processor.expectedLatencySamples());

    setValue(processor, mesh_ids::liveOversampling, 2.0f); // 4x
    processor.flushAsyncUpdates();
    REQUIRE(processor.getLatencySamples() == processor.expectedLatencySamples());
    REQUIRE(processor.getLatencySamples() > 0);

    processor.setNonRealtime(true);
    processor.flushAsyncUpdates();
    REQUIRE(processor.getLatencySamples() == processor.expectedLatencySamples());
}

TEST_CASE("PreSonus IGainReductionInfo extension answers the VST3 query") {
    MeshAudioProcessor processor;
    auto* extensions = processor.getVST3ClientExtensions();
    REQUIRE(extensions != nullptr);

    char iid[16];
    makeGainReductionIid(iid);
    void* object = nullptr;
    REQUIRE(extensions->queryIEditController(iid, &object) == 0);
    REQUIRE(object != nullptr);
    auto* info = static_cast<HostGainReductionInfo*>(object);
    REQUIRE(info->getGainReductionValueInDb() <= 0.0);

    char wrongIid[16] = {};
    void* wrongObject = nullptr;
    REQUIRE(extensions->queryIEditController(wrongIid, &wrongObject) != 0);
    REQUIRE(wrongObject == nullptr);

    void* processorObject = nullptr;
    REQUIRE(extensions->queryIAudioProcessor(iid, &processorObject) == 0);
    REQUIRE(processorObject != nullptr);
    auto* processorInfo = static_cast<HostGainReductionInfo*>(processorObject);
    REQUIRE(processorInfo->getGainReductionValueInDb() <= 0.0);
}
