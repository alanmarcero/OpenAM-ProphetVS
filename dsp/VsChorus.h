#pragma once
#include <cstddef>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace pvs {

// Dual Analog Stereo BBD Chorus modeled after the Prophet VS MN3207/MN3009
// chorus section. Driven directly by the 68000's hardware Chorus L/R relays
// ($E400 bits 8 & 9) AND the 68000's live dual Chorus LFO DACs ($E774 & $E776).
class VsChorus {
public:
    static inline float fastTanh(float xf) noexcept {
        const float a = std::abs(xf);
        if (a <= 2.2f) {
            const float x2 = xf * xf;
            return xf * (135135.0f + x2 * (17325.0f + x2 * (378.0f + x2)))
                      / (135135.0f + x2 * (62370.0f + x2 * (3150.0f + 28.0f * x2)));
        }
        return std::tanh(xf);
    }

    void prepare(double sampleRate) {
        sampleRate_ = std::max(sampleRate, 8000.0);
        size_t need = static_cast<size_t>(std::ceil(sampleRate_ * 0.030)) + 16;
        size_t maxSamples = 64;
        while (maxSamples < need) maxSamples <<= 1;
        mask_ = maxSamples - 1;
        bufL_.assign(maxSamples, 0.0f);
        bufR_.assign(maxSamples, 0.0f);
        writePos_ = 0;

        // 2-pole Butterworth ~9.5 kHz analog BBD anti-alias & reconstruction filter (exact -3 dB at fc)
        constexpr double kPi = 3.14159265358979323846;
        const double fc = std::min(9500.0, sampleRate_ * 0.40);
        const double w0 = 2.0 * kPi * fc / sampleRate_;
        const double cw = std::cos(w0);
        const double alpha = std::sin(w0) * 0.7071067811865475;
        const double invA0 = 1.0 / (1.0 + alpha);
        bqB0_ = static_cast<float>(((1.0 - cw) * 0.5) * invA0);
        bqB1_ = static_cast<float>((1.0 - cw) * invA0);
        bqB2_ = bqB0_;
        bqA1_ = static_cast<float>((-2.0 * cw) * invA0);
        bqA2_ = static_cast<float>((1.0 - alpha) * invA0);
        cvAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.004 * sampleRate_)));
        relayAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.012 * sampleRate_)));
        reset();
    }

    void reset() {
        std::fill(bufL_.begin(), bufL_.end(), 0.0f);
        std::fill(bufR_.begin(), bufR_.end(), 0.0f);
        writePos_ = 0;
        preL1_ = preL2_ = postL1_ = postL2_ = 0.0f;
        preR1_ = preR2_ = postR1_ = postR2_ = 0.0f;
        lfoLSmooth_ = 0.5f;
        lfoRSmooth_ = 0.5f;
        mixLSmooth_ = 0.0f;
        mixRSmooth_ = 0.0f;
    }

    void process(float inL, float inR,
                 bool enableL, bool enableR,
                 uint16_t lfoDacL, uint16_t lfoDacR,
                 float& outL, float& outR) {
        if (bufL_.size() < 4 || bufR_.size() < 4) {
            outL = inL;
            outR = inR;
            return;
        }
        // Smooth live 68000 chorus LFO CVs ($E774, $E776; 0x8000 = center)
        float targetLfoL = static_cast<float>(lfoDacL) * (1.0f / 65535.0f);
        float targetLfoR = static_cast<float>(lfoDacR) * (1.0f / 65535.0f);
        lfoLSmooth_ += cvAlpha_ * (targetLfoL - lfoLSmooth_);
        lfoRSmooth_ += cvAlpha_ * (targetLfoR - lfoRSmooth_);

        mixLSmooth_ += relayAlpha_ * ((enableL ? 1.0f : 0.0f) - mixLSmooth_);
        mixRSmooth_ += relayAlpha_ * ((enableR ? 1.0f : 0.0f) - mixRSmooth_);

        auto stepBq = [this](float x, float& z1, float& z2) noexcept -> float {
            const float y = bqB0_ * x + z1;
            z1 = bqB1_ * x - bqA1_ * y + z2;
            z2 = bqB2_ * x - bqA2_ * y;
            return y;
        };

        // 2-pole Butterworth pre-BBD anti-alias filter + subtle BBD compander warmth
        const float preL = stepBq(inL, preL1_, preL2_);
        const float preR = stepBq(inR, preR1_, preR2_);

        float writeL = fastTanh(preL * 0.9f) * (1.0f / 0.9f);
        float writeR = fastTanh(preR * 0.9f) * (1.0f / 0.9f);

        bufL_[writePos_] = writeL;
        bufR_[writePos_] = writeR;

        // Analog BBD delay modulation: ~2.0 ms .. ~9.8 ms (opposite phase on R for lush stereo width!)
        float delayMsL = 2.0f + lfoLSmooth_ * 7.8f;
        float delayMsR = 2.0f + (1.0f - lfoRSmooth_) * 7.8f;
        float tapL = readCubic(bufL_, delayMsL * 0.001f * static_cast<float>(sampleRate_));
        float tapR = readCubic(bufR_, delayMsR * 0.001f * static_cast<float>(sampleRate_));

        // 2-pole Butterworth post-BBD reconstruction LPF
        const float postL = stepBq(tapL, postL1_, postL2_);
        const float postR = stepBq(tapR, postR1_, postR2_);
        auto flush = [](float& x) { if (std::abs(x) < 1e-20f) x = 0.0f; };
        flush(preL1_); flush(preL2_); flush(preR1_); flush(preR2_);
        flush(postL1_); flush(postL2_); flush(postR1_); flush(postR2_);
        flush(mixLSmooth_); flush(mixRSmooth_);

        writePos_ = (writePos_ + 1) & mask_;

        // Classic Sequential wet/dry stereo chorus blend
        outL = inL * (1.0f - 0.25f * mixLSmooth_) + postL * (0.58f * mixLSmooth_);
        outR = inR * (1.0f - 0.25f * mixRSmooth_) + postR * (0.58f * mixRSmooth_);
    }

