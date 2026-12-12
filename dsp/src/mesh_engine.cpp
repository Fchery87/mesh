#include "mesh_dsp/mesh_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "mesh_dsp/ftz.h"
#include "mesh_dsp/sanitize.h"
#include "mesh_dsp/var_mu_cell.h"

namespace mesh_dsp {
namespace {
constexpr int kMaxChannels = 2;
constexpr double kPi = 3.14159265358979323846;

[[nodiscard]] float finiteOr(float value, float fallback) noexcept {
    return std::isfinite(value) ? value : fallback;
}

float raisedCosine(double progress) noexcept {
    const double clamped = std::clamp(progress, 0.0, 1.0);
    return static_cast<float>(0.5 - (0.5 * std::cos(kPi * clamped)));
}

float bufferRmsDb(const float* samples, int numSamples) noexcept {
    if ((samples == nullptr) || (numSamples <= 0)) {
        return -120.0f;
    }
    double sumSquares = 0.0;
    for (int i = 0; i < numSamples; ++i) {
        const double v = static_cast<double>(samples[i]);
        sumSquares += v * v;
    }
    const double rms = std::sqrt(sumSquares / static_cast<double>(numSamples));
    return static_cast<float>(20.0 * std::log10(std::max(rms, 1.0e-6)));
}

EngineParams sanitizedParams(const EngineParams& raw) noexcept {
    EngineParams out = raw;
    for (ChannelParams& ch : out.channel) {
        ch.inputDb = std::clamp(finiteOr(ch.inputDb, 0.0f), kInputMinDb, kInputMaxDb);
        ch.outputDb = std::clamp(finiteOr(ch.outputDb, 0.0f), kOutputMinDb, kOutputMaxDb);
        ch.threshold = std::clamp(finiteOr(ch.threshold, 0.0f), kThresholdMin, kThresholdMax);
        ch.bias = std::clamp(finiteOr(ch.bias, 5.0f), kBiasMin, kBiasMax);
        ch.attack = std::clamp(finiteOr(ch.attack, 0.5f), 0.0f, 1.0f);
        ch.release = std::clamp(finiteOr(ch.release, 0.5f), 0.0f, 1.0f);
    }
    out.global.detectorLink = std::clamp(finiteOr(out.global.detectorLink, 1.0f), 0.0f, 1.0f);
    out.global.thdColor = std::clamp(finiteOr(out.global.thdColor, 1.0f), 0.0f, 2.0f);
    out.global.sidechainHpfHz =
        std::clamp(finiteOr(out.global.sidechainHpfHz, 0.0f), 0.0f, kSidechainHpfMaxHz);
    out.global.sidechainTiltDb = std::clamp(finiteOr(out.global.sidechainTiltDb, 0.0f),
                                            -kSidechainTiltMaxDb, kSidechainTiltMaxDb);
    out.global.mix = std::clamp(finiteOr(out.global.mix, 1.0f), 0.0f, 1.0f);
    out.global.balance = std::clamp(finiteOr(out.global.balance, 0.0f), -1.0f, 1.0f);
    out.global.calibrationDbfs = std::clamp(finiteOr(out.global.calibrationDbfs, -18.0f),
                                            kCalibrationMinDbfs, kCalibrationMaxDbfs);
    out.config.unitSeed = std::clamp(out.config.unitSeed, 0, kUnitSeedMax);
    return out;
}

float computeStaticAutoGainDb(const EngineParams& params, bool mono) noexcept {
    if (!params.global.autoGain) {
        return 0.0f;
    }
    // Nominal -18 dBFS RMS pink/program audio has ~9 dB effective peak-follower
    // crest factor (-9 dBFS peak at Calibration = -18 dBFS).
    constexpr float kNominalProgramPeakDbfs = -9.0f;
    const float gr0 = VarMuCell::staticGainReductionDb(
        kNominalProgramPeakDbfs + params.channel[0].inputDb, params.channel[0].threshold,
        params.channel[0].bias, params.global.calibrationDbfs, params.global.tap);
    if (mono) {
        return std::clamp(gr0, 0.0f, 18.0f);
    }
    const float gr1 = VarMuCell::staticGainReductionDb(
        kNominalProgramPeakDbfs + params.channel[1].inputDb, params.channel[1].threshold,
        params.channel[1].bias, params.global.calibrationDbfs, params.global.tap);
    return std::clamp(0.5f * (gr0 + gr1), 0.0f, 18.0f);
}

} // namespace

int MeshEngine::configIndex(OversamplingFactor factor, PhaseMode phase) noexcept {
    int factorIndex = 0;
    switch (factor) {
    case OversamplingFactor::Off:
        factorIndex = 0;
        break;
    case OversamplingFactor::X2:
        factorIndex = 1;
        break;
    case OversamplingFactor::X4:
        factorIndex = 2;
        break;
    case OversamplingFactor::X8:
        factorIndex = 3;
        break;
    }
    return (factorIndex * 2) + ((phase == PhaseMode::LinearPhase) ? 1 : 0);
}

int MeshEngine::factorForConfig(int config) noexcept {
    return 1 << (config / 2);
}

void MeshEngine::prepareCell() noexcept {
    if (gainCell_ == nullptr) {
        return;
    }
    const int factor = factorForConfig(activeConfig_);
    gainCell_->prepare(sampleRate_ * static_cast<double>(factor), maxBlockSize_ * factor);
    gainCell_->setParams(params_);
    gainCell_->reset();
}

void MeshEngine::prepareChain() noexcept {
    const int factor = factorForConfig(activeConfig_);
    const double runRate = sampleRate_ * static_cast<double>(factor);
    inputTransformer_.prepare(runRate, 2.0f, 0.6f);
    outputStage_.prepare(runRate);
    outputStage_.setAdaa(params_.config.outputAdaa);
    outputTransformer_.prepare(runRate, 2.0f, 0.9f);
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        inputGain_[ch].prepare(runRate, 0.005);
        inputGain_[ch].reset(std::pow(10.0f, params_.channel[ch].inputDb / 20.0f));
        outputGain_[ch].prepare(runRate, 0.005);
        outputGain_[ch].reset(std::pow(10.0f, params_.channel[ch].outputDb / 20.0f));
    }
    mixGain_.prepare(runRate, 0.005);
    mixGain_.reset(std::clamp(params_.global.mix, 0.0f, 1.0f));
    autoGainDb_ = computeStaticAutoGainDb(params_, mono_);
    autoGainSmooth_.prepare(runRate, 0.010);
    autoGainSmooth_.reset(std::pow(10.0f, autoGainDb_ / 20.0f));
    toneColorSmooth_.prepare(runRate, 0.005);
    toneColorSmooth_.reset(params_.global.toneChain ? params_.global.thdColor : 0.0f);
    chainActive_ = params_.global.toneChain && (params_.global.thdColor > 0.0f);
    if (!chainActive_) {
        inputTransformer_.reset();
        outputStage_.reset();
        outputTransformer_.reset();
    }
}

