#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

#include <doctest/doctest.h>

#include "FactoryPresets.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "ui/MeshValueFormat.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

class XorShift32 {
public:
    explicit XorShift32(std::uint32_t seed) : state_(seed == 0u ? 0x9E3779B9u : seed) {}
    std::uint32_t nextUint() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }
    float nextFloat() {
        const float unit = static_cast<float>(nextUint() >> 8) * (1.0f / 8388608.0f);
        return (unit * 2.0f) - 1.0f;
    }

private:
    std::uint32_t state_;
};

std::vector<float> makeWhiteNoise(int frames, std::uint32_t seed, float rms) {
    XorShift32 rng(seed);
    std::vector<float> values(static_cast<std::size_t>(frames));
    const float scale = rms * std::sqrt(3.0f);
    for (int i = 0; i < frames; ++i) {
        values[static_cast<std::size_t>(i)] = scale * rng.nextFloat();
    }
    return values;
}

// Paul Kellet's economy pink-noise filter, high-passed at 40 Hz (the raw
// filter carries most of its energy below the audio band) and normalised to
// the requested RMS.
std::vector<float> makePinkNoise(int frames, std::uint32_t seed, float rms) {
    XorShift32 rng(seed);
    std::vector<float> values(static_cast<std::size_t>(frames));
    float b0 = 0.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
    float b3 = 0.0f;
    float b4 = 0.0f;
    float b5 = 0.0f;
    float b6 = 0.0f;
    constexpr double kSampleRate = 48000.0;
    const float coefficient = static_cast<float>(1.0 / (1.0 + (2.0 * kPi * 40.0 / kSampleRate)));
    float previousInput = 0.0f;
    float previousStage = 0.0f;
    float highPassA = 0.0f;
    float highPassB = 0.0f;
    double energy = 0.0;
    for (int i = 0; i < frames; ++i) {
        const float white = rng.nextFloat();
        b0 = 0.99886f * b0 + white * 0.0555179f;
        b1 = 0.99332f * b1 + white * 0.0750759f;
        b2 = 0.96900f * b2 + white * 0.1538520f;
        b3 = 0.86650f * b3 + white * 0.3104856f;
        b4 = 0.55000f * b4 + white * 0.5329522f;
        b5 = -0.7616f * b5 - white * 0.0168980f;
        const float pink = b0 + b1 + b2 + b3 + b4 + b5 + b6 + (white * 0.5362f);
        b6 = white * 0.115926f;
        // Two cascaded one-pole high-passes at 40 Hz.
        highPassA = coefficient * (highPassA + pink - previousInput);
        previousInput = pink;
        highPassB = coefficient * (highPassB + highPassA - previousStage);
        previousStage = highPassA;
        values[static_cast<std::size_t>(i)] = highPassB;
        energy += static_cast<double>(highPassB) * highPassB;
    }
    const float measured = static_cast<float>(std::sqrt(energy / std::max(frames, 1)));
    const float scale = (measured > 1.0e-12f) ? (rms / measured) : 1.0f;
    for (auto& value : values) {
        value *= scale;
    }
    return values;
}

std::vector<float> makeTone(int frames, double amplitude, double frequency, double sampleRate) {
    std::vector<float> values(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        values[static_cast<std::size_t>(i)] =
            static_cast<float>(amplitude * std::sin((2.0 * kPi * frequency * i) / sampleRate));
    }
    return values;
}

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

// Renders a mono signal to both channels through processBlock and returns the
// left channel. The processor must already be prepared.
std::vector<float> renderStereo(MeshAudioProcessor& processor, const std::vector<float>& input,
                                int blockSize) {
    const int frames = static_cast<int>(input.size());
    std::vector<float> output(static_cast<std::size_t>(frames), 0.0f);
    juce::AudioBuffer<float> buffer(2, blockSize);
    juce::MidiBuffer midi;
    for (int offset = 0; offset < frames; offset += blockSize) {
        const int count = std::min(blockSize, frames - offset);
        buffer.setSize(2, count, false, false, true);
        for (int channel = 0; channel < 2; ++channel) {
            std::copy(input.begin() + offset, input.begin() + offset + count,
                      buffer.getWritePointer(channel));
        }
        processor.processBlock(buffer, midi);
        std::copy(buffer.getReadPointer(0), buffer.getReadPointer(0) + count,
                  output.begin() + offset);
    }
    return output;
}

// Renders a mono main signal with a mono key on the sidechain bus (4-channel
// buffer: main L/R then sidechain L/R).
std::vector<float> renderWithSidechain(MeshAudioProcessor& processor,
                                       const std::vector<float>& input,
                                       const std::vector<float>& key, int blockSize) {
    const int frames = static_cast<int>(input.size());
    std::vector<float> output(static_cast<std::size_t>(frames), 0.0f);
    juce::AudioBuffer<float> buffer(4, blockSize);
    juce::MidiBuffer midi;
    for (int offset = 0; offset < frames; offset += blockSize) {
        const int count = std::min(blockSize, frames - offset);
        buffer.setSize(4, count, false, false, true);
        for (int channel = 0; channel < 4; ++channel) {
            const auto& source = (channel < 2) ? input : key;
            std::copy(source.begin() + offset, source.begin() + offset + count,
                      buffer.getWritePointer(channel));
        }
        processor.processBlock(buffer, midi);
        std::copy(buffer.getReadPointer(0), buffer.getReadPointer(0) + count,
                  output.begin() + offset);
    }
    return output;
}

