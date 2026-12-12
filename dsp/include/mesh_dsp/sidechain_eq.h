#pragma once

namespace mesh_dsp {

// Sidechain conditioning: 12 dB/oct high-pass (TPT state-variable filter) and
// a 6 dB/oct tilt around 1 kHz. Both stages are exactly bypassed when their
// parameter is neutral, so the verified ballistics at HPF Off / Tilt 0 are
// untouched.
class SidechainEq {
public:
    void prepare(double sampleRate) noexcept;
    void reset() noexcept;
    // Message thread only. hpfHz <= 0 disables the HPF; tiltDb == 0 disables
    // the tilt.
    void setParams(float hpfHz, float tiltDb) noexcept;
    // Audio thread, per sample, stereo.
    void processSample(float& left, float& right) noexcept;

    [[nodiscard]] bool isAtRest() const noexcept;
    [[nodiscard]] bool highPassActive() const noexcept { return highPassActive_; }
    [[nodiscard]] bool tiltActive() const noexcept { return tiltActive_; }

    // Pure magnitude response (dB) matching the DSP TPT HPF + 1 kHz crossover tilt.
    [[nodiscard]] static float magnitudeDb(float freqHz, float hpfHz, float tiltDb,
                                           double sampleRate = 48000.0) noexcept;

private:
    double sampleRate_ = 48000.0;
    bool highPassActive_ = false;
    bool tiltActive_ = false;

    // TPT state-variable high-pass.
    double g_ = 0.0;
    double k_ = 0.0;
    double a1_ = 0.0;
    double a2_ = 0.0;
    double a3_ = 0.0;
    double ic1_[2] = {0.0, 0.0};
    double ic2_[2] = {0.0, 0.0};

    // First-order 1 kHz crossover for the tilt.
    float tiltCoefficient_ = 0.0f;
    float tiltLow_[2] = {0.0f, 0.0f};
    float lowGain_ = 1.0f;
    float highGain_ = 1.0f;

    bool prepared_ = false;
};

} // namespace mesh_dsp