void MeshEngine::prepare(double sampleRate, int maxBlockSize) {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = std::max(maxBlockSize, 1);
    const int blockCapacity = maxBlockSize_;
    const int maxOsBlock = blockCapacity * 8;

    for (int ch = 0; ch < kMaxChannels; ++ch) {
        sidechainInScratch_[ch].assign(static_cast<std::size_t>(blockCapacity), 0.0f);
        dryOs_[ch].assign(static_cast<std::size_t>(maxOsBlock), 0.0f);
        sidechainOs_[ch].assign(static_cast<std::size_t>(maxOsBlock), 0.0f);
        listenOs_[ch].assign(static_cast<std::size_t>(maxOsBlock), 0.0f);
        bypassOut_[ch].assign(static_cast<std::size_t>(blockCapacity), 0.0f);
        bypassDelay_[ch].assign(static_cast<std::size_t>(kBypassCapacity), 0.0f);
    }
    monoInScratch_.assign(static_cast<std::size_t>(blockCapacity), 0.0f);
    monoOutScratch_.assign(static_cast<std::size_t>(blockCapacity), 0.0f);
    inputMeter_.prepare(sampleRate_);
    outputMeter_.prepare(sampleRate_);

    // Build every factor/phase combination up front. process() only reads from
    // these tables, so switching configurations never allocates on the audio
    // thread.
    for (int factorIndex = 0; factorIndex < 4; ++factorIndex) {
        const auto factor = static_cast<OversamplingFactor>(1 << factorIndex);
        for (int phaseIndex = 0; phaseIndex < 2; ++phaseIndex) {
            const auto phase = (phaseIndex == 0) ? PhaseMode::MinimumPhase : PhaseMode::LinearPhase;
            oversamplers_[(factorIndex * 2) + phaseIndex].prepare(sampleRate_, blockCapacity,
                                                                  factor, phase);
            sidechainOversamplers_[(factorIndex * 2) + phaseIndex].prepare(
                sampleRate_, blockCapacity, factor, phase);
        }
    }

    activeConfig_ = configIndex(params_.config.liveOversampling, params_.config.phaseMode);
    latency_ = oversamplers_[activeConfig_].latencySamples();
    bypassWrite_ = 0;
    crossfadeRemaining_ = 0;
    crossfadeLength_ = 0;
    lastOutput_[0] = 0.0f;
    lastOutput_[1] = 0.0f;
    hasProcessed_ = false;
    meters_ = {};
    prepared_ = true;

    prepareCell();
    prepareChain();
}

