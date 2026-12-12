#pragma once

#include <cmath>

namespace mesh_dsp {

// Exponential parameter smoother. Prepared off the audio thread; next() is a
// single multiply-add per sample and never allocates.
class SmoothedValue {
public:
    void prepare(double sampleRate, double timeSeconds) noexcept {
        const double rate = (sampleRate > 0.0) ? sampleRate : 48000.0;
        const double tau = (timeSeconds > 1.0e-6) ? timeSeconds : 1.0e-6;
        coefficient_ = static_cast<float>(1.0 - std::exp(-1.0 / (tau * rate)));
    }

    void reset(float value) noexcept {
        current_ = value;
        target_ = value;
    }

    void setTarget(float value) noexcept { target_ = value; }

    [[nodiscard]] float next() noexcept {
        current_ += coefficient_ * (target_ - current_);
        return current_;
    }

    [[nodiscard]] float current() const noexcept { return current_; }
    [[nodiscard]] float target() const noexcept { return target_; }
    [[nodiscard]] bool isSmoothing(float epsilon = 1.0e-5f) const noexcept {
        return std::fabs(target_ - current_) > epsilon;
    }

private:
    float current_ = 0.0f;
    float target_ = 0.0f;
    float coefficient_ = 0.0f;
};

} // namespace mesh_dsp
