#include "PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "PluginEditor.h"

namespace {

// Minimal local mirror of the PreSonus VST3 gain-reduction extension
// (Steinberg FUnknown + PreSonus::IGainReductionInfo). Avoids pulling private
// VST3 SDK headers into our public surface while keeping the binary vtable and
// COM IID identical to what VST3 hosts query.
namespace mesh_vst3 {

using int32 = std::int32_t;
using uint32 = std::uint32_t;
using tresult = int32;

struct FUnknown {
    virtual tresult queryInterface(const char iid[16], void** obj) = 0;
    virtual uint32 addRef() = 0;
    virtual uint32 release() = 0;
};

struct IGainReductionInfo : FUnknown {
    virtual double getGainReductionValueInDb() = 0;
};

// Exact VST3 INLINE_UID(0x8e3c292c, 0x95924f9d, 0xb2590b1e, 0x100e4198) byte
// layout: on Windows (COM_COMPATIBLE == 1) word 0 is LE uint32, word 1 is two
// LE uint16s, and words 2..3 are big-endian bytes; on non-Windows all 4 words
// are big-endian.
#if defined(_WIN32)
constexpr unsigned char kGainReductionIid[16] = {
    0x2c, 0x29, 0x3c, 0x8e, 0x92, 0x95, 0x9d, 0x4f, 0xb2, 0x59, 0x0b, 0x1e, 0x10, 0x0e, 0x41, 0x98,
};
#else
constexpr unsigned char kGainReductionIid[16] = {
    0x8e, 0x3c, 0x29, 0x2c, 0x95, 0x92, 0x4f, 0x9d, 0xb2, 0x59, 0x0b, 0x1e, 0x10, 0x0e, 0x41, 0x98,
};
#endif

class GainReductionInfo final : public IGainReductionInfo {
public:
    explicit GainReductionInfo(const std::atomic<float>& gainReductionDb)
        : gainReductionDb_(gainReductionDb) {}