void MeshEngine::reset() noexcept {
    if (gainCell_ != nullptr) {
        gainCell_->reset();
    }
    inputTransformer_.reset();
    outputStage_.reset();
    outputTransformer_.reset();
    for (Oversampler& oversampler : oversamplers_) {
        oversampler.reset();
    }
    for (Oversampler& oversampler : sidechainOversamplers_) {
        oversampler.reset();
    }
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        std::fill(bypassOut_[ch].begin(), bypassOut_[ch].end(), 0.0f);
        std::fill(bypassDelay_[ch].begin(), bypassDelay_[ch].end(), 0.0f);
    }
    bypassWrite_ = 0;
    crossfadeRemaining_ = 0;
    crossfadeLength_ = 0;
    lastOutput_[0] = 0.0f;
    lastOutput_[1] = 0.0f;
    hasProcessed_ = false;
    autoGainDb_ = computeStaticAutoGainDb(params_, mono_);
    autoGainSmooth_.reset(std::pow(10.0f, autoGainDb_ / 20.0f));
    toneColorSmooth_.reset(params_.global.toneChain ? params_.global.thdColor : 0.0f);
    meters_ = {};
    inputMeter_.reset();
    outputMeter_.reset();
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        inputGain_[ch].reset(std::pow(10.0f, params_.channel[ch].inputDb / 20.0f));
        outputGain_[ch].reset(std::pow(10.0f, params_.channel[ch].outputDb / 20.0f));
    }
    mixGain_.reset(std::clamp(params_.global.mix, 0.0f, 1.0f));
}

void MeshEngine::setGainCell(IGainCell* gainCell) noexcept {
    gainCell_ = gainCell;
    if ((gainCell_ != nullptr) && prepared_) {
        prepareCell();
    }
}

void MeshEngine::setMono(bool mono) noexcept {
    mono_ = mono;
    autoGainDb_ = computeStaticAutoGainDb(params_, mono_);
    autoGainSmooth_.setTarget(std::pow(10.0f, autoGainDb_ / 20.0f));
}

void MeshEngine::setMetering(bool enabled) noexcept {
    metering_ = enabled;
    if (enabled) {
        inputMeter_.reset();
        outputMeter_.reset();
    }
}

void MeshEngine::resetLevelMatch() noexcept {
    inputMeter_.reset();
    outputMeter_.reset();
}

bool MeshEngine::levelMatchReady() const noexcept {
    if (!metering_ || !inputMeter_.valid() || !outputMeter_.valid()) {
        return false;
    }
    const auto windowSamples = static_cast<int>(std::lround(kLevelMatchSeconds * sampleRate_));
    return inputMeter_.samplesProcessed() >= windowSamples;
}

float MeshEngine::inputLufs() const noexcept {
    return inputMeter_.lufs();
}

float MeshEngine::outputLufs() const noexcept {
    return outputMeter_.lufs();
}

float MeshEngine::levelMatchTrimDb() const noexcept {
    if (!metering_ || !inputMeter_.valid() || !outputMeter_.valid()) {
        return 0.0f;
    }
    const float input = inputMeter_.lufs();
    const float output = outputMeter_.lufs();
    if ((input < -70.0f) || (output < -70.0f)) {
        return 0.0f;
    }
    return input - output;
}

