#pragma once

namespace mesh_dsp {

// Asymmetric tube output stage with slow bias sag.
//
// The transfer is tanh(bias + drive*x) - tanh(bias), normalized so the
// small-signal gain is unity. The fixed bias makes the positive and negative
// swings clip differently (even harmonics); a slow envelope follower reduces
// the bias under sustained drive, modelling supply/thermal sag. The stage is
// scaled by THD/Color and bypassed at Color 0.
class TubeOutputStage {
public:
    void prepare(double sampleRate) noexcept;
    void reset() noexcept;
    void process(float* left, float* right, int numSamples, float color) noexcept;
    [[nodiscard]] bool isAtRest() const noexcept;
    void setAdaa(bool enabled) noexcept { adaa_ = enabled; }
    [[nodiscard]] bool adaaEnabled() const noexcept { return adaa_; }

private:
    static constexpr float kBias = 0.15f;
    static constexpr float kSagDepth = 0.10f;
    static constexpr float kStateEpsilon = 1.0e-4f;

    float sag_[2] = {0.0f, 0.0f};
    float previousInput_[2] = {0.0f, 0.0f};
    float previousAntiderivative_[2] = {0.0f, 0.0f};
    bool hasPrevious_[2] = {false, false};
    float sagAttack_ = 0.0f;
    float sagRelease_ = 0.0f;
    bool adaa_ = false;
    bool prepared_ = false;
};

} // namespace mesh_dsp