void configureProcessor(MeshAudioProcessor& processor, float liveOversampling, float phaseMode,
                        float mix, bool bypass) {
    setValue(processor, mesh_ids::liveOversampling, liveOversampling);
    setValue(processor, mesh_ids::phaseMode, phaseMode);
    setValue(processor, mesh_ids::mix, mix);
    setValue(processor, mesh_ids::bypass, bypass ? 1.0f : 0.0f);
    setValue(processor, mesh_ids::thdColor, 0.0f);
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

#if defined(_WIN32)
constexpr unsigned char kGainReductionIid[16] = {
    0x2c, 0x29, 0x3c, 0x8e, 0x92, 0x95, 0x9d, 0x4f, 0xb2, 0x59, 0x0b, 0x1e, 0x10, 0x0e, 0x41, 0x98,
};
#else
constexpr unsigned char kGainReductionIid[16] = {
    0x8e, 0x3c, 0x29, 0x2c, 0x95, 0x92, 0x4f, 0x9d, 0xb2, 0x59, 0x0b, 0x1e, 0x10, 0x0e, 0x41, 0x98,
};
#endif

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
        for (const auto& presetName : mesh::presets::names()) {
            REQUIRE_FALSE(presetName.containsIgnoreCase(name));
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

TEST_CASE("Control Gang moves the companion channel control") {
    MeshAudioProcessor processor;
    REQUIRE(rawValue(processor, mesh_ids::controlGang) == doctest::Approx(1.0f));

    processor.setGangedParameterValue(mesh_ids::chInput[0], 5.0f);
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(5.0f));
    REQUIRE(rawValue(processor, mesh_ids::chInput[1]) == doctest::Approx(5.0f));

    processor.setGangedParameterValue(mesh_ids::chBias[1], 2.0f);
    REQUIRE(rawValue(processor, mesh_ids::chBias[0]) == doctest::Approx(2.0f));
    REQUIRE(rawValue(processor, mesh_ids::chBias[1]) == doctest::Approx(2.0f));

    REQUIRE(MeshAudioProcessor::companionParameterId(mesh_ids::chTime[0]) ==
            juce::String(mesh_ids::chTime[1]));
    REQUIRE(MeshAudioProcessor::companionParameterId(mesh_ids::mix).isEmpty());

    setValue(processor, mesh_ids::controlGang, 0.0f);
    processor.setGangedParameterValue(mesh_ids::chInput[0], -4.0f);
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(-4.0f));
    REQUIRE(rawValue(processor, mesh_ids::chInput[1]) == doctest::Approx(5.0f));
}

TEST_CASE("Mix 0 and True Bypass null across every OS and phase mode") {
    constexpr int frames = 12000;
    constexpr int blockSize = 512;
    const std::vector<float> input = makeWhiteNoise(frames, 0x12345678u, 0.2f);

    for (int osChoice = 0; osChoice < 4; ++osChoice) {
        for (int phaseChoice = 0; phaseChoice < 2; ++phaseChoice) {
            for (const bool trueBypass : {false, true}) {
                MeshAudioProcessor processor;
                configureProcessor(processor, static_cast<float>(osChoice),
                                   static_cast<float>(phaseChoice), trueBypass ? 100.0f : 0.0f,
                                   trueBypass);
                processor.prepareToPlay(48000.0, blockSize);
                processor.flushAsyncUpdates();
                const int latency = processor.getLatencySamples();
                REQUIRE(latency == processor.expectedLatencySamples());

                const std::vector<float> output = renderStereo(processor, input, blockSize);
                float maxDifference = 0.0f;
                for (int i = latency; i < frames; ++i) {
                    maxDifference = std::max(
                        maxDifference, std::fabs(output[static_cast<std::size_t>(i)] -
                                                 input[static_cast<std::size_t>(i - latency)]));
                }
                INFO("os " << osChoice << " phase " << phaseChoice << " bypass " << trueBypass
                           << " latency " << latency << " max diff " << maxDifference);
                if (osChoice == 0) {
                    REQUIRE(latency == 0);
                }
                REQUIRE(maxDifference < 1.0e-6f);
            }
        }
    }
}

