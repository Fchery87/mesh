#pragma once

namespace mesh_dsp {

// One transformer stage: linear band-limiting plus LF-weighted core saturation.
//
// The linear path is a 2nd-order 8 Hz high-pass and a 4th-order elliptic
// low-pass whose passband extends to 0.84 of Nyquist (flat to 20 kHz at 48 kHz
// and 18 kHz at 44.1 kHz). Saturation is applied only to the low-passed "flux"
// component, so the transformer compresses lows while the highs pass cleanly.
//
// The whole stage is scaled by THD/Color and is bypassed at Color 0; the engine
// resets it on the 0 -> non-zero transition so no stale flux leaks into the
// next active block. process() never allocates.
class Transformer {
public:
    void prepare(double sampleRate, float highPassHz, float saturationDrive) noexcept;
    void reset() noexcept;
    void process(float* left, float* right, int numSamples, float color) noexcept;
    [[nodiscard]] bool isAtRest() const noexcept;

private:
    struct Biquad {
        float b0 = 1.0f;
        float b1 = 0.0f;
        float b2 = 0.0f;
        float a1 = 0.0f;
        float a2 = 0.0f;
    };

    struct State {
        float z1 = 0.0f;
        float z2 = 0.0f;
    };

    static float processBiquad(const Biquad& biquad, State& state, float input) noexcept {
        const float output = (biquad.b0 * input) + state.z1;
        state.z1 = (biquad.b1 * input) - (biquad.a1 * output) + state.z2;
        state.z2 = (biquad.b2 * input) - (biquad.a2 * output);
        return output;
    }

    Biquad lowPass1_{};
    Biquad lowPass2_{};
    State lowPass1State_[2]{};
    State lowPass2State_[2]{};
    float dcPreviousInput_[2] = {0.0f, 0.0f};
    float dcPreviousOutput_[2] = {0.0f, 0.0f};
    float dcCoefficient_ = 0.0f;
    float flux_[2] = {0.0f, 0.0f};
    float fluxCoefficient_ = 0.0f;
    float drive_ = 0.0f;
    bool prepared_ = false;
};

} // namespace mesh_dsp
