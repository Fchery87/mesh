#include "PluginProcessor.h"

#include "PluginEditor.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace {

float blockRmsDb(const float* samples, int numSamples) noexcept {
    if ((samples == nullptr) || (numSamples <= 0)) {
        return -120.0f;
    }
    double energy = 0.0;
    for (int i = 0; i < numSamples; ++i) {
        const double value = static_cast<double>(samples[i]);
        energy += value * value;
    }
    const double rms = std::sqrt(energy / static_cast<double>(numSamples));
    return static_cast<float>(20.0 * std::log10(std::max(rms, 1.0e-6)));
}

} // namespace

namespace {

namespace mesh_vst3 {

using tresult = std::int32_t;
using uint32 = std::uint32_t;

// PreSonus IGainReductionInfo (public domain extension). The vtable order must
// match Steinberg::FUnknown exactly; do not add a virtual destructor.
struct FUnknown {
    virtual tresult queryInterface(const char iid[16], void** obj) = 0;
    virtual uint32 addRef() = 0;
    virtual uint32 release() = 0;
};

struct IGainReductionInfo : FUnknown {
    virtual double getGainReductionValueInDb() = 0;
};

constexpr std::uint32_t kGainReductionIid[4] = {0x8e3c292c, 0x95924f9d, 0xb2590b1e, 0x100e4198};

class GainReductionInfo final : public IGainReductionInfo {
public:
    explicit GainReductionInfo(const std::atomic<float>& gainReductionDb)
        : gainReductionDb_(gainReductionDb) {}

    tresult queryInterface(const char iid[16], void** obj) override {
        std::uint32_t words[4];
        std::memcpy(words, iid, sizeof(words));
        if ((words[0] == kGainReductionIid[0]) && (words[1] == kGainReductionIid[1]) &&
            (words[2] == kGainReductionIid[2]) && (words[3] == kGainReductionIid[3])) {
            *obj = static_cast<IGainReductionInfo*>(this);
            addRef();
            return 0;
        }
        *obj = nullptr;
        return -1;
    }

    uint32 addRef() override { return ++references_; }

    uint32 release() override {
        const uint32 count = --references_;
        if (count < 1u) {
            references_ = 1u;
            return 1u;
        }
        return count;
    }

    double getGainReductionValueInDb() override {
        return -static_cast<double>(std::max(0.0f, gainReductionDb_.load()));
    }

private:
    const std::atomic<float>& gainReductionDb_;
    std::atomic<uint32> references_{1u};
};

} // namespace mesh_vst3

} // namespace

struct MeshAudioProcessor::Vst3Extensions final : juce::VST3ClientExtensions {
    explicit Vst3Extensions(const std::atomic<float>& gainReductionDb) : info(gainReductionDb) {}

    int32_t queryIEditController(const Steinberg::TUID iid, void** obj) override {
        std::uint32_t words[4];
        std::memcpy(words, iid, sizeof(words));
        if (std::equal(std::begin(words), std::end(words),
                       std::begin(mesh_vst3::kGainReductionIid))) {
            *obj = static_cast<mesh_vst3::IGainReductionInfo*>(&info);
            info.addRef();
            return 0;
        }
        *obj = nullptr;
        return -1;
    }

    int32_t queryIAudioProcessor(const Steinberg::TUID iid, void** obj) override {
        return queryIEditController(iid, obj);
    }

    mesh_vst3::GainReductionInfo info;
};

MeshAudioProcessor::MeshAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                         .withInput("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts_(*this, &undoManager_, "MeshState", createMeshParameterLayout()) {
    apvts_.state.addListener(this);
    // Listen to parameters directly so automation is picked up at the next
    // block boundary instead of waiting for APVTS's 10 Hz state-tree flush.
    for (auto* parameter : getParameters()) {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter)) {
            watchedParameterIds_.add(ranged->paramID);
            apvts_.addParameterListener(ranged->paramID, this);
        }
    }
    vst3Extensions_ = std::make_unique<Vst3Extensions>(gainReductionDb_);
    for (int channel = 0; channel < 2; ++channel) {
        inputRmsDb_[channel].store(-120.0f);
        outputRmsDb_[channel].store(-120.0f);
        channelGrDb_[channel].store(0.0f);
    }
    initialiseSlots();
}

MeshAudioProcessor::~MeshAudioProcessor() {
    for (const auto& id : watchedParameterIds_) {
        apvts_.removeParameterListener(id, this);
    }
    apvts_.state.removeListener(this);
    cancelPendingUpdate();
}

