#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pvs {

// Circuit-modeled Curtis Electromusic CEM3379 Voltage-Controlled Signal Processor:
//   - 4-pole (24 dB/oct) resonant OTA low-pass filter (2x oversampled ZDF/TPT ladder
//     with warm Curtis differential-pair tanh saturation & clean self-oscillation)
//   - Voltage-controlled VCA
//   - Voltage-controlled stereo panner (dual-OTA pan stage)
// Driven directly from the Prophet VS 68000's live CEM5530 S&H DAC registers
// ($E740 VCA, $E750 Cutoff, $E760 Pan, $E770/$E772 Resonance).
class Cem3379Voice {
public:
    void prepare(double sampleRate) {
        sampleRate_ = std::max(sampleRate, 8000.0);
        osRate_ = sampleRate_ * 2.0;
        // 2.2 ms analog S&H RC de-zipper time constant for 488 Hz DAC refresh
        cvAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.0022 * sampleRate_)));
        vcaRelAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.015 * sampleRate_)));
        invOsPi_ = 3.14159265358979323846 / osRate_;
        maxFc_ = std::min(19500.0, osRate_ * 0.43);
        reset();
    }

    void reset() {
        for (int i = 0; i < 4; ++i) s_[i] = 0.0;
        prevIn_ = 0.0;
        cutoffSmooth_ = 0.5f;
        resSmooth_ = 0.0f;
        vcaSmooth_ = 0.0f;
        panSmooth_ = 0.5f;
        cachedCut_ = -1.0f;
        cachedRes_ = -1.0f;
        cachedPan_ = -1.0f;
        G_ = G2_ = G3_ = G4_ = 0.0;
        oneMinusG_ = 1.0;
        k_ = 0.0;
        inComp_ = 1.0;
        invDenom_ = 1.0;
        panL_ = 0.70710678f;
        panR_ = 0.70710678f;
    }

    // Process one mono pre-VCF sample -> stereo (outL, outR) using raw 16-bit DAC words
    void process(float inSample,
                 uint16_t cutoffDac,
                 uint16_t resDac,
                 uint16_t vcaDac,
                 uint16_t panDac,
                 float& outL,
                 float& outR) {
        // Normalize raw 16-bit DAC CVs
        float targetCut = static_cast<float>(cutoffDac) * (1.0f / 65535.0f);
        float targetRes = static_cast<float>(resDac) * (1.0f / 65535.0f);
        float targetVca = static_cast<float>(vcaDac) * (1.0f / 65535.0f);
        float targetPan = static_cast<float>(panDac) * (1.0f / 65535.0f);

        const float vcaAlpha = (targetVca >= vcaSmooth_) ? cvAlpha_ : vcaRelAlpha_;
        cutoffSmooth_ += cvAlpha_ * (targetCut - cutoffSmooth_);
        resSmooth_    += cvAlpha_ * (targetRes - resSmooth_);
        vcaSmooth_    += vcaAlpha * (targetVca - vcaSmooth_);
        panSmooth_    += cvAlpha_ * (targetPan - panSmooth_);
        if (std::abs(cutoffSmooth_) < 1e-20f) cutoffSmooth_ = 0.0f;
        if (std::abs(resSmooth_)    < 1e-20f) resSmooth_    = 0.0f;
        if (std::abs(vcaSmooth_)    < 1e-20f || (targetVca == 0.0f && vcaSmooth_ < 1e-7f)) vcaSmooth_ = 0.0f;
        if (std::abs(panSmooth_)    < 1e-20f) panSmooth_    = 0.0f;

        bool coeffDirty = false;
        if (std::abs(cutoffSmooth_ - cachedCut_) > 1e-6f) {
            cachedCut_ = cutoffSmooth_;
            // CEM3379 exponential cutoff law (~24 Hz to ~18.5 kHz, ~9.59 octaves)
            constexpr double kLog2_770 = 9.588714635962403;
            double fc = 24.0 * std::exp2(static_cast<double>(cutoffSmooth_) * kLog2_770);
            fc = std::clamp(fc, 18.0, maxFc_);

            double x = fc * invOsPi_;
            double g = (x < 0.35) ? (x * (15.0 - x * x) / (15.0 - 6.0 * x * x)) : std::tan(x);
            G_ = g / (1.0 + g);
            oneMinusG_ = 1.0 - G_;
            G2_ = G_ * G_;
            G3_ = G2_ * G_;
            G4_ = G2_ * G2_;
            coeffDirty = true;
        }

        if (std::abs(resSmooth_ - cachedRes_) > 1e-6f) {
            cachedRes_ = resSmooth_;
            // Resonance feedback k (0 .. 4.18 -> clean self-oscillation above 4.0 near Res=99,
            // unconditionally stable below 4.0).
            double rNorm = std::clamp(static_cast<double>(resSmooth_), 0.0, 1.0);
            k_ = (rNorm > 0.0) ? (4.18 * std::pow(rNorm, 0.88)) : 0.0;
            inComp_ = 1.0 + 0.38 * k_;
            coeffDirty = true;
        }
        if (coeffDirty) {
            invDenom_ = 1.0 / (1.0 + k_ * G4_);
        }

        if (vcaSmooth_ == 0.0f && targetVca == 0.0f && inSample == 0.0f && prevIn_ == 0.0
            && s_[0] == 0.0 && s_[1] == 0.0 && s_[2] == 0.0 && s_[3] == 0.0) {
            outL = 0.0f;
            outR = 0.0f;
            return;
        }

        const double G = G_;
        const double G2 = G2_;
        const double G3 = G3_;
        const double k = k_;
        const double oneMinusG = oneMinusG_;
        const double invDenom = invDenom_;
        const double inComp = inComp_;

        // 2x oversampled ZDF 4-pole OTA ladder with Curtis differential-pair warmth
        double in1 = static_cast<double>(inSample);
        double in0 = 0.5 * (prevIn_ + in1);
        prevIn_ = in1;

        double ySum = 0.0;
        for (int sub = 0; sub < 2; ++sub) {
            double x = (sub == 0) ? in0 : in1;
            // Exact zero-input TPT 4-pole ladder response includes (1 - G) factor.
            double S = (G3 * s_[0] + G2 * s_[1] + G * s_[2] + s_[3]) * oneMinusG;
            // Partial passband bass compensation (~38% like classic CEM3379 tuning)
            double u = (x * inComp - k * S) * invDenom;
            u = fastTanh(u * 0.90) * (1.0 / 0.90);

            // 4 cascaded TPT 1-pole OTA integrators with differential OTA soft limiting
            auto otaStage = [G](double in, double& state) -> double {
                double diff = in - state;
                double satDiff = fastTanh(diff * 0.55) * (1.0 / 0.55);
                double v = satDiff * G;
                double out = v + state;
                state = out + v;
                if (std::abs(state) < 1e-24) state = 0.0;
                return out;
            };

            double y0 = otaStage(u,  s_[0]);
            double y1 = otaStage(y0, s_[1]);
            double y2 = otaStage(y1, s_[2]);
            double y3 = otaStage(y2, s_[3]);
            ySum += y3;
        }
        double y = 0.5 * ySum;

        // CEM3379 VCA (linear-to-slightly-curved OTA gain)
        float vcaOut = static_cast<float>(y) * vcaSmooth_;

        if (std::abs(panSmooth_ - cachedPan_) > 1e-6f) {
            cachedPan_ = panSmooth_;
            // CEM3379 datasheet p.5: complementary linear pan VCAs, each at half gain at center (0.5).
            // The sqrt(2) make-up keeps the center gain at 0.707 per side.
            constexpr float kMakeup = 1.41421356f;
            const float p = std::clamp(panSmooth_, 0.0f, 1.0f);
            panL_ = (1.0f - p) * kMakeup;
            panR_ = p * kMakeup;
        }
        outL = vcaOut * panL_;
        outR = vcaOut * panR_;
    }

    float currentVca() const { return vcaSmooth_; }
    float currentCutoffNorm() const { return cutoffSmooth_; }
    float currentPanNorm() const { return panSmooth_; }

private:
    static inline double fastTanh(double x) {
        if (x >= 3.0) return 1.0;
        if (x <= -3.0) return -1.0;
        double x2 = x * x;
        return x * (27.0 + x2) / (27.0 + 9.0 * x2);
    }

    double sampleRate_ = 48000.0;
    double osRate_ = 96000.0;
    double invOsPi_ = 3.14159265358979323846 / 96000.0;
    double maxFc_ = 19500.0;
    float cvAlpha_ = 0.01f;
    float vcaRelAlpha_ = 0.0017f;

    double s_[4]{};
    double prevIn_ = 0.0;
    float cutoffSmooth_ = 0.5f;
    float resSmooth_ = 0.0f;
    float vcaSmooth_ = 0.0f;
    float panSmooth_ = 0.5f;

    float cachedCut_ = -1.0f;
    float cachedRes_ = -1.0f;
    float cachedPan_ = -1.0f;
    double G_ = 0.0, G2_ = 0.0, G3_ = 0.0, G4_ = 0.0, oneMinusG_ = 1.0;
    double k_ = 0.0, inComp_ = 1.0, invDenom_ = 1.0;
    float panL_ = 0.70710678f, panR_ = 0.70710678f;
};

} // namespace pvs