void MeshEngine::setParams(const EngineParams& rawParams) noexcept {
    const EngineParams params = sanitizedParams(rawParams);
    const int newConfig = configIndex(params.config.liveOversampling, params.config.phaseMode);
    const bool configChanged = (newConfig != activeConfig_);
    const bool modeChanged = (params.global.topology != params_.global.topology) ||
                             (params.global.source != params_.global.source) ||
                             (params.global.sidechainListen != params_.global.sidechainListen) ||
                             (params.global.delta != params_.global.delta) ||
                             (params.global.trueBypass != params_.global.trueBypass);
    params_ = params;

    autoGainDb_ = computeStaticAutoGainDb(params_, mono_);
    const float autoGainTarget = std::pow(10.0f, autoGainDb_ / 20.0f);
    const float toneTarget = params_.global.toneChain ? params_.global.thdColor : 0.0f;
    const float inTarget0 = std::pow(10.0f, params_.channel[0].inputDb / 20.0f);
    const float inTarget1 = std::pow(10.0f, params_.channel[1].inputDb / 20.0f);
    const float outTarget0 = std::pow(10.0f, params_.channel[0].outputDb / 20.0f);
    const float outTarget1 = std::pow(10.0f, params_.channel[1].outputDb / 20.0f);
    if (!hasProcessed_) {
        autoGainSmooth_.reset(autoGainTarget);
        toneColorSmooth_.reset(toneTarget);
        inputGain_[0].reset(inTarget0);
        inputGain_[1].reset(inTarget1);
        outputGain_[0].reset(outTarget0);
        outputGain_[1].reset(outTarget1);
        mixGain_.reset(params_.global.mix);
    } else {
        autoGainSmooth_.setTarget(autoGainTarget);
        toneColorSmooth_.setTarget(toneTarget);
        inputGain_[0].setTarget(inTarget0);
        inputGain_[1].setTarget(inTarget1);
        outputGain_[0].setTarget(outTarget0);
        outputGain_[1].setTarget(outTarget1);
        mixGain_.setTarget(params_.global.mix);
    }

    if (prepared_ && configChanged) {
        activeConfig_ = newConfig;
        latency_ = oversamplers_[activeConfig_].latencySamples();
        oversamplers_[activeConfig_].reset();
        sidechainOversamplers_[activeConfig_].reset();
        prepareCell();
        prepareChain();
        if (hasProcessed_) {
            crossfadeLength_ =
                std::max(1, static_cast<int>(std::lround(kCrossfadeSeconds * sampleRate_)));
            crossfadeRemaining_ = crossfadeLength_;
        }
    } else {
        if (gainCell_ != nullptr) {
            gainCell_->setParams(params_);
        }
        outputStage_.setAdaa(params_.config.outputAdaa);
        const bool colorActive =
            params_.global.toneChain &&
            ((params_.global.thdColor > 0.0f) || (toneColorSmooth_.current() > 1.0e-4f));
        if (colorActive != chainActive_) {
            chainActive_ = colorActive;
            if (!chainActive_) {
                inputTransformer_.reset();
                outputStage_.reset();
                outputTransformer_.reset();
            }
        }
        if (prepared_ && modeChanged && hasProcessed_) {
            crossfadeLength_ =
                std::max(1, static_cast<int>(std::lround(kCrossfadeSeconds * sampleRate_)));
            crossfadeRemaining_ = crossfadeLength_;
        }
    }
}

bool MeshEngine::isAtRest() const noexcept {
    if (!prepared_) {
        return true;
    }
    if ((gainCell_ != nullptr) && !gainCell_->isAtRest()) {
        return false;
    }
    if (chainActive_ && (!inputTransformer_.isAtRest() || !outputStage_.isAtRest() ||
                         !outputTransformer_.isAtRest())) {
        return false;
    }
    if (autoGainSmooth_.isSmoothing()) {
        return false;
    }
    return oversamplers_[activeConfig_].isAtRest() &&
           sidechainOversamplers_[activeConfig_].isAtRest();
}