TEST_CASE("Reported latency matches the measured wet-path delay") {
    constexpr double rate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int frames = 8192;
    for (int osChoice = 0; osChoice < 4; ++osChoice) {
        for (int phaseChoice = 0; phaseChoice < 2; ++phaseChoice) {
            MeshAudioProcessor processor;
            configureProcessor(processor, static_cast<float>(osChoice),
                               static_cast<float>(phaseChoice), 100.0f, false);
            setValue(processor, mesh_ids::chThreshold[0], 10.0f);
            setValue(processor, mesh_ids::chThreshold[1], 10.0f);
            processor.prepareToPlay(rate, blockSize);
            processor.flushAsyncUpdates();
            const int reported = processor.getLatencySamples();

            int measured = 0;
            if (phaseChoice == 1) {
                // Linear phase: a symmetric FIR impulse response peaks at the
                // exact half-order delay.
                std::vector<float> impulse(static_cast<std::size_t>(frames), 0.0f);
                impulse[200] = 0.1f;
                const std::vector<float> output = renderStereo(processor, impulse, blockSize);
                float peak = 0.0f;
                for (int i = 190; i < 400; ++i) {
                    const float value = std::fabs(output[static_cast<std::size_t>(i)]);
                    if (value > peak) {
                        peak = value;
                        measured = i - 200;
                    }
                }
            } else {
                // Min phase: cross-correlate a quiet 1 kHz sine with the wet
                // output and take the integer lag of maximum correlation.
                const std::vector<float> tone = makeTone(frames, 0.01, 1000.0, rate);
                const std::vector<float> output = renderStereo(processor, tone, blockSize);
                double best = -1.0;
                for (int lag = 0; lag <= 24; ++lag) {
                    double sum = 0.0;
                    for (int i = 1024; i < frames; ++i) {
                        sum += static_cast<double>(output[static_cast<std::size_t>(i)]) *
                               static_cast<double>(tone[static_cast<std::size_t>(i - lag)]);
                    }
                    if (sum > best) {
                        best = sum;
                        measured = lag;
                    }
                }
            }
            INFO("os " << osChoice << " phase " << phaseChoice << " reported " << reported
                       << " measured " << measured);
            REQUIRE(std::abs(measured - reported) <= 1);
        }
    }
}

TEST_CASE("External sidechain keys GR and a silent or disconnected key gives 0 dB") {
    constexpr double rate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int frames = 24000;
    const std::vector<float> mainAudio = makeTone(frames, 0.001, 220.0, rate);
    const std::vector<float> loudKey = makeTone(frames, 0.5, 1000.0, rate);
    const std::vector<float> silentKey(static_cast<std::size_t>(frames), 0.0f);

    juce::AudioProcessor::BusesLayout withSidechain;
    withSidechain.inputBuses.add(juce::AudioChannelSet::stereo());
    withSidechain.inputBuses.add(juce::AudioChannelSet::stereo());
    withSidechain.outputBuses.add(juce::AudioChannelSet::stereo());

    const auto configureExternal = [](MeshAudioProcessor& processor) {
        setValue(processor, mesh_ids::source, 1.0f); // External
        setValue(processor, mesh_ids::tap, 1.0f);    // Feed-Forward
        setValue(processor, mesh_ids::chThreshold[0], 7.0f);
        setValue(processor, mesh_ids::chThreshold[1], 7.0f);
        setValue(processor, mesh_ids::chBias[0], 5.0f);
        setValue(processor, mesh_ids::chBias[1], 5.0f);
        setValue(processor, mesh_ids::thdColor, 0.0f);
    };

    {
        MeshAudioProcessor processor;
        REQUIRE(processor.setBusesLayout(withSidechain));
        configureExternal(processor);
        processor.prepareToPlay(rate, blockSize);
        renderWithSidechain(processor, mainAudio, loudKey, blockSize);
        INFO("external key GR " << processor.gainReductionDb());
        REQUIRE(processor.gainReductionDb() > 1.0f);
    }
    {
        MeshAudioProcessor processor;
        REQUIRE(processor.setBusesLayout(withSidechain));
        configureExternal(processor);
        processor.prepareToPlay(rate, blockSize);
        renderWithSidechain(processor, mainAudio, silentKey, blockSize);
        INFO("silent key GR " << processor.gainReductionDb());
        REQUIRE(processor.gainReductionDb() < 0.1f);
    }
    {
        MeshAudioProcessor processor; // sidechain bus left disconnected
        configureExternal(processor);
        processor.prepareToPlay(rate, blockSize);
        renderStereo(processor, mainAudio, blockSize);
        INFO("disconnected key GR " << processor.gainReductionDb());
        REQUIRE(processor.gainReductionDb() < 0.1f);
    }
}

TEST_CASE("Level-Match one-shot writes Output and matches loudness within 0.5 LU") {
    constexpr double rate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int frames = static_cast<int>(rate) * 4;
    const std::vector<float> pink = makePinkNoise(frames, 0x600Du, 0.125f); // about -18 dBFS

    MeshAudioProcessor processor;
    setValue(processor, mesh_ids::chInput[0], 18.0f);
    setValue(processor, mesh_ids::chInput[1], 18.0f);
    setValue(processor, mesh_ids::chThreshold[0], 5.0f);
    setValue(processor, mesh_ids::chThreshold[1], 5.0f);
    setValue(processor, mesh_ids::chBias[0], 5.0f);
    setValue(processor, mesh_ids::chBias[1], 5.0f);
    setValue(processor, mesh_ids::thdColor, 0.0f);
    setValue(processor, mesh_ids::liveOversampling, 3.0f); // 8x for headroom
    processor.prepareToPlay(rate, blockSize);

    processor.triggerLevelMatch();
    REQUIRE(processor.isLevelMatchMeasuring());
    renderStereo(processor, pink, blockSize);
    processor.flushAsyncUpdates();
    REQUIRE_FALSE(processor.isLevelMatchMeasuring());
    REQUIRE(processor.levelMatchApplyCount() == 1);

    const float firstTrim = processor.lastLevelMatchTrimDb();
    INFO("first trim " << firstTrim << " dB, input " << processor.inputLufs() << " LUFS, output "
                       << processor.outputLufs() << " LUFS");
    REQUIRE(std::fabs(firstTrim) > 0.5f);
    REQUIRE(std::fabs(firstTrim) <= 18.0f);
    REQUIRE(rawValue(processor, mesh_ids::chOutput[0]) == doctest::Approx(firstTrim).epsilon(0.01));
    REQUIRE(rawValue(processor, mesh_ids::chOutput[1]) == doctest::Approx(firstTrim).epsilon(0.01));

    // A second measurement on the already-matched signal must be near zero.
    processor.triggerLevelMatch();
    renderStereo(processor, pink, blockSize);
    processor.flushAsyncUpdates();
    const float residual = processor.lastLevelMatchTrimDb();
    INFO("first trim " << firstTrim << " dB, residual " << residual << " dB");
    REQUIRE(std::fabs(residual) < 0.5f);
}