float MeshAudioProcessor::rawValue(const char* id) const {
    if (const auto* value = apvts_.getRawParameterValue(id)) {
        return value->load();
    }
    return 0.0f;
}

int MeshAudioProcessor::rawChoice(const char* id) const {
    return static_cast<int>(std::lround(rawValue(id)));
}

bool MeshAudioProcessor::rawBool(const char* id) const {
    return rawValue(id) >= 0.5f;
}

mesh_dsp::EngineParams MeshAudioProcessor::buildEngineParams() const {
    mesh_dsp::EngineParams params;
    for (int channel = 0; channel < 2; ++channel) {
        auto& target = params.channel[channel];
        target.inputDb = rawValue(mesh_ids::chInput[channel]);
        target.threshold = rawValue(mesh_ids::chThreshold[channel]);
        target.bias = rawValue(mesh_ids::chBias[channel]);
        target.attack = rawValue(mesh_ids::chAttack[channel]);
        target.release = rawValue(mesh_ids::chRelease[channel]);
        target.outputDb = rawValue(mesh_ids::chOutput[channel]);
        target.timeConstant =
            static_cast<mesh_dsp::TimeConstant>(rawChoice(mesh_ids::chTime[channel]) + 1);
    }

    params.global.detectorLink = rawValue(mesh_ids::detectorLink) / 100.0f;
    params.global.thdColor = rawValue(mesh_ids::thdColor) / 100.0f;
    params.global.sidechainHpfHz = rawValue(mesh_ids::sidechainHpf);
    if (params.global.sidechainHpfHz < 20.0f) {
        params.global.sidechainHpfHz = 0.0f;
    }
    params.global.sidechainTiltDb = rawValue(mesh_ids::sidechainTilt);
    params.global.mix = rawValue(mesh_ids::mix) / 100.0f;
    params.global.balance = rawValue(mesh_ids::balance) / 100.0f;
    params.global.topology = (rawChoice(mesh_ids::topology) == 0)
                                 ? mesh_dsp::StereoTopology::LeftRight
                                 : mesh_dsp::StereoTopology::MidSide;
    params.global.tap = (rawChoice(mesh_ids::tap) == 0) ? mesh_dsp::SidechainTap::Feedback
                                                        : mesh_dsp::SidechainTap::FeedForward;
    params.global.source = (rawChoice(mesh_ids::source) == 0) ? mesh_dsp::SidechainSource::Internal
                                                              : mesh_dsp::SidechainSource::External;
    params.global.sidechainListen = rawBool(mesh_ids::listen);
    params.global.autoGain = rawBool(mesh_ids::autoGain);
    params.global.delta = rawBool(mesh_ids::delta);
    params.global.trueBypass = rawBool(mesh_ids::bypass);
    params.global.toneChain = true;
    params.global.controlGang = rawBool(mesh_ids::controlGang);
    params.global.calibrationDbfs = rawValue(mesh_ids::calibration);

    params.config.unitSeed = rawChoice(mesh_ids::unitSeed);
    params.config.calibrationLocked = rawBool(mesh_ids::calibrationLock);
    const int liveChoice = std::clamp(rawChoice(mesh_ids::liveOversampling), 0, 3);
    const int renderChoice = std::clamp(rawChoice(mesh_ids::renderOversampling), 0, 3);
    const auto liveFactor = static_cast<mesh_dsp::OversamplingFactor>(1 << liveChoice);
    const auto renderFactor = (renderChoice == 0)
                                  ? liveFactor
                                  : static_cast<mesh_dsp::OversamplingFactor>(1 << renderChoice);
    params.config.liveOversampling = liveFactor;
    params.config.renderOversampling = renderFactor;
    params.config.phaseMode = (rawChoice(mesh_ids::phaseMode) == 0)
                                  ? mesh_dsp::PhaseMode::MinimumPhase
                                  : mesh_dsp::PhaseMode::LinearPhase;
    if (nonRealtime_.load()) {
        params.config.liveOversampling = renderFactor;
    }
    return params;
}

void MeshAudioProcessor::applyEngineParams() {
    if (!prepared_) {
        return;
    }
    activeParams_ = buildEngineParams();
    activeOversampling_.store(activeParams_.config.liveOversampling);
    activePhase_.store(activeParams_.config.phaseMode);
    engine_.setParams(activeParams_);
}

void MeshAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    blockSize_ = juce::jmax(1, samplesPerBlock);
    engine_.prepare(sampleRate_, blockSize_);
    engine_.setGainCell(&cell_);
    if (auto* mainBus = getBus(false, 0)) {
        engine_.setMono(mainBus->getNumberOfChannels() == 1);
    }
    for (int channel = 0; channel < 2; ++channel) {
        inputRmsDb_[channel].store(-120.0f);
        outputRmsDb_[channel].store(-120.0f);
        channelGrDb_[channel].store(0.0f);
    }
    prepared_ = true;
    paramsDirty_.store(true);
    applyEngineParams();
    setLatencySamples(engine_.latencySamples());
}

bool MeshAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto mainIn = layouts.getMainInputChannelSet();
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainIn != mainOut) {
        return false;
    }
    if ((mainIn != juce::AudioChannelSet::mono()) && (mainIn != juce::AudioChannelSet::stereo())) {
        return false;
    }
    if (layouts.inputBuses.size() > 1) {
        const auto sidechain = layouts.inputBuses[1];
        if (!sidechain.isDisabled() && (sidechain != juce::AudioChannelSet::mono()) &&
            (sidechain != juce::AudioChannelSet::stereo())) {
            return false;
        }
    }
    return true;
}

void MeshAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;
    if (!prepared_) {
        return;
    }

    if (levelMatchArmPending_.exchange(false) && levelMatchArmed_.load()) {
        engine_.setMetering(true);
        engine_.resetLevelMatch();
        meteringActive_ = true;
    }
    if (levelMatchDisarmPending_.exchange(false)) {
        engine_.setMetering(false);
        meteringActive_ = false;
    }

    if (paramsDirty_.exchange(false)) {
        applyEngineParams();
    }

    auto main = getBusBuffer(buffer, false, 0);
    const int numSamples = main.getNumSamples();
    const int numChannels = main.getNumChannels();
    if ((numSamples <= 0) || (numChannels <= 0)) {
        return;
    }
    float* channels[2] = {main.getWritePointer(0),
                          (numChannels > 1) ? main.getWritePointer(1) : nullptr};
    const float inputRms0 = blockRmsDb(channels[0], numSamples);
    const float inputRms1 = (numChannels > 1) ? blockRmsDb(channels[1], numSamples) : inputRms0;

    const float* sidechain[2] = {nullptr, nullptr};
    int sidechainChannels = 0;
    if (auto* sidechainBus = getBus(true, 1); (sidechainBus != nullptr) &&
                                              sidechainBus->isEnabled() &&
                                              (sidechainBus->getNumberOfChannels() > 0)) {
        auto side = getBusBuffer(buffer, true, 1);
        sidechainChannels = side.getNumChannels();
        sidechain[0] = side.getReadPointer(0);
        sidechain[1] = (sidechainChannels > 1) ? side.getReadPointer(1) : sidechain[0];
    }

    if (sidechain[0] != nullptr) {
        engine_.processWithSidechain(channels, numChannels, sidechain, sidechainChannels,
                                     numSamples);
    } else {
        engine_.process(channels, numChannels, numSamples);
    }
    gainReductionDb_.store(std::max(cell_.gainReductionDb(0), cell_.gainReductionDb(1)));

    inputRmsDb_[0].store(inputRms0);
    inputRmsDb_[1].store(inputRms1);
    outputRmsDb_[0].store(blockRmsDb(channels[0], numSamples));
    outputRmsDb_[1].store((numChannels > 1) ? blockRmsDb(channels[1], numSamples)
                                            : outputRmsDb_[0].load());
    channelGrDb_[0].store(cell_.gainReductionDb(0));
    channelGrDb_[1].store((numChannels > 1) ? cell_.gainReductionDb(1) : channelGrDb_[0].load());

    if (meteringActive_) {
        inputLufsDb_.store(engine_.inputLufs());
        outputLufsDb_.store(engine_.outputLufs());
        if (levelMatchArmed_.load() && engine_.levelMatchReady()) {
            levelMatchTrimDb_.store(engine_.levelMatchTrimDb());
            levelMatchArmed_.store(false);
            levelMatchReady_.store(true);
            triggerAsyncUpdate();
        }
    }
}

juce::AudioProcessorParameter* MeshAudioProcessor::getBypassParameter() const {
    return apvts_.getParameter(mesh_ids::bypass);
}

juce::VST3ClientExtensions* MeshAudioProcessor::getVST3ClientExtensions() {
    return vst3Extensions_.get();
}

juce::AudioProcessorEditor* MeshAudioProcessor::createEditor() {
    return new MeshAudioProcessorEditor(*this);
}