void MeshEngine::advanceBypass(const float* const* channels, int activeChannels, int offset,
                               int numSamples) noexcept {
    const int readIndexOffset = kBypassCapacity - latency_;
    for (int i = 0; i < numSamples; ++i) {
        const int readIndex = (bypassWrite_ + readIndexOffset) & (kBypassCapacity - 1);
        for (int ch = 0; ch < activeChannels; ++ch) {
            const float input = channels[ch][offset + i];
            bypassOut_[ch][static_cast<std::size_t>(i)] =
                (latency_ == 0) ? input : bypassDelay_[ch][static_cast<std::size_t>(readIndex)];
            bypassDelay_[ch][static_cast<std::size_t>(bypassWrite_)] = input;
        }
        bypassWrite_ = (bypassWrite_ + 1) & (kBypassCapacity - 1);
    }
}

void MeshEngine::processWet(float* const* channels, int activeChannels, int offset, int numSamples,
                            const float* const* externalSidechain, int externalChannels) noexcept {
    float* audio[kMaxChannels] = {channels[0] + offset, nullptr};
    if (activeChannels >= 2) {
        audio[1] = channels[1] + offset;
    } else {
        // Mono is presented to the stereo-pair cell as dual-mono.
        std::memcpy(monoInScratch_.data(), channels[0] + offset,
                    sizeof(float) * static_cast<std::size_t>(numSamples));
        audio[1] = monoInScratch_.data();
    }

    const float* inputPointers[kMaxChannels] = {audio[0], audio[1]};
    float* const* os =
        oversamplers_[activeConfig_].upsample(inputPointers, kMaxChannels, numSamples);
    const int factor = factorForConfig(activeConfig_);
    const int osSamples = numSamples * factor;

    const bool listen = params_.global.sidechainListen;
    const float mixTarget = std::clamp(params_.global.mix, 0.0f, 1.0f);
    mixGain_.setTarget(mixTarget);
    if (!listen &&
        (params_.global.delta || (mixTarget < 1.0f) || (mixGain_.current() < 1.0f - 1.0e-4f))) {
        // dry_os is tapped immediately after the input upsampler (pre-Input gain),
        // so Delta and parallel Mix blend against unprocessed dry audio (ADR 0003).
        for (int ch = 0; ch < kMaxChannels; ++ch) {
            std::memcpy(dryOs_[ch].data(), os[ch],
                        sizeof(float) * static_cast<std::size_t>(osSamples));
        }
    }

    // Apply Input trim to the wet path (in the oversampled domain so dry_os stays
    // at unity and Mix -> 0% converges seamlessly to bypassOut_). Skip the loop
    // in the common static 0 dB Input case.
    const bool inputSmoothing = inputGain_[0].isSmoothing() || inputGain_[1].isSmoothing();
    if (inputSmoothing) {
        for (int i = 0; i < osSamples; ++i) {
            const float g0 = inputGain_[0].next();
            const float g1 = inputGain_[1].next();
            os[0][i] *= g0;
            os[1][i] *= (activeChannels >= 2) ? g1 : g0;
        }
    } else if ((std::fabs(inputGain_[0].target() - 1.0f) > 1.0e-5f) ||
               (std::fabs(inputGain_[1].target() - 1.0f) > 1.0e-5f)) {
        const float g0 = inputGain_[0].target();
        const float g1 = (activeChannels >= 2) ? inputGain_[1].target() : g0;
        for (int i = 0; i < osSamples; ++i) {
            os[0][i] *= g0;
            os[1][i] *= g1;
        }
    }

    const bool mono = mono_ || (activeChannels < 2);
    const bool midSide = (!mono) && (params_.global.topology == StereoTopology::MidSide);
    constexpr float kMidSideScale = 0.7071067811865476f;
    if (midSide) {
        for (int i = 0; i < osSamples; ++i) {
            const float left = os[0][i];
            const float right = os[1][i];
            os[0][i] = (left + right) * kMidSideScale;
            os[1][i] = (left - right) * kMidSideScale;
        }
    }

    // The cell's detector source. Internal Feedback uses the cell output; the
    // engine supplies a buffer for Internal Feed-Forward and External.
    const bool useSidechain = (params_.global.source == SidechainSource::External) ||
                              (params_.global.tap == SidechainTap::FeedForward);
    const float* sidechainPointers[kMaxChannels] = {nullptr, nullptr};
    if (useSidechain) {
        if (params_.global.source == SidechainSource::External) {
            if ((externalSidechain != nullptr) && (externalSidechain[0] != nullptr)) {
                const float* rawExt0 = externalSidechain[0] + offset;
                const float* rawExt1 =
                    ((externalChannels >= 2) && (externalSidechain[1] != nullptr))
                        ? (externalSidechain[1] + offset)
                        : rawExt0;
                // Sanitize external sidechain BEFORE upsampling so a NaN/Inf sample
                // cannot poison the minimum-phase IIR oversampler biquad state.
                std::memcpy(sidechainInScratch_[0].data(), rawExt0,
                            sizeof(float) * static_cast<std::size_t>(numSamples));
                std::memcpy(sidechainInScratch_[1].data(), rawExt1,
                            sizeof(float) * static_cast<std::size_t>(numSamples));
                sanitizeBuffer(sidechainInScratch_[0].data(), numSamples);
                sanitizeBuffer(sidechainInScratch_[1].data(), numSamples);
                const float* external[2] = {sidechainInScratch_[0].data(),
                                            sidechainInScratch_[1].data()};
                float* const* externalOs = sidechainOversamplers_[activeConfig_].upsample(
                    external, kMaxChannels, numSamples);
                for (int ch = 0; ch < kMaxChannels; ++ch) {
                    sanitizeBuffer(externalOs[ch], osSamples);
                }
                if (midSide) {
                    for (int i = 0; i < osSamples; ++i) {
                        sidechainOs_[0][static_cast<std::size_t>(i)] =
                            (externalOs[0][i] + externalOs[1][i]) * kMidSideScale;
                        sidechainOs_[1][static_cast<std::size_t>(i)] =
                            (externalOs[0][i] - externalOs[1][i]) * kMidSideScale;
                    }
                } else {
                    for (int i = 0; i < osSamples; ++i) {
                        sidechainOs_[0][static_cast<std::size_t>(i)] = externalOs[0][i];
                        sidechainOs_[1][static_cast<std::size_t>(i)] = externalOs[1][i];
                    }
                }
            } else {
                // Disconnected external bus: a silent key must produce 0 dB GR.
                for (int ch = 0; ch < kMaxChannels; ++ch) {
                    std::fill_n(sidechainOs_[ch].begin(), osSamples, 0.0f);
                }
            }
        } else {
            // Internal feed-forward senses the post-matrix cell input.
            for (int ch = 0; ch < kMaxChannels; ++ch) {
                std::memcpy(sidechainOs_[ch].data(), os[ch],
                            sizeof(float) * static_cast<std::size_t>(osSamples));
            }
        }
        sidechainPointers[0] = sidechainOs_[0].data();
        sidechainPointers[1] = sidechainOs_[1].data();
    }

    // Advance smoothed tone color over the block; process tone chain whenever
    // active or ramping down to 0 so Color automation stays zipper-free.
    float blockColor = toneColorSmooth_.current();
    if (toneColorSmooth_.isSmoothing()) {
        for (int i = 0; i < osSamples; ++i) {
            blockColor = toneColorSmooth_.next();
        }
    }
    const bool runTone = params_.global.toneChain && (blockColor > 1.0e-4f);
    if (!runTone && chainActive_) {
        chainActive_ = false;
        inputTransformer_.reset();
        outputStage_.reset();
        outputTransformer_.reset();
    } else if (runTone) {
        chainActive_ = true;
        inputTransformer_.process(os[0], os[1], osSamples, blockColor);
    }

    float gr0 = 0.0f;
    float gr1 = 0.0f;
    if (gainCell_ != nullptr) {
        GainCellBlock block{};
        block.numSamples = osSamples;
        block.detectorLink = params_.global.detectorLink;
        block.mono = mono;
        block.audio[0] = os[0];
        block.audio[1] = os[1];
        block.sidechain[0] = sidechainPointers[0];
        block.sidechain[1] = sidechainPointers[1];
        block.listen[0] = listen ? listenOs_[0].data() : nullptr;
        block.listen[1] = listen ? listenOs_[1].data() : nullptr;
        gainCell_->process(block);
        gr0 = block.gainReductionDb[0];
        gr1 = mono ? gr0 : block.gainReductionDb[1];
    }
    meters_.gainReductionDb[0] = listen ? 0.0f : gr0;
    meters_.gainReductionDb[1] = listen ? 0.0f : gr1;

    if (listen) {
        // Monitor the conditioned key with no output stage and no further GR.
        for (int ch = 0; ch < kMaxChannels; ++ch) {
            std::memcpy(os[ch], listenOs_[ch].data(),
                        sizeof(float) * static_cast<std::size_t>(osSamples));
        }
        if (midSide) {
            for (int i = 0; i < osSamples; ++i) {
                const float mid = os[0][i];
                const float side = os[1][i];
                os[0][i] = (mid + side) * kMidSideScale;
                os[1][i] = (mid - side) * kMidSideScale;
            }
        }
    } else {
        if (runTone) {
            outputStage_.process(os[0], os[1], osSamples, blockColor);
            outputTransformer_.process(os[0], os[1], osSamples, blockColor);
        }
        if (midSide) {
            for (int i = 0; i < osSamples; ++i) {
                const float mid = os[0][i];
                const float side = os[1][i];
                os[0][i] = (mid + side) * kMidSideScale;
                os[1][i] = (mid - side) * kMidSideScale;
            }
        }

        // Static analytical Auto Gain (smoothed only on parameter changes; zero
        // live RMS pumping) plus per-channel Output gain applied to the wet path.
        const bool outSmoothing = outputGain_[0].isSmoothing() || outputGain_[1].isSmoothing() ||
                                  autoGainSmooth_.isSmoothing();
        if (outSmoothing) {
            for (int i = 0; i < osSamples; ++i) {
                const float autoLinear = autoGainSmooth_.next();
                const float out0 = outputGain_[0].next() * autoLinear;
                const float out1 = outputGain_[1].next() * autoLinear;
                os[0][i] *= out0;
                os[1][i] *= (activeChannels >= 2) ? out1 : out0;
            }
        } else {
            const float out0 = outputGain_[0].target() * autoGainSmooth_.target();
            const float out1 =
                (activeChannels >= 2) ? (outputGain_[1].target() * autoGainSmooth_.target()) : out0;
            if ((std::fabs(out0 - 1.0f) > 1.0e-5f) || (std::fabs(out1 - 1.0f) > 1.0e-5f)) {
                for (int i = 0; i < osSamples; ++i) {
                    os[0][i] *= out0;
                    os[1][i] *= out1;
                }
            }
        }

        if (params_.global.delta) {
            for (int ch = 0; ch < kMaxChannels; ++ch) {
                for (int i = 0; i < osSamples; ++i) {
                    os[ch][i] -= dryOs_[ch][static_cast<std::size_t>(i)];
                }
            }
        } else {
            const bool needBlend =
                (mixTarget < 1.0f - 1.0e-4f) || (mixGain_.current() < 1.0f - 1.0e-4f);
            if (needBlend) {
                for (int i = 0; i < osSamples; ++i) {
                    const float mix = mixGain_.next();
                    const float dryGain = 1.0f - mix;
                    for (int ch = 0; ch < kMaxChannels; ++ch) {
                        os[ch][i] =
                            (mix * os[ch][i]) + (dryGain * dryOs_[ch][static_cast<std::size_t>(i)]);
                    }
                }
            }
        }
    }

    float* outputPointers[kMaxChannels] = {audio[0], nullptr};
    if (activeChannels >= 2) {
        outputPointers[1] = channels[1] + offset;
    } else {
        outputPointers[1] = monoOutScratch_.data();
    }
    oversamplers_[activeConfig_].downsample(outputPointers, kMaxChannels, numSamples);
}