    tresult queryInterface(const char iid[16], void** obj) override {
        if ((iid == nullptr) || (obj == nullptr)) {
            return -1;
        }
        if (std::memcmp(iid, kGainReductionIid, sizeof(kGainReductionIid)) == 0) {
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

constexpr int kMaxStateBytes = 1024 * 1024;

} // namespace

struct MeshAudioProcessor::Vst3Extensions final : juce::VST3ClientExtensions {
    explicit Vst3Extensions(const std::atomic<float>& gainReductionDb) : info(gainReductionDb) {}

    int32_t queryIEditController(const Steinberg::TUID iid, void** obj) override {
        if ((iid == nullptr) || (obj == nullptr)) {
            return -1;
        }
        if (std::memcmp(iid, mesh_vst3::kGainReductionIid, sizeof(mesh_vst3::kGainReductionIid)) ==
            0) {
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
      apvts_(*this, &undoManager_, mesh_ids::kStateType, createMeshParameterLayout()),
      vst3Extensions_(std::make_unique<Vst3Extensions>(gainReductionDb_)) {
    for (auto& entry : cachedLatencies_) {
        entry.store(0);
    }
    apvts_.state.addListener(this);
    for (auto* parameter : getParameters()) {
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter)) {
            apvts_.addParameterListener(withId->paramID, this);
            watchedParameterIds_.add(withId->paramID);
        }
    }
    initialiseSlots();
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) {
        startTimerHz(30);
    }
}

MeshAudioProcessor::~MeshAudioProcessor() {
    stopTimer();
    apvts_.state.removeListener(this);
    for (const auto& id : watchedParameterIds_) {
        apvts_.removeParameterListener(id, this);
    }
}

int MeshAudioProcessor::latencyConfigIndex(mesh_dsp::OversamplingFactor factor,
                                           mesh_dsp::PhaseMode phase) noexcept {
    int factorIndex = 0;
    switch (factor) {
    case mesh_dsp::OversamplingFactor::Off:
        factorIndex = 0;
        break;
    case mesh_dsp::OversamplingFactor::X2:
        factorIndex = 1;
        break;
    case mesh_dsp::OversamplingFactor::X4:
        factorIndex = 2;
        break;
    case mesh_dsp::OversamplingFactor::X8:
        factorIndex = 3;
        break;
    }
    return (factorIndex * 2) + ((phase == mesh_dsp::PhaseMode::LinearPhase) ? 1 : 0);
}

float MeshAudioProcessor::rawValue(const char* id) const {
    if (auto* value = apvts_.getRawParameterValue(id)) {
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
    mesh_dsp::EngineParams params{};
    for (int channel = 0; channel < 2; ++channel) {
        params.channel[channel].inputDb = rawValue(mesh_ids::chInput[channel]);
        params.channel[channel].threshold = rawValue(mesh_ids::chThreshold[channel]);
        params.channel[channel].bias = rawValue(mesh_ids::chBias[channel]);
        params.channel[channel].attack = rawValue(mesh_ids::chAttack[channel]);
        params.channel[channel].release = rawValue(mesh_ids::chRelease[channel]);
        params.channel[channel].outputDb = rawValue(mesh_ids::chOutput[channel]);
        const int timeChoice = std::clamp(rawChoice(mesh_ids::chTime[channel]), 0, 9);
        params.channel[channel].timeConstant = static_cast<mesh_dsp::TimeConstant>(timeChoice + 1);
    }

    params.global.detectorLink = rawValue(mesh_ids::detectorLink) * 0.01f;
    params.global.thdColor = rawValue(mesh_ids::thdColor) * 0.01f;
    const float hpf = rawValue(mesh_ids::sidechainHpf);
    params.global.sidechainHpfHz = (hpf >= mesh_dsp::kSidechainHpfMinHz) ? hpf : 0.0f;
    params.global.sidechainTiltDb = rawValue(mesh_ids::sidechainTilt);
    params.global.mix = rawValue(mesh_ids::mix) * 0.01f;
    params.global.balance = rawValue(mesh_ids::balance) * 0.01f;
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
    params.global.calibrationDbfs = rawValue(mesh_ids::calibration);

    params.config.unitSeed = rawChoice(mesh_ids::unitSeed);
    const int liveChoice = std::clamp(rawChoice(mesh_ids::liveOversampling), 0, 3);
    const int renderChoice = std::clamp(rawChoice(mesh_ids::renderOversampling), 0, 3);
    const auto liveFactor = static_cast<mesh_dsp::OversamplingFactor>(1 << liveChoice);
    const auto renderFactor = (renderChoice == 0)
                                  ? liveFactor
                                  : static_cast<mesh_dsp::OversamplingFactor>(1 << renderChoice);
    params.config.liveOversampling = liveFactor;
    params.config.phaseMode = (rawChoice(mesh_ids::phaseMode) == 0)
                                  ? mesh_dsp::PhaseMode::MinimumPhase
                                  : mesh_dsp::PhaseMode::LinearPhase;
    if (nonRealtime_.load()) {
        params.config.liveOversampling = renderFactor;
    }
    return params;
}

void MeshAudioProcessor::applyEngineParams() {
    if (!prepared_.load()) {
        return;
    }
    activeParams_ = buildEngineParams();
    engine_.setParams(activeParams_);
    activeOversampling_.store(activeParams_.config.liveOversampling);
    activePhase_.store(activeParams_.config.phaseMode);
}

void MeshAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    prepared_.store(false);
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    blockSize_ = std::max(samplesPerBlock, 1);
    nonRealtime_.store(isNonRealtime());
    engine_.prepare(sampleRate_, blockSize_);
    for (int f = 0; f < 4; ++f) {
        const auto factor = static_cast<mesh_dsp::OversamplingFactor>(1 << f);
        cachedLatencies_[static_cast<std::size_t>(f * 2)].store(
            engine_.latencyForConfig(factor, mesh_dsp::PhaseMode::MinimumPhase));
        cachedLatencies_[static_cast<std::size_t>(f * 2 + 1)].store(
            engine_.latencyForConfig(factor, mesh_dsp::PhaseMode::LinearPhase));
    }
    const bool mono = (getMainBusNumOutputChannels() == 1);
    engine_.setMono(mono);
    // Apply initial parameters before installing the gain cell so prepareCell()
    // snaps smoothers (including Sidechain HPF/Tilt) straight to restored state.
    activeParams_ = buildEngineParams();
    engine_.setParams(activeParams_);
    engine_.setGainCell(&cell_);
    engine_.reset();
    activeOversampling_.store(activeParams_.config.liveOversampling);
    activePhase_.store(activeParams_.config.phaseMode);
    paramsDirty_.store(false);
    latencyUpdateNeeded_.store(false);
    meteringActive_ = false;
    audioLevelMatchGeneration_ = levelMatchGeneration_.load();
    gainReductionDb_.store(0.0f);
    inputRmsDb_[0].store(-120.0f);
    inputRmsDb_[1].store(-120.0f);
    outputRmsDb_[0].store(-120.0f);
    outputRmsDb_[1].store(-120.0f);
    channelGrDb_[0].store(0.0f);
    channelGrDb_[1].store(0.0f);
    prepared_.store(true);
    setLatencySamples(engine_.latencySamples());
}

bool MeshAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto& mainIn = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();
    if (mainIn != mainOut) {
        return false;
    }
    if ((mainIn != juce::AudioChannelSet::mono()) && (mainIn != juce::AudioChannelSet::stereo())) {
        return false;
    }
    if (layouts.inputBuses.size() > 1) {
        const auto& sidechain = layouts.inputBuses[1];
        if (!sidechain.isDisabled() && (sidechain != juce::AudioChannelSet::mono()) &&
            (sidechain != juce::AudioChannelSet::stereo())) {
            return false;
        }
    }
    return true;
}

void MeshAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;
    if (!prepared_.load()) {
        return;
    }

