#include "mesh_dsp/mesh_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "mesh_dsp/ftz.h"
#include "mesh_dsp/sanitize.h"

namespace mesh_dsp {
namespace {
constexpr int kMaxChannels = 2;
constexpr double kPi = 3.14159265358979323846;

float raisedCosine(double progress) noexcept {
    const double clamped = std::clamp(progress, 0.0, 1.0);
    return static_cast<float>(0.5 - (0.5 * std::cos(kPi * clamped)));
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
    mixGain_.prepare(sampleRate_ * static_cast<double>(factor), 0.005);
    mixGain_.reset(std::clamp(params_.global.mix, 0.0f, 1.0f));
    chainActive_ = params_.global.toneChain && (params_.global.thdColor > 0.0f);
    if (!chainActive_) {
        inputTransformer_.reset();
        outputStage_.reset();
        outputTransformer_.reset();
    }
}

void MeshEngine::prepare(double sampleRate, int maxBlockSize) {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = std::max(maxBlockSize, 0);
    const int blockCapacity = std::max(maxBlockSize_, 1);
    const int maxOsBlock = blockCapacity * 8;

    for (int ch = 0; ch < kMaxChannels; ++ch) {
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
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        inputGain_[ch].prepare(sampleRate_, 0.005);
        inputGain_[ch].reset(1.0f);
        outputGain_[ch].prepare(sampleRate_, 0.005);
        outputGain_[ch].reset(1.0f);
    }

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
    autoGainDb_ = 0.0f;
    inputMeter_.reset();
    outputMeter_.reset();
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        inputGain_[ch].reset(1.0f);
        outputGain_[ch].reset(1.0f);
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

void MeshEngine::setParams(const EngineParams& params) noexcept {
    const int newConfig = configIndex(params.config.liveOversampling, params.config.phaseMode);
    const bool configChanged = (newConfig != activeConfig_);
    const bool autoGainWasEnabled = params_.global.autoGain;
    const bool modeChanged = (params.global.topology != params_.global.topology) ||
                             (params.global.source != params_.global.source) ||
                             (params.global.sidechainListen != params_.global.sidechainListen) ||
                             (params.global.delta != params_.global.delta) ||
                             (params.global.trueBypass != params_.global.trueBypass);
    params_ = params;
    if (params_.global.autoGain && !autoGainWasEnabled) {
        autoGainDb_ = 0.0f;
    }

    if (prepared_ && configChanged) {
        activeConfig_ = newConfig;
        latency_ = oversamplers_[activeConfig_].latencySamples();
        oversamplers_[activeConfig_].reset();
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
        const bool colorActive = params_.global.toneChain && (params_.global.thdColor > 0.0f);
        if (colorActive != chainActive_) {
            chainActive_ = colorActive;
            if (!chainActive_) {
                // Returning to Color 0: clear any accumulated flux and sag so
                // the next active block starts from rest.
                inputTransformer_.reset();
                outputStage_.reset();
                outputTransformer_.reset();
            }
        }
        if (prepared_ && modeChanged && hasProcessed_ && (crossfadeRemaining_ == 0)) {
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
    return oversamplers_[activeConfig_].isAtRest();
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
        // dry_os is tapped immediately after the input upsampler (ADR 0003).
        for (int ch = 0; ch < kMaxChannels; ++ch) {
            std::memcpy(dryOs_[ch].data(), os[ch],
                        sizeof(float) * static_cast<std::size_t>(osSamples));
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
                const float* external[2] = {
                    externalSidechain[0] + offset,
                    ((externalChannels >= 2) && (externalSidechain[1] != nullptr))
                        ? (externalSidechain[1] + offset)
                        : (externalSidechain[0] + offset)};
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

    const float color = params_.global.thdColor;
    if (chainActive_ && (color > 0.0f)) {
        inputTransformer_.process(os[0], os[1], osSamples, color);
    }

    float cellGrDb = 0.0f;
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
        cellGrDb = 0.5f * (block.gainReductionDb[0] + block.gainReductionDb[1]);
    }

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
        if (chainActive_ && (color > 0.0f)) {
            outputStage_.process(os[0], os[1], osSamples, color);
            outputTransformer_.process(os[0], os[1], osSamples, color);
        }
        if (midSide) {
            for (int i = 0; i < osSamples; ++i) {
                const float mid = os[0][i];
                const float side = os[1][i];
                os[0][i] = (mid + side) * kMidSideScale;
                os[1][i] = (mid - side) * kMidSideScale;
            }
        }

        if (params_.global.autoGain) {
            // Static-analytical makeup: follow the reported GR slowly (2 s) so
            // a short transient cannot pump the output level.
            const double osRate = sampleRate_ * static_cast<double>(factor);
            const double alpha = 1.0 - std::exp(-static_cast<double>(osSamples) / (1.5 * osRate));
            autoGainDb_ += static_cast<float>(alpha * (cellGrDb - autoGainDb_));
            const float makeup = std::pow(10.0f, autoGainDb_ / 20.0f);
            for (int ch = 0; ch < kMaxChannels; ++ch) {
                for (int i = 0; i < osSamples; ++i) {
                    os[ch][i] *= makeup;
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

    const float outTarget0 = std::pow(10.0f, params_.channel[0].outputDb / 20.0f);
    const float outTarget1 = std::pow(10.0f, params_.channel[1].outputDb / 20.0f);
    outputGain_[0].setTarget(outTarget0);
    outputGain_[1].setTarget(outTarget1);
    // Apply the smoothed gain on every block (see the input-gain note above).
    // Listen monitors the conditioned key, so it stays pre-output-gain.
    if (!listen) {
        for (int i = 0; i < numSamples; ++i) {
            for (int ch = 0; ch < activeChannels; ++ch) {
                outputPointers[ch][i] *= outputGain_[ch].next();
            }
        }
    }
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

    if (metering_) {
        inputMeter_.process(channels[0], (activeChannels >= 2) ? channels[1] : nullptr, numSamples);
    }
    const float inputTarget0 = std::pow(10.0f, params_.channel[0].inputDb / 20.0f);
    const float inputTarget1 = std::pow(10.0f, params_.channel[1].inputDb / 20.0f);
    inputGain_[0].setTarget(inputTarget0);
    inputGain_[1].setTarget(inputTarget1);
    // Apply the smoothed gain on every block: only multiplying while the
    // smoother is catching a new target drops the gain at steady state.
    for (int i = 0; i < numSamples; ++i) {
        for (int channel = 0; channel < activeChannels; ++channel) {
            channels[channel][i] *= inputGain_[channel].next();
        }
    }

    const bool trueBypass = params_.global.trueBypass;
    const bool dryOnly = trueBypass || ((params_.global.mix <= 0.0f) && !params_.global.delta);
    // The integer-delay dry copy is only read by Mix < 100%, True Bypass, or a
    // live configuration crossfade. At the common 100% wet setting, skip the
    // per-sample ring entirely; a subsequent move toward dry starts filling it.
    const bool needDry = dryOnly || (params_.global.mix < 1.0f) || (crossfadeRemaining_ > 0);
    const int chunkLimit = (maxBlockSize_ > 0) ? maxBlockSize_ : numSamples;

    for (int offset = 0; offset < numSamples; offset += chunkLimit) {
        const int chunk = std::min(chunkLimit, numSamples - offset);

        if (needDry) {
            advanceBypass(channels, activeChannels, offset, chunk);
        }

        // Keep the wet path running at Mix = 0 so the cell and filters stay
        // warm; True Bypass freezes them.
        if (!trueBypass) {
            processWet(channels, activeChannels, offset, chunk, sidechain, sidechainChannels);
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
    if (metering_) {
        outputMeter_.process(channels[0], (activeChannels >= 2) ? channels[1] : nullptr,
                             numSamples);
    }
    hasProcessed_ = true;
}

} // namespace mesh_dsp