TEST_CASE("Render Oversampling engages for non-realtime processing") {
    MeshAudioProcessor processor;
    setValue(processor, mesh_ids::liveOversampling, 1.0f);   // 2x live
    setValue(processor, mesh_ids::renderOversampling, 2.0f); // 4x render
    setValue(processor, mesh_ids::phaseMode, 0.0f);
    processor.prepareToPlay(48000.0, 512);
    processor.flushAsyncUpdates();
    REQUIRE(processor.activeOversamplingFactor() == mesh_dsp::OversamplingFactor::X2);

    processor.setNonRealtime(true);
    juce::AudioBuffer<float> buffer(2, 512);
    fillSine(buffer);
    juce::MidiBuffer midi;
    processor.processBlock(buffer, midi);
    processor.flushAsyncUpdates();
    REQUIRE(processor.activeOversamplingFactor() == mesh_dsp::OversamplingFactor::X4);
    REQUIRE(processor.getLatencySamples() == processor.expectedLatencySamples());

    processor.setNonRealtime(false);
    fillSine(buffer);
    processor.processBlock(buffer, midi);
    processor.flushAsyncUpdates();
    REQUIRE(processor.activeOversamplingFactor() == mesh_dsp::OversamplingFactor::X2);
    REQUIRE(processor.getLatencySamples() == processor.expectedLatencySamples());
}

TEST_CASE("Offline renders with an identical seed are bit-identical") {
    constexpr int frames = 24000;
    constexpr int blockSize = 512;
    const std::vector<float> input = makePinkNoise(frames, 0x5EEDu, 0.2f);

    const auto renderOnce = [&]() {
        MeshAudioProcessor processor;
        setValue(processor, mesh_ids::chInput[0], 6.0f);
        setValue(processor, mesh_ids::chInput[1], 6.0f);
        setValue(processor, mesh_ids::chThreshold[0], 3.0f);
        setValue(processor, mesh_ids::chThreshold[1], 3.0f);
        setValue(processor, mesh_ids::unitSeed, 0.0f);
        setValue(processor, mesh_ids::liveOversampling, 1.0f);   // 2x
        setValue(processor, mesh_ids::renderOversampling, 3.0f); // 8x
        setValue(processor, mesh_ids::thdColor, 100.0f);
        processor.setNonRealtime(true);
        processor.prepareToPlay(48000.0, blockSize);
        processor.flushAsyncUpdates();
        REQUIRE(processor.activeOversamplingFactor() == mesh_dsp::OversamplingFactor::X8);
        return renderStereo(processor, input, blockSize);
    };

    const std::vector<float> first = renderOnce();
    const std::vector<float> second = renderOnce();
    REQUIRE(first.size() == second.size());
    std::size_t differences = 0;
    for (std::size_t i = 0; i < first.size(); ++i) {
        if (std::memcmp(&first[i], &second[i], sizeof(float)) != 0) {
            ++differences;
        }
    }
    REQUIRE(differences == 0);
}

TEST_CASE("All sample rates and buffer sizes process finite audio") {
    const double rates[] = {44100.0, 48000.0, 88200.0, 96000.0, 192000.0};
    const int blockSizes[] = {1, 7, 32, 64, 128, 512, 1024, 4096};
    for (const double rate : rates) {
        for (const int blockSize : blockSizes) {
            MeshAudioProcessor processor;
            processor.prepareToPlay(rate, blockSize);
            juce::AudioBuffer<float> buffer(2, blockSize);
            juce::MidiBuffer midi;
            double phase = 0.0;
            for (int block = 0; block < 4; ++block) {
                for (int i = 0; i < blockSize; ++i) {
                    const float sample = static_cast<float>(0.2 * std::sin(phase));
                    phase += 2.0 * kPi * 1000.0 / rate;
                    buffer.setSample(0, i, sample);
                    buffer.setSample(1, i, sample);
                }
                processor.processBlock(buffer, midi);
                REQUIRE(bufferIsFinite(buffer));
            }
        }
    }
}