void MeshEngine::applyCrossfade(float* const* channels, int activeChannels, int offset,
                                int numSamples) noexcept {
    const int holdLength = std::max(1, static_cast<int>(std::lround(kHoldSeconds * sampleRate_)));
    const int fadeSpan = std::max(1, crossfadeLength_ - holdLength);
    const int start = crossfadeLength_ - crossfadeRemaining_;

    for (int i = 0; i < numSamples; ++i) {
        const int position = start + i;
        if (position >= crossfadeLength_) {
            break;
        }
        float weight = 0.0f;
        if (position < holdLength) {
            weight = raisedCosine(static_cast<double>(position) / static_cast<double>(holdLength));
            for (int ch = 0; ch < activeChannels; ++ch) {
                const float dry = bypassOut_[ch][static_cast<std::size_t>(i)];
                channels[ch][offset + i] = (lastOutput_[ch] * (1.0f - weight)) + (dry * weight);
            }
        } else {
            weight = raisedCosine(static_cast<double>(position - holdLength) /
                                  static_cast<double>(fadeSpan));
            for (int ch = 0; ch < activeChannels; ++ch) {
                const float dry = bypassOut_[ch][static_cast<std::size_t>(i)];
                const float wet = channels[ch][offset + i];
                channels[ch][offset + i] = (dry * (1.0f - weight)) + (wet * weight);
            }
        }
    }

    crossfadeRemaining_ -= numSamples;
    if (crossfadeRemaining_ < 0) {
        crossfadeRemaining_ = 0;
    }
}