void MeshAudioProcessor::beginParameterGesture(const juce::String& parameterID) {
    undoManager_.beginNewTransaction();
    if (auto* parameter = apvts_.getParameter(parameterID)) {
        parameter->beginChangeGesture();
    }
    if (rawBool(mesh_ids::controlGang)) {
        const auto companion = companionParameterId(parameterID);
        if (companion.isNotEmpty()) {
            if (auto* parameter = apvts_.getParameter(companion)) {
                parameter->beginChangeGesture();
            }
        }
    }
}

void MeshAudioProcessor::endParameterGesture(const juce::String& parameterID) {
    if (auto* parameter = apvts_.getParameter(parameterID)) {
        parameter->endChangeGesture();
    }
    if (rawBool(mesh_ids::controlGang)) {
        const auto companion = companionParameterId(parameterID);
        if (companion.isNotEmpty()) {
            if (auto* parameter = apvts_.getParameter(companion)) {
                parameter->endChangeGesture();
            }
        }
    }
}

void MeshAudioProcessor::setParameterToDefault(const juce::String& parameterID) {
    if (auto* parameter = apvts_.getParameter(parameterID)) {
        const auto value = parameter->convertFrom0to1(parameter->getDefaultValue());
        beginParameterGesture(parameterID);
        setGangedParameterValue(parameterID, value);
        endParameterGesture(parameterID);
    }
}

void MeshAudioProcessor::setNonRealtime(bool isNonRealtime) noexcept {
    AudioProcessor::setNonRealtime(isNonRealtime);
    nonRealtime_.store(isNonRealtime);
    paramsDirty_.store(true);
    triggerAsyncUpdate();
}

void MeshAudioProcessor::handleAsyncUpdate() {
    if (levelMatchReady_.exchange(false)) {
        const float trim = levelMatchTrimDb_.load();
        if (!levelMatchApplied_.exchange(true)) {
            applyLevelMatchTrim(trim);
        }
        levelMatchDisarmPending_.store(true);
    }
    updateLatency();
}

void MeshAudioProcessor::triggerLevelMatch() {
    levelMatchReady_.store(false);
    levelMatchApplied_.store(false);
    levelMatchTrimDb_.store(0.0f);
    levelMatchDisarmPending_.store(false);
    levelMatchBaseOutputDb_[0] = rawValue(mesh_ids::chOutput[0]);
    levelMatchBaseOutputDb_[1] = rawValue(mesh_ids::chOutput[1]);
    levelMatchArmed_.store(true);
    levelMatchArmPending_.store(true);
}

void MeshAudioProcessor::cancelLevelMatch() {
    levelMatchArmed_.store(false);
    levelMatchArmPending_.store(false);
    levelMatchReady_.store(false);
    levelMatchDisarmPending_.store(true);
}

void MeshAudioProcessor::applyLevelMatchTrim(float trimDb) {
    levelMatchApplyCount_.fetch_add(1);
    if (!std::isfinite(trimDb) || (std::abs(trimDb) <= 0.01f)) {
        return;
    }
    for (int channel = 0; channel < 2; ++channel) {
        const float output = levelMatchBaseOutputDb_[channel] + trimDb;
        setParameterValue(mesh_ids::chOutput[channel], output);
    }
    paramsDirty_.store(true);
}

void MeshAudioProcessor::updateLatency() {
    if (!prepared_) {
        return;
    }
    const int latency = expectedLatencySamples();
    if (latency != getLatencySamples()) {
        setLatencySamples(latency);
    }
}

int MeshAudioProcessor::expectedLatencySamples() const noexcept {
    const auto params = buildEngineParams();
    return engine_.latencyForConfig(params.config.liveOversampling, params.config.phaseMode);
}

void MeshAudioProcessor::parameterChanged(const juce::String& parameterID, float) {
    paramsDirty_.store(true);
    if ((parameterID == mesh_ids::liveOversampling) ||
        (parameterID == mesh_ids::renderOversampling) || (parameterID == mesh_ids::phaseMode)) {
        triggerAsyncUpdate();
    }
}

void MeshAudioProcessor::valueTreePropertyChanged(juce::ValueTree&, const juce::Identifier&) {
    // replaceState()/setStateInformation() reconfigure parameters through the
    // tree; the listeners above handle ordinary edits.
    paramsDirty_.store(true);
}

void MeshAudioProcessor::valueTreeRedirected(juce::ValueTree&) {
    paramsDirty_.store(true);
    triggerAsyncUpdate();
}

juce::ValueTree MeshAudioProcessor::currentStateTree() {
    auto state = apvts_.copyState();
    state.setProperty("stateVersion", 1, nullptr);
    state.setProperty("slotA", slotA_.toXmlString(), nullptr);
    state.setProperty("slotB", slotB_.toXmlString(), nullptr);
    state.setProperty("activeSlotB", activeSlotB_, nullptr);
    return state;
}