TEST_CASE("Hostile input, rapid automation and non-realtime toggles stay finite") {
    constexpr int blockSize = 256;
    MeshAudioProcessor processor;
    juce::AudioProcessor::BusesLayout withSidechain;
    withSidechain.inputBuses.add(juce::AudioChannelSet::stereo());
    withSidechain.inputBuses.add(juce::AudioChannelSet::stereo());
    withSidechain.outputBuses.add(juce::AudioChannelSet::stereo());
    REQUIRE(processor.setBusesLayout(withSidechain));
    processor.prepareToPlay(48000.0, blockSize);

    juce::AudioBuffer<float> buffer(4, blockSize);
    juce::MidiBuffer midi;
    const auto mainOutputIsFinite = [&buffer, blockSize] {
        juce::AudioBuffer<float> mainView(buffer.getArrayOfWritePointers(), 2, blockSize);
        return bufferIsFinite(mainView);
    };

    const float hostile[] = {std::numeric_limits<float>::quiet_NaN(),
                             std::numeric_limits<float>::infinity(),
                             -std::numeric_limits<float>::infinity(), 1000.0f, 1.0e-30f};
    int hostileIndex = 0;
    for (int block = 0; block < 64; ++block) {
        for (int channel = 0; channel < 4; ++channel) {
            for (int i = 0; i < blockSize; ++i) {
                const float value = hostile[(hostileIndex++) % 5];
                buffer.setSample(channel, i, value);
            }
        }
        if ((block % 8) == 0) {
            processor.setNonRealtime((block % 16) == 0);
        }
        processor.processBlock(buffer, midi);
        REQUIRE(mainOutputIsFinite());
    }

    // Rapid block-boundary automation of every automatable parameter.
    auto* bypassParameter = processor.valueTreeState().getParameter(mesh_ids::bypass);
    for (int block = 0; block < 128; ++block) {
        for (auto* parameter : processor.getParameters()) {
            if (parameter->isAutomatable() && (parameter != bypassParameter)) {
                const float value = static_cast<float>((block * 37 + hostileIndex) % 100) / 100.0f;
                parameter->setValueNotifyingHost(value);
            }
        }
        for (int channel = 0; channel < 4; ++channel) {
            for (int i = 0; i < blockSize; ++i) {
                buffer.setSample(channel, i,
                                 0.2f * std::sin(2.0f * juce::MathConstants<float>::pi *
                                                 static_cast<float>(i + block * blockSize) *
                                                 1000.0f / 48000.0f));
            }
        }
        processor.processBlock(buffer, midi);
        REQUIRE(mainOutputIsFinite());
    }
}

TEST_CASE("Numeric entry parser clamps, snaps HPF and rejects garbage") {
    float value = 0.0f;
    REQUIRE(mesh::ui::parseParameterText("+3.5 dB", -20.0f, 20.0f, false, value));
    REQUIRE(value == doctest::Approx(3.5f));
    REQUIRE(mesh::ui::parseParameterText("12.5 Hz", 0.0f, 400.0f, true, value));
    REQUIRE(value == doctest::Approx(20.0f));
    REQUIRE(mesh::ui::parseParameterText("999", 0.0f, 10.0f, false, value));
    REQUIRE(value == doctest::Approx(10.0f));
    REQUIRE(mesh::ui::parseParameterText("4.90", 0.0f, 10.0f, false, value));
    REQUIRE(value == doctest::Approx(4.9f).epsilon(0.001));
    REQUIRE_FALSE(mesh::ui::parseParameterText("abc", 0.0f, 10.0f, false, value));
    REQUIRE_FALSE(mesh::ui::parseParameterText("-", 0.0f, 10.0f, false, value));
    REQUIRE_FALSE(mesh::ui::parseParameterText("", 0.0f, 10.0f, false, value));
}

TEST_CASE("Factory presets load and respect Calibration and Unit Seed locks") {
    REQUIRE(mesh::presets::names().size() == 6);
    REQUIRE(mesh::presets::create("Mix Bus Glue").isValid());
    REQUIRE_FALSE(mesh::presets::create("Does Not Exist").isValid());

    MeshAudioProcessor processor;
    setValue(processor, mesh_ids::calibration, -12.0f);
    setValue(processor, mesh_ids::calibrationLock, 1.0f);
    setValue(processor, mesh_ids::unitSeed, 42.0f);
    setValue(processor, mesh_ids::seedLock, 1.0f);

    for (const auto& name : mesh::presets::names()) {
        REQUIRE(processor.loadPresetState(mesh::presets::create(name)));
        REQUIRE(rawValue(processor, mesh_ids::calibration) == doctest::Approx(-12.0f));
        REQUIRE(rawValue(processor, mesh_ids::unitSeed) == doctest::Approx(42.0f));
    }

    REQUIRE(processor.loadPresetState(mesh::presets::create("Mix Bus Glue")));
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(3.0f));
    REQUIRE(rawValue(processor, mesh_ids::chThreshold[0]) == doctest::Approx(4.9f));
    REQUIRE(rawValue(processor, mesh_ids::chBias[0]) == doctest::Approx(5.6f));
    REQUIRE(rawValue(processor, mesh_ids::chTime[0]) == doctest::Approx(1.0f));
    REQUIRE(rawValue(processor, mesh_ids::chOutput[0]) == doctest::Approx(1.8f));
    REQUIRE(rawValue(processor, mesh_ids::thdColor) == doctest::Approx(105.0f));
    REQUIRE(rawValue(processor, mesh_ids::sidechainHpf) == doctest::Approx(90.0f));
    REQUIRE(rawValue(processor, mesh_ids::sidechainTilt) == doctest::Approx(-1.0f));
    REQUIRE(rawValue(processor, mesh_ids::autoGain) == doctest::Approx(1.0f));

    // Unlocked targets accept the preset's Calibration and Unit Seed.
    setValue(processor, mesh_ids::calibrationLock, 0.0f);
    setValue(processor, mesh_ids::seedLock, 0.0f);
    REQUIRE(processor.loadPresetState(mesh::presets::create("Mix Bus Glue")));
    REQUIRE(rawValue(processor, mesh_ids::calibration) == doctest::Approx(-18.0f));
    REQUIRE(rawValue(processor, mesh_ids::unitSeed) == doctest::Approx(104.0f));
}