void MeshEngine::process(float* const* channels, int numChannels, int numSamples) noexcept {
    processWithSidechain(channels, numChannels, nullptr, 0, numSamples);
}

void MeshEngine::processWithSidechain(float* const* channels, int numChannels,
                                      const float* const* sidechain, int sidechainChannels,
                                      int numSamples) noexcept {
    if ((channels == nullptr) || (numChannels <= 0) || (numSamples <= 0) ||
        (channels[0] == nullptr)) {
        return;
    }

    // Denormal-producing arithmetic must be flushed for every audio-thread
    // entry point; the guard restores the host thread's MXCSR on exit.
    const ScopedFlushToZero flushGuard;

    const int activeChannels = ((numChannels >= 2) && (channels[1] != nullptr)) ? 2 : 1;

    for (int channel = 0; channel < activeChannels; ++channel) {
        sanitizeBuffer(channels[channel], numSamples);
    }

    if (!prepared_) {
        return;
    }

    meters_.inputRmsDb[0] = bufferRmsDb(channels[0], numSamples);
    meters_.inputRmsDb[1] =
        (activeChannels >= 2) ? bufferRmsDb(channels[1], numSamples) : meters_.inputRmsDb[0];

    if (metering_) {
        inputMeter_.process(channels[0], (activeChannels >= 2) ? channels[1] : nullptr, numSamples);
    }

    const bool trueBypass = params_.global.trueBypass;
    const bool mixAtZero = (params_.global.mix <= 0.0f) && (mixGain_.current() <= 1.0e-4f);
    const bool dryOnly =
        trueBypass || (mixAtZero && !params_.global.delta && !params_.global.sidechainListen);
    const int chunkLimit = std::max(maxBlockSize_, 1);

    // Keep the base-rate integer-delay dry ring warm so True Bypass, Mix 0%,
    // and live configuration/mode crossfades always have phase-exact dry audio.
    for (int offset = 0; offset < numSamples; offset += chunkLimit) {
        const int chunk = std::min(chunkLimit, numSamples - offset);

        advanceBypass(channels, activeChannels, offset, chunk);

        // Keep the wet path running at Mix = 0 so the cell and filters stay
        // warm; True Bypass freezes them and zeroes reported GR.
        if (!trueBypass) {
            processWet(channels, activeChannels, offset, chunk, sidechain, sidechainChannels);
        } else {
            meters_.gainReductionDb[0] = 0.0f;
            meters_.gainReductionDb[1] = 0.0f;
        }

        if (dryOnly) {
            for (int ch = 0; ch < activeChannels; ++ch) {
                std::memcpy(channels[ch] + offset, bypassOut_[ch].data(),
                            sizeof(float) * static_cast<std::size_t>(chunk));
            }
        }

        if (crossfadeRemaining_ > 0) {
            applyCrossfade(channels, activeChannels, offset, chunk);
        }
    }

    // Defensive: a buggy cell must never emit a non-finite sample downstream.
    for (int channel = 0; channel < activeChannels; ++channel) {
        sanitizeBuffer(channels[channel], numSamples);
        lastOutput_[channel] = channels[channel][numSamples - 1];
    }
    meters_.outputRmsDb[0] = bufferRmsDb(channels[0], numSamples);
    meters_.outputRmsDb[1] =
        (activeChannels >= 2) ? bufferRmsDb(channels[1], numSamples) : meters_.outputRmsDb[0];
    if (metering_) {
        outputMeter_.process(channels[0], (activeChannels >= 2) ? channels[1] : nullptr,
                             numSamples);
    }
    hasProcessed_ = true;
}

} // namespace mesh_dsp