    const std::uint32_t requestedGen = levelMatchGeneration_.load();
    if ((requestedGen != audioLevelMatchGeneration_) && levelMatchArmed_.load()) {
        audioLevelMatchGeneration_ = requestedGen;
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

    const float* sidechain[2] = {nullptr, nullptr};
    int sidechainChannels = 0;
    if (auto* sidechainBus = getBus(true, 1); (sidechainBus != nullptr) &&
                                              sidechainBus->isEnabled() &&
                                              (sidechainBus->getNumberOfChannels() > 0)) {
        const int busOffset = getChannelIndexInProcessBlockBuffer(true, 1, 0);
        if ((busOffset >= 0) &&
            (busOffset + sidechainBus->getNumberOfChannels() <= buffer.getNumChannels())) {
            auto side = getBusBuffer(buffer, true, 1);
            sidechainChannels = side.getNumChannels();
            sidechain[0] = side.getReadPointer(0);
            sidechain[1] = (sidechainChannels > 1) ? side.getReadPointer(1) : sidechain[0];
        }
    }

    if (sidechain[0] != nullptr) {
        engine_.processWithSidechain(channels, numChannels, sidechain, sidechainChannels,
                                     numSamples);
    } else {
        engine_.process(channels, numChannels, numSamples);
    }

    const auto& meters = engine_.meters();
    const float gr0 = meters.gainReductionDb[0];
    const float gr1 = (numChannels > 1) ? meters.gainReductionDb[1] : gr0;
    gainReductionDb_.store(std::max(gr0, gr1));
    inputRmsDb_[0].store(meters.inputRmsDb[0]);
    inputRmsDb_[1].store((numChannels > 1) ? meters.inputRmsDb[1] : meters.inputRmsDb[0]);
    outputRmsDb_[0].store(meters.outputRmsDb[0]);
    outputRmsDb_[1].store((numChannels > 1) ? meters.outputRmsDb[1] : meters.outputRmsDb[0]);
    channelGrDb_[0].store(gr0);
    channelGrDb_[1].store(gr1);

    if (meteringActive_) {
        const float inLufs = engine_.inputLufs();
        const float outLufs = engine_.outputLufs();
        inputLufsDb_.store(inLufs);
        outputLufsDb_.store(outLufs);
        if (levelMatchArmed_.load() &&
            (audioLevelMatchGeneration_ == levelMatchGeneration_.load()) &&
            engine_.levelMatchReady()) {
            const bool validSignal = (inLufs >= -70.0f) && (outLufs >= -70.0f);
            levelMatchValid_.store(validSignal, std::memory_order_relaxed);
            levelMatchTrimDb_.store(validSignal ? engine_.levelMatchTrimDb() : 0.0f,
                                    std::memory_order_relaxed);
            levelMatchReadyGen_.store(audioLevelMatchGeneration_, std::memory_order_release);
            meteringActive_ = false;
            engine_.setMetering(false);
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
    activeGesturePrimary_ = parameterID;
    activeGestureCompanion_.clear();
    if (auto* parameter = apvts_.getParameter(parameterID)) {
        parameter->beginChangeGesture();
    }
    if (rawBool(mesh_ids::controlGang)) {
        const auto companion = companionParameterId(parameterID);
        if (companion.isNotEmpty()) {
            if (auto* parameter = apvts_.getParameter(companion)) {
                parameter->beginChangeGesture();
                activeGestureCompanion_ = companion;
            }
        }
    }
}

void MeshAudioProcessor::endParameterGesture(const juce::String& parameterID) {
    if (auto* parameter = apvts_.getParameter(parameterID)) {
        parameter->endChangeGesture();
    }
    if ((parameterID == activeGesturePrimary_) && activeGestureCompanion_.isNotEmpty()) {
        if (auto* parameter = apvts_.getParameter(activeGestureCompanion_)) {
            parameter->endChangeGesture();
        }
    }
    if (parameterID == activeGesturePrimary_) {
        activeGesturePrimary_.clear();
        activeGestureCompanion_.clear();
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
    latencyUpdateNeeded_.store(true);
}

void MeshAudioProcessor::timerCallback() {
    pollMessageThreadUpdates();
}

void MeshAudioProcessor::pollMessageThreadUpdates() {
    if (levelMatchArmed_.load()) {
        const std::uint32_t currentGen = levelMatchGeneration_.load();
        if (levelMatchReadyGen_.load(std::memory_order_acquire) == currentGen) {
            const bool valid = levelMatchValid_.load(std::memory_order_relaxed);
            const float trim = levelMatchTrimDb_.load(std::memory_order_relaxed);
            levelMatchArmed_.store(false);
            levelMatchDisarmPending_.store(true);
            if (valid) {
                applyLevelMatchTrim(trim);
            }
        }
    }
    if (latencyUpdateNeeded_.exchange(false)) {
        updateLatency();
    }
}

void MeshAudioProcessor::triggerLevelMatch() {
    levelMatchValid_.store(false, std::memory_order_relaxed);
    levelMatchTrimDb_.store(0.0f, std::memory_order_relaxed);
    levelMatchDisarmPending_.store(false);
    levelMatchGeneration_.fetch_add(1u);
    levelMatchArmed_.store(true);
}

void MeshAudioProcessor::cancelLevelMatch() {
    levelMatchArmed_.store(false);
    levelMatchGeneration_.fetch_add(1u);
    levelMatchValid_.store(false, std::memory_order_relaxed);
    levelMatchDisarmPending_.store(true);
}

void MeshAudioProcessor::applyLevelMatchTrim(float trimDb) {
    if (!std::isfinite(trimDb)) {
        return;
    }
    levelMatchApplyCount_.fetch_add(1);
    if (std::abs(trimDb) <= 0.01f) {
        return;
    }
    undoManager_.beginNewTransaction();
    for (int channel = 0; channel < 2; ++channel) {
        if (auto* parameter = apvts_.getParameter(mesh_ids::chOutput[channel])) {
            const float current = rawValue(mesh_ids::chOutput[channel]);
            const float target =
                std::clamp(current + trimDb, mesh_dsp::kOutputMinDb, mesh_dsp::kOutputMaxDb);
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->convertTo0to1(target));
            parameter->endChangeGesture();
        }
    }
    paramsDirty_.store(true);
}

void MeshAudioProcessor::updateLatency() {
    if (!prepared_.load()) {
        return;
    }
    const int latency = expectedLatencySamples();
    if (latency != getLatencySamples()) {
        setLatencySamples(latency);
    }
}

int MeshAudioProcessor::expectedLatencySamples() const noexcept {
    const auto params = buildEngineParams();
    const int idx = latencyConfigIndex(params.config.liveOversampling, params.config.phaseMode);
    return cachedLatencies_[static_cast<std::size_t>(idx)].load();
}

void MeshAudioProcessor::parameterChanged(const juce::String& parameterID, float) {
    paramsDirty_.store(true);
    if ((parameterID == mesh_ids::liveOversampling) ||
        (parameterID == mesh_ids::renderOversampling) || (parameterID == mesh_ids::phaseMode)) {
        latencyUpdateNeeded_.store(true);
    }
}

void MeshAudioProcessor::valueTreePropertyChanged(juce::ValueTree&, const juce::Identifier&) {
    paramsDirty_.store(true);
}

void MeshAudioProcessor::valueTreeRedirected(juce::ValueTree&) {
    paramsDirty_.store(true);
    latencyUpdateNeeded_.store(true);
}

juce::ValueTree MeshAudioProcessor::cleanParameterState(const juce::ValueTree& source) const {
    auto copy = source.createCopy();
    copy.removeProperty("stateVersion", nullptr);
    copy.removeProperty("slotA", nullptr);
    copy.removeProperty("slotB", nullptr);
    copy.removeProperty("activeSlotB", nullptr);
    return copy;
}

void MeshAudioProcessor::sanitizeStateTree(juce::ValueTree& tree) const {
    for (int i = 0; i < tree.getNumChildren(); ++i) {
        auto child = tree.getChild(i);
        const auto id = child.getProperty("id").toString();
        auto* param = dynamic_cast<juce::RangedAudioParameter*>(apvts_.getParameter(id));
        if (param == nullptr) {
            continue;
        }
        const float defVal = param->convertFrom0to1(param->getDefaultValue());
        if (!child.hasProperty("value")) {
            child.setProperty("value", defVal, nullptr);
            continue;
        }
        const auto text = child.getProperty("value").toString().trim();
        const std::string utf8 = text.toStdString();
        char* endPtr = nullptr;
        const double parsed = std::strtod(utf8.c_str(), &endPtr);
        const bool consumedAll =
            !utf8.empty() && (endPtr == (utf8.c_str() + utf8.size())) && std::isfinite(parsed);
        if (!consumedAll) {
            child.setProperty("value", defVal, nullptr);
        } else {
            const auto range = param->getNormalisableRange();
            const float clamped = std::clamp(static_cast<float>(parsed), range.start, range.end);
            child.setProperty("value", clamped, nullptr);
        }
    }
}

juce::ValueTree MeshAudioProcessor::currentStateTree() {
    auto state = cleanParameterState(apvts_.copyState());
    auto cleanA = cleanParameterState(slotA_);
    auto cleanB = cleanParameterState(slotB_);
    state.setProperty("stateVersion", mesh_ids::kStateVersion, nullptr);
    state.setProperty("slotA", cleanA.toXmlString(), nullptr);
    state.setProperty("slotB", cleanB.toXmlString(), nullptr);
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
    if ((data == nullptr) || (sizeInBytes <= 0) || (sizeInBytes > kMaxStateBytes)) {
        resetToDefaults();
        return;
    }
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (xml == nullptr) {
        resetToDefaults();
        return;
    }
    auto state = juce::ValueTree::fromXml(*xml);
    const juce::String versionStr = state.getProperty("stateVersion").toString().trim();
    if (!state.isValid() || !state.hasType(apvts_.state.getType()) ||
        (versionStr != juce::String(mesh_ids::kStateVersion))) {
        resetToDefaults();
        return;
    }

    const juce::String slotA = state.getProperty("slotA").toString();
    const juce::String slotB = state.getProperty("slotB").toString();
    const bool savedSlotB = state.getProperty("activeSlotB").toString().trim() == "1" ||
                            state.getProperty("activeSlotB").toString().equalsIgnoreCase("true");

    auto cleanState = cleanParameterState(state);
    sanitizeStateTree(cleanState);
    apvts_.replaceState(cleanState);

    auto parseSlot = [&](const juce::String& xmlText, const juce::ValueTree& fallback) {
        if (xmlText.isEmpty() || (xmlText.length() > kMaxStateBytes)) {
            return fallback.createCopy();
        }
        auto parsed = juce::ValueTree::fromXml(xmlText);
        if (!parsed.isValid() || !parsed.hasType(apvts_.state.getType())) {
            return fallback.createCopy();
        }
        auto cleaned = cleanParameterState(parsed);
        sanitizeStateTree(cleaned);
        return cleaned;
    };

    const auto currentClean = cleanParameterState(apvts_.copyState());
    slotA_ = parseSlot(slotA, currentClean);
    slotB_ = parseSlot(slotB, slotA_);
    activeSlotB_ = savedSlotB;
    paramsDirty_.store(true);
    latencyUpdateNeeded_.store(true);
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
    slotA_ = cleanParameterState(apvts_.copyState());
    slotB_ = slotA_.createCopy();
    activeSlotB_ = false;
    paramsDirty_.store(true);
    latencyUpdateNeeded_.store(true);
}

void MeshAudioProcessor::initialiseSlots() {
    slotA_ = cleanParameterState(apvts_.copyState());
    slotB_ = slotA_.createCopy();
    activeSlotB_ = false;
}

void MeshAudioProcessor::copyAtoB() {
    auto current = cleanParameterState(apvts_.copyState());
    if (!activeSlotB_) {
        slotB_ = current;
    } else {
        slotA_ = current;
    }
}

void MeshAudioProcessor::toggleAB() {
    auto current = cleanParameterState(apvts_.copyState());
    if (!activeSlotB_) {
        slotA_ = current;
        apvts_.replaceState(cleanParameterState(slotB_));
        activeSlotB_ = true;
    } else {
        slotB_ = current;
        apvts_.replaceState(cleanParameterState(slotA_));
        activeSlotB_ = false;
    }
    paramsDirty_.store(true);
    latencyUpdateNeeded_.store(true);
}

bool MeshAudioProcessor::loadPresetState(const juce::ValueTree& preset) {
    if (!preset.isValid() || !preset.hasType(apvts_.state.getType())) {
        return false;
    }
    const bool calibrationLocked = rawBool(mesh_ids::calibrationLock);
    const bool seedLocked = rawBool(mesh_ids::seedLock);

    // Flush any pending parameter changes into apvts_.state before opening a new
    // transaction so prior values are captured cleanly in the undo stack.
    (void)apvts_.copyState();
    undoManager_.beginNewTransaction("Load Preset");

    auto cleanPreset = cleanParameterState(preset);
    sanitizeStateTree(cleanPreset);

    // Preserve session-level quality, monitoring, and lock-protected settings
    // across tone preset loads without touching their host values.
    const auto isPreserved = [&](const juce::String& id) {
        return (id == mesh_ids::calibrationLock) || (id == mesh_ids::seedLock) ||
               (id == mesh_ids::liveOversampling) || (id == mesh_ids::renderOversampling) ||
               (id == mesh_ids::phaseMode) || (id == mesh_ids::bypass) || (id == mesh_ids::delta) ||
               (calibrationLocked && (id == mesh_ids::calibration)) ||
               (seedLocked && (id == mesh_ids::unitSeed));
    };

    for (auto* baseParam : getParameters()) {
        auto* param = dynamic_cast<juce::RangedAudioParameter*>(baseParam);
        if ((param == nullptr) || isPreserved(param->paramID)) {
            continue;
        }
        float target = param->convertFrom0to1(param->getDefaultValue());
        const auto child = cleanPreset.getChildWithProperty("id", param->paramID);
        if (child.isValid() && child.hasProperty("value")) {
            target = static_cast<float>(child.getProperty("value"));
        }
        const float normTarget = param->convertTo0to1(target);
        if (std::abs(param->getValue() - normTarget) <= 1.0e-6f) {
            continue;
        }
        param->beginChangeGesture();
        param->setValueNotifyingHost(normTarget);
        param->endChangeGesture();
    }
    // Commit all updated parameter values into the ValueTree inside this transaction.
    (void)apvts_.copyState();
    paramsDirty_.store(true);
    latencyUpdateNeeded_.store(true);
    return true;
}

juce::String MeshAudioProcessor::companionParameterId(const juce::String& parameterID) {
    static constexpr const char* const(*kPairs[])[2] = {
        &mesh_ids::chInput,   &mesh_ids::chThreshold, &mesh_ids::chBias, &mesh_ids::chAttack,
        &mesh_ids::chRelease, &mesh_ids::chOutput,    &mesh_ids::chTime,
    };
    for (const auto* pair : kPairs) {
        if (parameterID == (*pair)[0]) {
            return (*pair)[1];
        }
        if (parameterID == (*pair)[1]) {
            return (*pair)[0];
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