TEST_CASE("Editor creates, paints, resizes and toggles the Drawer") {
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    REQUIRE(processor.hasEditor());
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    REQUIRE(editor != nullptr);
    auto* meshEditor = dynamic_cast<MeshAudioProcessorEditor*>(editor.get());
    REQUIRE(meshEditor != nullptr);

    const std::pair<int, int> sizes[] = {
        {765, 423}, {1020, 564}, {1275, 705}, {1530, 846}, {2040, 1128}};
    for (const auto& [width, height] : sizes) {
        editor->setSize(width, height);
        REQUIRE(editor->getWidth() == width);
        REQUIRE(editor->getHeight() == height);
        const auto snapshot = editor->createComponentSnapshot(editor->getLocalBounds());
        REQUIRE(snapshot.isValid());
        REQUIRE(meshEditor->contentFits());
    }

    editor->setSize(1020, 564);
    meshEditor->setDrawerOpen(true);
    REQUIRE(meshEditor->isDrawerOpen());
    editor->setSize(1020, 700);
    REQUIRE(meshEditor->contentFits());
    const auto openSnapshot = editor->createComponentSnapshot(editor->getLocalBounds());
    REQUIRE(openSnapshot.isValid());
    meshEditor->setDrawerOpen(false);
    REQUIRE_FALSE(meshEditor->isDrawerOpen());
}

TEST_CASE("Rapid editor creation and destruction during audio stays safe") {
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    fillSine(buffer);
    for (int iteration = 0; iteration < 8; ++iteration) {
        std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
        REQUIRE(editor != nullptr);
        editor->setSize(1020, 564);
        processor.processBlock(buffer, midi);
        REQUIRE(bufferIsFinite(buffer));
        if (auto* meshEditor = dynamic_cast<MeshAudioProcessorEditor*>(editor.get())) {
            meshEditor->setDrawerOpen((iteration % 2) != 0);
        }
    }
}

TEST_CASE("Preset loads while the Drawer is toggled stay safe") {
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    REQUIRE(editor != nullptr);
    auto* meshEditor = dynamic_cast<MeshAudioProcessorEditor*>(editor.get());
    REQUIRE(meshEditor != nullptr);

    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    const auto presetNames = mesh::presets::names();
    for (int iteration = 0; iteration < presetNames.size(); ++iteration) {
        meshEditor->setDrawerOpen((iteration % 2) != 0);
        REQUIRE(processor.loadPresetState(mesh::presets::create(presetNames[iteration])));
        fillSine(buffer);
        processor.processBlock(buffer, midi);
        REQUIRE(bufferIsFinite(buffer));
    }
}

TEST_CASE("Ticket 11: PreSonus IGainReductionInfo matches Windows COM INLINE_UID layout") {
    MeshAudioProcessor processor;
    auto* extensions = processor.getVST3ClientExtensions();
    REQUIRE(extensions != nullptr);

    // Exact VST3 INLINE_UID(0x8e3c292c, 0x95924f9d, 0xb2590b1e, 0x100e4198)
    // layout under Windows COM_COMPATIBLE == 1.
    const unsigned char comIid[16] = {
        0x2c, 0x29, 0x3c, 0x8e, 0x92, 0x95, 0x9d, 0x4f,
        0xb2, 0x59, 0x0b, 0x1e, 0x10, 0x0e, 0x41, 0x98,
    };
    Steinberg::TUID iid{};
    std::memcpy(iid, comIid, 16);
    void* obj = nullptr;
    const auto res = extensions->queryIEditController(iid, &obj);
    CHECK(res == 0);
    CHECK(obj != nullptr);
    if (obj != nullptr) {
        static_cast<HostGainReductionInfo*>(obj)->release();
    }
}

TEST_CASE("Ticket 11: Repeated state save/reload/A-B does not exponentially nest XML") {
    MeshAudioProcessor processor;
    setValue(processor, mesh_ids::chThreshold[0], 5.0f);
    processor.copyAtoB();
    processor.toggleAB();
    setValue(processor, mesh_ids::chThreshold[0], 8.0f);

    juce::MemoryBlock firstBlob;
    processor.getStateInformation(firstBlob);
    const std::size_t initialSize = firstBlob.getSize();
    REQUIRE(initialSize > 0);

    juce::MemoryBlock blob = firstBlob;
    for (int cycle = 0; cycle < 6; ++cycle) {
        MeshAudioProcessor restored;
        restored.setStateInformation(blob.getData(), static_cast<int>(blob.getSize()));
        restored.toggleAB();
        restored.copyAtoB();
        blob.reset();
        restored.getStateInformation(blob);
    }

    INFO("initialSize=" << initialSize << " after 6 cycles=" << blob.getSize());
    CHECK(blob.getSize() < initialSize * 2u);
}