private:
    float readCubic(const std::vector<float>& buf, float delaySamples) const {
        const size_t n = buf.size();
        const float fn = static_cast<float>(n);
        float d = std::clamp(delaySamples, 2.0f, fn - 4.0f);
        float readPos = static_cast<float>(writePos_) - d;
        while (readPos < 0.0f) readPos += fn;
        const size_t ip = static_cast<size_t>(readPos);
        const float f = readPos - static_cast<float>(ip);
        const size_t i1 = ip & mask_;
        const size_t i0 = (i1 + mask_) & mask_;
        const size_t i2 = (i1 + 1) & mask_;
        const size_t i3 = (i1 + 2) & mask_;

        float y0 = buf[i0], y1 = buf[i1], y2 = buf[i2], y3 = buf[i3];
        float c0 = y1;
        float c1 = 0.5f * (y2 - y0);
        float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + c0;
    }

    double sampleRate_ = 48000.0;
    std::vector<float> bufL_;
    std::vector<float> bufR_;
    size_t writePos_ = 0;
    size_t mask_ = 0;
    float bqB0_ = 1.0f, bqB1_ = 0.0f, bqB2_ = 0.0f, bqA1_ = 0.0f, bqA2_ = 0.0f;
    float cvAlpha_ = 0.01f;
    float relayAlpha_ = 0.002f;

    float preL1_ = 0, preL2_ = 0, postL1_ = 0, postL2_ = 0;
    float preR1_ = 0, preR2_ = 0, postR1_ = 0, postR2_ = 0;
    float lfoLSmooth_ = 0.5f, lfoRSmooth_ = 0.5f;
    float mixLSmooth_ = 0.0f, mixRSmooth_ = 0.0f;
};

} // namespace pvs
