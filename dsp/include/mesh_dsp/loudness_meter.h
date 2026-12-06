#pragma once

namespace mesh_dsp {

// ITU-R BS.1770 K-weighted loudness meter for one stereo pair.
//
// The K-weighting coefficients are the standard 48 kHz BS.1770 pair. At other
// sample rates the absolute LUFS calibration is approximate, but the
// input-minus-output difference used by Level-Match uses the same filter on
// both sides, so the trim remains consistent. The mean square is a 3 s
// exponential window.
class LoudnessMeter {
public:
    void prepare(double sampleRate) noexcept;
    void reset() noexcept;
    void process(const float* left, const float* right, int numSamples) noexcept;

    [[nodiscard]] float lufs() const noexcept;
    [[nodiscard]] bool valid() const noexcept { return samplesProcessed_ > 0; }
    [[nodiscard]] int samplesProcessed() const noexcept { return samplesProcessed_; }

private:
    struct Biquad {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
        double z1[2] = {0.0, 0.0};
        double z2[2] = {0.0, 0.0};
    };

    static double processBiquad(Biquad& filter, int channel, double input) noexcept {
        const double output = (filter.b0 * input) + filter.z1[channel];
        filter.z1[channel] = (filter.b1 * input) - (filter.a1 * output) + filter.z2[channel];
        filter.z2[channel] = (filter.b2 * input) - (filter.a2 * output);
        return output;
    }

    Biquad shelf_{};
    Biquad highPass_{};
    double meanSquare_[2] = {0.0, 0.0};
    double coefficient_ = 0.0;
    double sampleRate_ = 48000.0;
    int samplesProcessed_ = 0;
    bool prepared_ = false;
};

} // namespace mesh_dsp