TEST_CASE("Ticket 11: Corrupt slotB, bad version string, and NaN XML params are sanitized") {
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 256);

    // 1. Version string "1abc" must be rejected as invalid.
    {
        auto tree = processor.currentStateTree();
        tree.setProperty("stateVersion", "1abc", nullptr);
        setValue(processor, mesh_ids::chThreshold[0], 7.0f);
        juce::MemoryBlock blob;
        if (auto xml = tree.createXml()) {
            juce::AudioProcessor::copyXmlToBinary(*xml, blob);
        }
        processor.setStateInformation(blob.getData(), static_cast<int>(blob.getSize()));
        CHECK(rawValue(processor, mesh_ids::chThreshold[0]) == doctest::Approx(0.0f));
    }

    // 2. Corrupt slotB with wrong root tag must not corrupt APVTS on toggleAB.
    {
        auto tree = processor.currentStateTree();
        tree.setProperty("slotB", "<Evil/>", nullptr);
        juce::MemoryBlock blob;
        if (auto xml = tree.createXml()) {
            juce::AudioProcessor::copyXmlToBinary(*xml, blob);
        }
        processor.setStateInformation(blob.getData(), static_cast<int>(blob.getSize()));
        processor.toggleAB();
        CHECK(processor.valueTreeState().state.hasType("MeshState"));
    }

    // 3. NaN parameter value in XML must not poison audio output.
    {
        auto tree = processor.currentStateTree();
        for (int i = 0; i < tree.getNumChildren(); ++i) {
            auto child = tree.getChild(i);
            if (child.getProperty("id").toString() == mesh_ids::chInput[0]) {
                child.setProperty("value", "NaN", nullptr);
            }
        }
        juce::MemoryBlock blob;
        if (auto xml = tree.createXml()) {
            juce::AudioProcessor::copyXmlToBinary(*xml, blob);
        }
        processor.setStateInformation(blob.getData(), static_cast<int>(blob.getSize()));
        juce::AudioBuffer<float> buffer(2, 256);
        juce::MidiBuffer midi;
        fillSine(buffer);
        processor.processBlock(buffer, midi);
        REQUIRE(bufferIsFinite(buffer));
        CHECK(buffer.getRMSLevel(0, 0, 256) > 0.05f);
    }
}

TEST_CASE("Ticket 11: MeshValueFormat VAR times match mesh_dsp::ballisticsFor logarithmic law") {
    const auto expected = mesh_dsp::ballisticsFor(mesh_dsp::TimeConstant::Var2, 0.5f, 0.5f);
    const juce::String attackText = mesh::ui::formatAttackMs(7, 0.5f);
    const juce::String releaseText = mesh::ui::formatReleaseMs(7, 0.5f);
    INFO("VAR2 0.5: DSP=" << expected.attackMs << "ms/" << expected.releaseMs << "ms UI="
                          << attackText.toStdString() << "/" << releaseText.toStdString());
    CHECK(attackText == (juce::String(expected.attackMs, 1) + " ms"));
    CHECK(releaseText == (juce::String(static_cast<int>(std::lround(expected.releaseMs))) + " ms"));
}

TEST_CASE("Ticket 11: True Bypass zeroes reported GR and getTailLengthSeconds is non-zero") {
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 256);
    CHECK(processor.getTailLengthSeconds() > 0.0);

    setValue(processor, mesh_ids::chThreshold[0], 10.0f);
    setValue(processor, mesh_ids::chThreshold[1], 10.0f);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    for (int i = 0; i < 40; ++i) {
        fillSine(buffer, 0.8f);
        processor.processBlock(buffer, midi);
    }
    REQUIRE(processor.gainReductionDb() > 3.0f);

    setValue(processor, mesh_ids::bypass, 1.0f);
    fillSine(buffer, 0.8f);
    processor.processBlock(buffer, midi);
    CHECK(processor.gainReductionDb() == doctest::Approx(0.0f));
    CHECK(processor.channelGainReductionDb(0) == doctest::Approx(0.0f));
}

TEST_CASE("Ticket 11: Level-Match on silence does not apply a false match") {
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    const int before = processor.levelMatchApplyCount();
    processor.triggerLevelMatch();
    juce::AudioBuffer<float> silence(2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 320; ++i) {
        silence.clear();
        processor.processBlock(silence, midi);
    }
    processor.flushAsyncUpdates();
    CHECK(processor.levelMatchApplyCount() == before);
    CHECK_FALSE(processor.isLevelMatchMeasuring());
}

