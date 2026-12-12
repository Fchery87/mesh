#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "ParameterLayout.h"
#include "mesh_dsp/mesh_engine.h"
#include "mesh_dsp/var_mu_cell.h"

class MeshAudioProcessor final : public juce::AudioProcessor,
                                 private juce::Timer,
                                 private juce::ValueTree::Listener,
                                 private juce::AudioProcessorValueTreeState::Listener {
public:
    MeshAudioProcessor();
    ~MeshAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Mesh"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 5.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destinationData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;
    void setNonRealtime(bool isNonRealtime) noexcept override;
    juce::AudioProcessorParameter* getBypassParameter() const override;
    juce::VST3ClientExtensions* getVST3ClientExtensions() override;

    // Test/UI seams.
    juce::AudioProcessorValueTreeState& valueTreeState() noexcept { return apvts_; }
    [[nodiscard]] float gainReductionDb() const noexcept { return gainReductionDb_.load(); }
    [[nodiscard]] juce::UndoManager& undoManager() noexcept { return undoManager_; }
    void copyAtoB();
    void toggleAB();
    [[nodiscard]] bool isSlotBActive() const noexcept { return activeSlotB_; }
    [[nodiscard]] juce::ValueTree currentStateTree();
    bool loadPresetState(const juce::ValueTree& preset);
    void resetToDefaults();
    [[nodiscard]] int expectedLatencySamples() const noexcept;
    [[nodiscard]] mesh_dsp::OversamplingFactor activeOversamplingFactor() const noexcept {
        return activeOversampling_.load();
    }
    [[nodiscard]] mesh_dsp::PhaseMode activePhaseMode() const noexcept {
        return activePhase_.load();
    }

    // Control Gang: message thread. Moves the companion channel control when
    // the gang is enabled, leaving the VST3 parameter tree independent.
    [[nodiscard]] static juce::String companionParameterId(const juce::String& parameterID);
    void setGangedParameterValue(const juce::String& parameterID, float value);

    // Level-Match: start a one-shot measurement; once ~3 s of audio has been
    // metered the resulting trim is written to Output on the message thread.
    void triggerLevelMatch();
    void cancelLevelMatch();
    [[nodiscard]] bool isLevelMatchMeasuring() const noexcept { return levelMatchArmed_.load(); }
    [[nodiscard]] float lastLevelMatchTrimDb() const noexcept { return levelMatchTrimDb_.load(); }
    [[nodiscard]] int levelMatchApplyCount() const noexcept { return levelMatchApplyCount_.load(); }
    [[nodiscard]] float inputLufs() const noexcept { return inputLufsDb_.load(); }
    [[nodiscard]] float outputLufs() const noexcept { return outputLufsDb_.load(); }

    // 60 Hz meter bridge: per-channel block RMS before/after processing and
    // per-channel gain reduction. Message-thread reads only.
    [[nodiscard]] float inputRmsDb(int channel) const noexcept {
        return inputRmsDb_[(channel == 1) ? 1 : 0].load();
    }
    [[nodiscard]] float outputRmsDb(int channel) const noexcept {
        return outputRmsDb_[(channel == 1) ? 1 : 0].load();
    }
    [[nodiscard]] float channelGainReductionDb(int channel) const noexcept {
        return channelGrDb_[(channel == 1) ? 1 : 0].load();
    }

    // UI gestures: begin/end a host-visible change gesture on the parameter and
    // its Control Gang companion when applicable.
    void beginParameterGesture(const juce::String& parameterID);
    void endParameterGesture(const juce::String& parameterID);
    void setParameterToDefault(const juce::String& parameterID);

    // Test seam: drain pending message-thread updates on the calling thread.
    void flushAsyncUpdates() { pollMessageThreadUpdates(); }

private:
    void timerCallback() override;
    void pollMessageThreadUpdates();
    void valueTreePropertyChanged(juce::ValueTree& tree, const juce::Identifier& property) override;
    void valueTreeRedirected(juce::ValueTree& tree) override;
    void parameterChanged(const juce::String& parameterID, float newValue) override;

    [[nodiscard]] static int latencyConfigIndex(mesh_dsp::OversamplingFactor factor,
                                                mesh_dsp::PhaseMode phase) noexcept;
    [[nodiscard]] juce::ValueTree cleanParameterState(const juce::ValueTree& source) const;
    void sanitizeStateTree(juce::ValueTree& tree) const;

    [[nodiscard]] mesh_dsp::EngineParams buildEngineParams() const;
    void applyEngineParams();
    void updateLatency();
    void initialiseSlots();
    void setParameterValue(const char* id, float value);
    void applyLevelMatchTrim(float trimDb);
    [[nodiscard]] float rawValue(const char* id) const;
    [[nodiscard]] int rawChoice(const char* id) const;
    [[nodiscard]] bool rawBool(const char* id) const;

    juce::UndoManager undoManager_;
    juce::AudioProcessorValueTreeState apvts_;
    juce::StringArray watchedParameterIds_;
    mesh_dsp::MeshEngine engine_{};
    mesh_dsp::VarMuCell cell_{};
    mesh_dsp::EngineParams activeParams_{};
    std::atomic<bool> paramsDirty_{true};
    std::atomic<bool> latencyUpdateNeeded_{false};
    std::atomic<bool> nonRealtime_{false};
    std::atomic<bool> prepared_{false};
    std::array<std::atomic<int>, 8> cachedLatencies_{};
    std::atomic<float> gainReductionDb_{0.0f};
    std::atomic<mesh_dsp::OversamplingFactor> activeOversampling_{mesh_dsp::OversamplingFactor::X2};
    std::atomic<mesh_dsp::PhaseMode> activePhase_{mesh_dsp::PhaseMode::MinimumPhase};
    std::atomic<std::uint32_t> levelMatchGeneration_{0u};
    std::uint32_t audioLevelMatchGeneration_{0u};
    std::atomic<std::uint32_t> levelMatchReadyGen_{0u};
    std::atomic<bool> levelMatchArmed_{false};
    std::atomic<bool> levelMatchDisarmPending_{false};
    std::atomic<bool> levelMatchValid_{false};
    std::atomic<float> levelMatchTrimDb_{0.0f};
    std::atomic<int> levelMatchApplyCount_{0};
    std::atomic<float> inputLufsDb_{-120.0f};
    std::atomic<float> outputLufsDb_{-120.0f};
    std::atomic<float> inputRmsDb_[2]{{-120.0f}, {-120.0f}};
    std::atomic<float> outputRmsDb_[2]{{-120.0f}, {-120.0f}};
    std::atomic<float> channelGrDb_[2]{{0.0f}, {0.0f}};
    double sampleRate_ = 48000.0;
    int blockSize_ = 512;
    bool meteringActive_ = false;
    juce::ValueTree slotA_{};
    juce::ValueTree slotB_{};
    bool activeSlotB_ = false;
    juce::String activeGesturePrimary_{};
    juce::String activeGestureCompanion_{};

    struct Vst3Extensions;
    std::unique_ptr<Vst3Extensions> vst3Extensions_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MeshAudioProcessor)
};