void MeshAudioProcessor::getStateInformation(juce::MemoryBlock& destinationData) {
    const auto state = currentStateTree();
    if (auto xml = state.createXml()) {
        copyXmlToBinary(*xml, destinationData);
    }
}

void MeshAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (xml == nullptr) {
        resetToDefaults();
        return;
    }
    auto state = juce::ValueTree::fromXml(*xml);
    if (!state.isValid() || !state.hasType(apvts_.state.getType()) ||
        (state.getProperty("stateVersion").toString().getIntValue() != 1)) {
        resetToDefaults();
        return;
    }

    const juce::String slotA = state.getProperty("slotA").toString();
    const juce::String slotB = state.getProperty("slotB").toString();
    apvts_.replaceState(state);
    auto parsedA = slotA.isNotEmpty() ? juce::ValueTree::fromXml(slotA) : juce::ValueTree();
    auto parsedB = slotB.isNotEmpty() ? juce::ValueTree::fromXml(slotB) : juce::ValueTree();
    slotA_ = parsedA.isValid() ? parsedA : apvts_.copyState();
    slotB_ = parsedB.isValid() ? parsedB : slotA_.createCopy();
    activeSlotB_ = state.getProperty("activeSlotB").toString().getIntValue() != 0;
    paramsDirty_.store(true);
}

void MeshAudioProcessor::setParameterValue(const char* id, float value) {
    if (auto* parameter = apvts_.getParameter(id)) {
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    }
}

void MeshAudioProcessor::resetToDefaults() {
    for (auto* parameter : getParameters()) {
        if (parameter != nullptr) {
            parameter->setValueNotifyingHost(parameter->getDefaultValue());
        }
    }
    slotA_ = apvts_.copyState();
    slotB_ = slotA_.createCopy();
    activeSlotB_ = false;
    paramsDirty_.store(true);
}

void MeshAudioProcessor::initialiseSlots() {
    slotA_ = apvts_.copyState();
    slotB_ = slotA_.createCopy();
    activeSlotB_ = false;
}

void MeshAudioProcessor::copyAtoB() {
    slotB_ = apvts_.copyState();
}

void MeshAudioProcessor::toggleAB() {
    auto current = apvts_.copyState();
    if (!activeSlotB_) {
        slotA_ = current;
        apvts_.replaceState(slotB_);
        activeSlotB_ = true;
    } else {
        slotB_ = current;
        apvts_.replaceState(slotA_);
        activeSlotB_ = false;
    }
    paramsDirty_.store(true);
}

bool MeshAudioProcessor::loadPresetState(const juce::ValueTree& preset) {
    if (!preset.isValid() || !preset.hasType(apvts_.state.getType())) {
        return false;
    }
    const float calibration = rawValue(mesh_ids::calibration);
    const float seed = rawValue(mesh_ids::unitSeed);
    const bool calibrationLocked = rawBool(mesh_ids::calibrationLock);
    const bool seedLocked = rawBool(mesh_ids::seedLock);

    apvts_.replaceState(preset.createCopy());
    setParameterValue(mesh_ids::calibrationLock, calibrationLocked ? 1.0f : 0.0f);
    setParameterValue(mesh_ids::seedLock, seedLocked ? 1.0f : 0.0f);
    if (calibrationLocked) {
        setParameterValue(mesh_ids::calibration, calibration);
    }
    if (seedLocked) {
        setParameterValue(mesh_ids::unitSeed, seed);
    }
    paramsDirty_.store(true);
    return true;
}

juce::String MeshAudioProcessor::companionParameterId(const juce::String& parameterID) {
    const char* const* const lists[] = {
        mesh_ids::chInput,   mesh_ids::chThreshold, mesh_ids::chBias, mesh_ids::chAttack,
        mesh_ids::chRelease, mesh_ids::chOutput,    mesh_ids::chTime};
    for (const auto* list : lists) {
        for (int channel = 0; channel < 2; ++channel) {
            if (parameterID == list[channel]) {
                return list[1 - channel];
            }
        }
    }
    return {};
}

void MeshAudioProcessor::setGangedParameterValue(const juce::String& parameterID, float value) {
    setParameterValue(parameterID.toRawUTF8(), value);
    if (!rawBool(mesh_ids::controlGang)) {
        return;
    }
    const auto companion = companionParameterId(parameterID);
    if (companion.isNotEmpty()) {
        setParameterValue(companion.toRawUTF8(), value);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new MeshAudioProcessor();
}