TEST_CASE("Ticket 13: Factory preset load preserves Drawer quality and monitoring state") {
    MeshAudioProcessor processor;
    setValue(processor, mesh_ids::chInput[0], -6.0f);
    setValue(processor, mesh_ids::liveOversampling, 3.0f);   // 8x
    setValue(processor, mesh_ids::renderOversampling, 1.0f); // 2x
    setValue(processor, mesh_ids::phaseMode, 1.0f);          // Linear-Phase
    setValue(processor, mesh_ids::bypass, 1.0f);
    setValue(processor, mesh_ids::delta, 1.0f);

    REQUIRE(processor.loadPresetState(mesh::presets::create("Mix Bus Glue")));
    CHECK(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(3.0f));
    CHECK(rawValue(processor, mesh_ids::chThreshold[0]) == doctest::Approx(4.9f));
    CHECK(rawValue(processor, mesh_ids::liveOversampling) == doctest::Approx(3.0f));
    CHECK(rawValue(processor, mesh_ids::renderOversampling) == doctest::Approx(1.0f));
    CHECK(rawValue(processor, mesh_ids::phaseMode) == doctest::Approx(1.0f));
    CHECK(rawValue(processor, mesh_ids::bypass) == doctest::Approx(1.0f));
    CHECK(rawValue(processor, mesh_ids::delta) == doctest::Approx(1.0f));

    // A single Undo reverts the preset load back to prior channel settings
    // while keeping preserved Drawer/monitoring settings untouched.
    REQUIRE(processor.undoManager().undo());
    CHECK(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(-6.0f));
    CHECK(rawValue(processor, mesh_ids::chThreshold[0]) == doctest::Approx(0.0f));
    CHECK(rawValue(processor, mesh_ids::liveOversampling) == doctest::Approx(3.0f));
    CHECK(rawValue(processor, mesh_ids::bypass) == doctest::Approx(1.0f));
    CHECK(rawValue(processor, mesh_ids::delta) == doctest::Approx(1.0f));
}

TEST_CASE("Ticket 13: copyAtoB copies active slot into inactive slot in both directions") {
    MeshAudioProcessor processor;
    REQUIRE_FALSE(processor.isSlotBActive());

    setValue(processor, mesh_ids::chInput[0], 6.0f);
    processor.copyAtoB(); // A -> B
    setValue(processor, mesh_ids::chInput[0], -3.0f);

    processor.toggleAB(); // Switch to B
    REQUIRE(processor.isSlotBActive());
    REQUIRE(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(6.0f));

    setValue(processor, mesh_ids::chInput[0], 11.0f);
    processor.copyAtoB();                             // B -> A while B is active
    setValue(processor, mesh_ids::chInput[0], 14.0f); // Mutate B after copy

    processor.toggleAB(); // Switch back to A; must hold the independent 11.0f copy
    REQUIRE_FALSE(processor.isSlotBActive());
    CHECK(rawValue(processor, mesh_ids::chInput[0]) == doctest::Approx(11.0f));
}

TEST_CASE("Ticket 13: Editor child UI strings contain no forbidden trademarks and paint in M/S and "
          "Mono") {
    const juce::StringArray banned{"cockos-effects", "Fairchild", "UnFairchild", "Teletronix",
                                   "LA-2A"};
    MeshAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    REQUIRE(editor != nullptr);
    auto* meshEditor = dynamic_cast<MeshAudioProcessorEditor*>(editor.get());
    REQUIRE(meshEditor != nullptr);
    meshEditor->setDrawerOpen(true);

    int inspectedStrings = 0;
    const auto checkText = [&](const juce::String& text) {
        if (text.isEmpty()) {
            return;
        }
        ++inspectedStrings;
        for (const auto& forbidden : banned) {
            INFO("UI text='" << text.toStdString() << "' vs '" << forbidden.toStdString() << "'");
            REQUIRE_FALSE(text.containsIgnoreCase(forbidden));
        }
    };

    const auto walk = [&](auto&& self, juce::Component* component) -> void {
        if (component == nullptr) {
            return;
        }
        checkText(component->getName());
        if (const auto* label = dynamic_cast<juce::Label*>(component)) {
            checkText(label->getText());
        }
        if (const auto* button = dynamic_cast<juce::Button*>(component)) {
            checkText(button->getButtonText());
        }
        if (const auto* combo = dynamic_cast<juce::ComboBox*>(component)) {
            checkText(combo->getText());
            for (int i = 0; i < combo->getNumItems(); ++i) {
                checkText(combo->getItemText(i));
            }
        }
        if (auto* tooltip = dynamic_cast<juce::TooltipClient*>(component)) {
            checkText(tooltip->getTooltip());
        }
        for (int i = 0; i < component->getNumChildComponents(); ++i) {
            self(self, component->getChildComponent(i));
        }
    };
    walk(walk, editor.get());
    CHECK(inspectedStrings > 20);

    // Paint in M/S mode and in Mono layout to exercise TelemetryPanel M/S and Mono branches.
    setValue(processor, mesh_ids::topology, 1.0f);
    meshEditor->timerCallback();
    CHECK(editor->createComponentSnapshot(editor->getLocalBounds()).isValid());

    MeshAudioProcessor monoProcessor;
    juce::AudioProcessor::BusesLayout mono;
    mono.inputBuses.add(juce::AudioChannelSet::mono());
    mono.inputBuses.add(juce::AudioChannelSet::disabled());
    mono.outputBuses.add(juce::AudioChannelSet::mono());
    REQUIRE(monoProcessor.setBusesLayout(mono));
    monoProcessor.prepareToPlay(48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> monoEditor(monoProcessor.createEditor());
    REQUIRE(monoEditor != nullptr);
    auto* monoMeshEditor = dynamic_cast<MeshAudioProcessorEditor*>(monoEditor.get());
    REQUIRE(monoMeshEditor != nullptr);
    monoMeshEditor->timerCallback();
    CHECK(monoEditor->createComponentSnapshot(monoEditor->getLocalBounds()).isValid());
}
