#include "mesh_dsp/sidechain_eq.h"

#include <algorithm>
#include <cmath>

namespace mesh_dsp {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kSvfQ = 0.7071067811865476; // 12 dB/oct Butterworth
} // namespace

void SidechainEq::prepare(double sampleRate) noexcept {
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    // 1 kHz pivot for the 6 dB/oct tilt.
    tiltCoefficient_ = static_cast<float>(1.0 - std::exp((-2.0 * kPi * 1000.0) / sampleRate_));
    reset();
    setParams(0.0f, 0.0f);
    prepared_ = true;
}

void SidechainEq::reset() noexcept {
    ic1_[0] = 0.0;
    ic1_[1] = 0.0;
    ic2_[0] = 0.0;
    ic2_[1] = 0.0;
    tiltLow_[0] = 0.0f;
    tiltLow_[1] = 0.0f;
}

void SidechainEq::setParams(float hpfHz, float tiltDb) noexcept {
    const float cutoff = std::max(hpfHz, 0.0f);
    highPassActive_ = (cutoff > 0.0f);
    if (highPassActive_) {
        const double w = kPi * static_cast<double>(cutoff) / sampleRate_;
        g_ = std::tan(std::clamp(w, 0.0, 0.49 * kPi));
        k_ = 1.0 / kSvfQ;
        a1_ = 1.0 / (1.0 + (g_ * (g_ + k_)));
        a2_ = g_ * a1_;
        a3_ = g_ * a2_;
    }

    const float tilt = std::clamp(tiltDb, -6.0f, 6.0f);
    tiltActive_ = (std::fabs(tilt) > 1.0e-6f);
    if (tiltActive_) {
        lowGain_ = std::pow(10.0f, -tilt / 20.0f);
        highGain_ = std::pow(10.0f, tilt / 20.0f);
    } else {
        lowGain_ = 1.0f;
        highGain_ = 1.0f;
    }
}

void SidechainEq::processSample(float& left, float& right) noexcept {
    if (!highPassActive_ && !tiltActive_) {
        return;
    }
    float* channels[2] = {&left, &right};
    for (int ch = 0; ch < 2; ++ch) {
        float x = *channels[ch];
        if (highPassActive_) {
            const double v3 = static_cast<double>(x) - ic2_[ch];
            const double v1 = (a1_ * ic1_[ch]) + (a2_ * v3);
            const double v2 = ic2_[ch] + (a2_ * ic1_[ch]) + (a3_ * v3);
            ic1_[ch] = (2.0 * v1) - ic1_[ch];
            ic2_[ch] = (2.0 * v2) - ic2_[ch];
            x = static_cast<float>(static_cast<double>(x) - (k_ * v1) - v2);
        }
        if (tiltActive_) {
            tiltLow_[ch] += tiltCoefficient_ * (x - tiltLow_[ch]);
            const float low = tiltLow_[ch];
            const float high = x - low;
            x = (low * lowGain_) + (high * highGain_);
        }
        *channels[ch] = x;
    }
}

bool SidechainEq::isAtRest() const noexcept {
    constexpr double kEpsilon = 1.0e-4;
    for (int ch = 0; ch < 2; ++ch) {
        if ((std::fabs(ic1_[ch]) > kEpsilon) || (std::fabs(ic2_[ch]) > kEpsilon) ||
            (std::fabs(tiltLow_[ch]) > kEpsilon)) {
            return false;
        }
    }
    return true;
}

float SidechainEq::magnitudeDb(float freqHz, float hpfHz, float tiltDb,
                               double sampleRate) noexcept {
    const double fs = (sampleRate > 0.0) ? sampleRate : 48000.0;
    const double f = std::clamp(static_cast<double>(freqHz), 1.0, 0.49 * fs);
    double gainDb = 0.0;

    if (hpfHz >= 20.0f) {
        const double wc =
            std::tan(std::clamp(kPi * static_cast<double>(hpfHz) / fs, 0.0, 0.49 * kPi));
        const double w = std::tan(kPi * f / fs);
        const double r = (wc > 0.0) ? (w / wc) : 1.0e6;
        const double r2 = r * r;
        const double r4 = r2 * r2;
        // 2nd-order Butterworth TPT HPF magnitude squared: r^4 / (1 + r^4).
        const double mag2 = r4 / (1.0 + r4);
        gainDb += 10.0 * std::log10(std::max(mag2, 1.0e-12));
    }

    const float tilt = std::clamp(tiltDb, -6.0f, 6.0f);
    if (std::fabs(tilt) > 1.0e-6f) {
        // Exact discrete response of tiltLow += c * (x - tiltLow),
        // H_lp(z) = c / (1 - (1 - c) z^-1), H_out = lowGain * H_lp + highGain * (1 - H_lp).
        const double c = 1.0 - std::exp((-2.0 * kPi * 1000.0) / fs);
        const double a = 1.0 - c;
        const double omega = (2.0 * kPi * f) / fs;
        const double cosW = std::cos(omega);
        const double sinW = std::sin(omega);
        const double denomRe = 1.0 - (a * cosW);
        const double denomIm = a * sinW;
        const double denomMag2 = (denomRe * denomRe) + (denomIm * denomIm);
        const double lpRe = (c * denomRe) / denomMag2;
        const double lpIm = (-c * denomIm) / denomMag2;
        const double lowGain = std::pow(10.0, -static_cast<double>(tilt) / 20.0);
        const double highGain = std::pow(10.0, static_cast<double>(tilt) / 20.0);
        const double outRe = (lowGain * lpRe) + (highGain * (1.0 - lpRe));
        const double outIm = (lowGain - highGain) * lpIm;
        const double mag2 = (outRe * outRe) + (outIm * outIm);
        gainDb += 10.0 * std::log10(std::max(mag2, 1.0e-12));
    }

    return static_cast<float>(gainDb);
}

} // namespace mesh_dsp
