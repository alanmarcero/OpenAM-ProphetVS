#include "ProphetVsEngine.h"
#include <algorithm>
#include <cmath>

namespace pvs {

ProphetVsEngine::ProphetVsEngine() {
    // Seed 32 independent Galois LFSR noise generators (one per osc)
    uint16_t seed = 0xACE1u;
    for (int v = 0; v < 8; ++v) {
        for (int o = 0; o < 4; ++o) {
            seed = static_cast<uint16_t>((seed * 31821u) + 13849u);
            lfsr_[v][o] = seed ? seed : 0xBEEFu;
        }
    }
    prepare(48000.0);
}

void ProphetVsEngine::prepare(double sampleRate) {
    sampleRate_ = std::max(sampleRate, 8000.0);
    cpuCyclesPerSample_ = ProphetVsBoard::kCpuClockHz / sampleRate_;
    voiceTicksPerSample_ = ProphetVsBoard::kVoiceClockHz / sampleRate_;
    invVoiceTicksPerSample_ = 1.0 / voiceTicksPerSample_;

    constexpr double kPi = 3.14159265358979323846;
    mixAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.0022 * sampleRate_)));
    // ~13.8 kHz post-CEM5510 2-pole analog reconstruction filter (smooths 31.25 kHz imaging)
    double reconFc = std::min(13800.0, sampleRate_ * 0.42);
    reconAlpha_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * reconFc / sampleRate_));
    // 2-pole Butterworth reconstruction LPF for interpolated (!authenticDac) 31.25 kHz readout
    {
        double fc = std::min(14500.0, sampleRate_ * 0.42);
        double w0 = 2.0 * kPi * fc / sampleRate_;
        double cw = std::cos(w0);
        double sw = std::sin(w0);
        double alpha = sw * 0.7071067811865475;
        double invA0 = 1.0 / (1.0 + alpha);
        bqB0_ = static_cast<float>(((1.0 - cw) * 0.5) * invA0);
        bqB1_ = static_cast<float>((1.0 - cw) * invA0);
        bqB2_ = bqB0_;
        bqA1_ = static_cast<float>((-2.0 * cw) * invA0);
        bqA2_ = static_cast<float>((1.0 - alpha) * invA0);
    }
    // 8 Hz output DC blocker
    dcCoeff_ = static_cast<float>(std::exp(-2.0 * kPi * 8.0 / sampleRate_));

    for (auto& vc : cem3379_) vc.prepare(sampleRate_);
    chorus_.prepare(sampleRate_);
    resetAudio();
}

void ProphetVsEngine::resetAudio() {
    cpuCycleAccum_ = 0.0;
    voiceTickAccum_ = 0.0;
    for (int v = 0; v < 8; ++v) {
        for (int o = 0; o < 4; ++o) {
            phase_[v][o] = 0;
            oscHist_[v][o].fill(0.0f);
            oscBoxcar_[v][o] = 0.0f;
            mixSmooth_[v][o] = 0.25f;
        }
        reconLp1_[v] = 0.0f;
        reconLp2_[v] = 0.0f;
        smoothBqZ1_[v] = 0.0f;
        smoothBqZ2_[v] = 0.0f;
        cem3379_[v].reset();
        voiceLevels_[v] = 0.0f;
    }
    chorus_.reset();
    masterLSmooth_ = 0.0f;
    masterRSmooth_ = 0.0f;
    muteSmooth_ = 0.0f;
    dcX1L_ = dcY1L_ = dcX1R_ = dcY1R_ = 0.0f;
    peakL_ = peakR_ = 0.0f;
    scopeRing_.fill(0.0f);
    scopePos_ = 0;
}

void ProphetVsEngine::stepI625Clock(const ProphetVsBoard& board) {
    const auto& chips = board.i625();
    constexpr float kInv2048 = 1.0f / 2048.0f;

    for (int v = 0; v < 8; ++v) {
        for (int o = 0; o < 4; ++o) {
            auto& h = oscHist_[v][o];
            h[0] = h[1];
            h[1] = h[2];
            h[2] = h[3];
            const auto& chip = chips[o];
            const auto& vreg = chip.voices[v];

            uint32_t ph = (phase_[v][o] + static_cast<uint32_t>(vreg.freqInc)) & 0x7FFFFu;
            phase_[v][o] = ph;

            float nextSample = 0.0f;
            if (vreg.ctrl & 0x0008u) {
                // Bit 3 = Noise mode (Wave #127 -> 16-bit Galois LFSR digital noise)
                uint16_t l = lfsr_[v][o];
                l = static_cast<uint16_t>((l >> 1) ^ (-(l & 1u) & 0xB400u));
                lfsr_[v][o] = l;
                int16_t s12 = static_cast<int16_t>(static_cast<int>(l & 0x0FFFu) - 2048);
                nextSample = static_cast<float>(s12) * kInv2048;
            } else {
                int bank  = (vreg.ctrl & 0x0004u) ? 1 : 0;
                int oct   = static_cast<int>(vreg.ctrl & 0x0003u);
                int base  = (bank << 9) | (oct << 7);
                int idx0  = static_cast<int>((ph >> 12) & 0x7Fu);

                if (authenticDac_) {
                    // Authentic 12-bit zero-order-hold I-625 wavetable readout
                    nextSample = static_cast<float>(chip.wave12[base + idx0]) * kInv2048;
                } else {
                    // Clean linear interpolation between adjacent 12-bit samples
                    int idx1 = (idx0 + 1) & 0x7F;
                    float frac = static_cast<float>(ph & 0x0FFFu) * (1.0f / 4096.0f);
                    float s0 = static_cast<float>(chip.wave12[base + idx0]);
                    float s1 = static_cast<float>(chip.wave12[base + idx1]);
                    nextSample = (s0 + frac * (s1 - s0)) * kInv2048;
                }
            }
            h[3] = nextSample;
        }
    }
}

void ProphetVsEngine::renderBlock(ProphetVsBoard& board, float* outL, float* outR, int numSamples) {
    if (numSamples <= 0 || !outL || !outR) return;
    if (!board.romLoaded()) {
        for (int i = 0; i < numSamples; ++i) {
            outL[i] = 0.0f;
            outR[i] = 0.0f;
        }
        peakL_ = peakR_ = 0.0f;
        return;
    }

    float blkPeakL = 0.0f;
    float blkPeakR = 0.0f;
    std::array<float, 8> blkVoicePeak{};

    // Sub-block CPU stepping every 16 audio samples (~0.33 ms @ 48 kHz, well below the
    // 2.05 ms 68000 audio engine tick) for low overhead + ultra-tight timing!
    constexpr int kCpuSubBlock = 16;

    for (int i = 0; i < numSamples; ++i) {
        if ((i & (kCpuSubBlock - 1)) == 0) {
            int subLen = std::min(kCpuSubBlock, numSamples - i);
            cpuCycleAccum_ += cpuCyclesPerSample_ * static_cast<double>(subLen);
            int toRun = static_cast<int>(cpuCycleAccum_);
            if (toRun > 0) {
                int ran = board.stepCycles(toRun);
                cpuCycleAccum_ -= static_cast<double>(ran);
            }
        }

        // Advance authentic 31,250 Hz I-625 oscillator clock with exact boxcar integration
        // for ZOH mode (eliminates non-harmonic 31.25 kHz vs host-rate jitter aliasing while
        // preserving authentic 12-bit ZOH sinc imaging).
        const double t0 = voiceTickAccum_;
        const double t1 = t0 + voiceTicksPerSample_;
        int steps = 0;
        if (authenticDac_ && t1 >= 2.0) {
            for (int v = 0; v < 8; ++v)
                for (int o = 0; o < 4; ++o)
                    oscBoxcar_[v][o] = 0.0f;
            double cursor = t0;
            double next = 1.0;
            double acc = t1;
            while (acc >= 1.0) {
                const float w = static_cast<float>((next - cursor) * invVoiceTicksPerSample_);
                for (int v = 0; v < 8; ++v)
                    for (int o = 0; o < 4; ++o)
                        oscBoxcar_[v][o] += w * oscHist_[v][o][3];
                stepI625Clock(board);
                acc -= 1.0;
                cursor = 0.0;
                next = 1.0;
                ++steps;
            }
            const float wTail = static_cast<float>(acc * invVoiceTicksPerSample_);
            for (int v = 0; v < 8; ++v)
                for (int o = 0; o < 4; ++o)
                    oscBoxcar_[v][o] += wTail * oscHist_[v][o][3];
            voiceTickAccum_ = acc;
        } else {
            voiceTickAccum_ = t1;
            while (voiceTickAccum_ >= 1.0) {
                stepI625Clock(board);
                voiceTickAccum_ -= 1.0;
                ++steps;
            }
        }
        const float fracTick = static_cast<float>(voiceTickAccum_);
        const float wOld = (steps == 1) ? static_cast<float>((1.0 - t0) * invVoiceTicksPerSample_) : 0.0f;
        const float wNew = 1.0f - wOld;

        const auto& dac = board.dac();
        float sumL = 0.0f;
        float sumR = 0.0f;

        for (int v = 0; v < 8; ++v) {
            // 4x CEM5510 vector mixer: weighted sum of oscillators A, B, C, D
            float mixed = 0.0f;
            for (int o = 0; o < 4; ++o) {
                float targetGain = static_cast<float>(dac.mixGain[v][o]) * (1.0f / 65535.0f);
                mixSmooth_[v][o] += mixAlpha_ * (targetGain - mixSmooth_[v][o]);
                if (std::abs(mixSmooth_[v][o]) < 1e-20f) mixSmooth_[v][o] = 0.0f;

                const auto& h = oscHist_[v][o];
                float oscVal = 0.0f;
                if (authenticDac_) {
                    if (steps == 0)      oscVal = h[3];
                    else if (steps == 1) oscVal = wOld * h[2] + wNew * h[3];
                    else                 oscVal = oscBoxcar_[v][o];
                } else {
                    // 4-point Catmull-Rom cubic interpolation between h[1] and h[2]
                    const float y0 = h[0], y1 = h[1], y2 = h[2], y3 = h[3];
                    const float c0 = y1;
                    const float c1 = 0.5f * (y2 - y0);
                    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
                    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                    oscVal = ((c3 * fracTick + c2) * fracTick + c1) * fracTick + c0;
                }
                mixed += oscVal * mixSmooth_[v][o];
            }

            // Post-CEM5510 reconstruction LPF
            if (authenticDac_) {
                reconLp1_[v] += reconAlpha_ * (mixed - reconLp1_[v]);
                reconLp2_[v] += reconAlpha_ * (reconLp1_[v] - reconLp2_[v]);
                if (std::abs(reconLp1_[v]) < 1e-20f) reconLp1_[v] = 0.0f;
                if (std::abs(reconLp2_[v]) < 1e-20f) reconLp2_[v] = 0.0f;
                mixed = reconLp2_[v];
            } else {
                float y = bqB0_ * mixed + smoothBqZ1_[v];
                smoothBqZ1_[v] = bqB1_ * mixed - bqA1_ * y + smoothBqZ2_[v];
                smoothBqZ2_[v] = bqB2_ * mixed - bqA2_ * y;
                if (std::abs(smoothBqZ1_[v]) < 1e-20f) smoothBqZ1_[v] = 0.0f;
                if (std::abs(smoothBqZ2_[v]) < 1e-20f) smoothBqZ2_[v] = 0.0f;
                mixed = y;
            }

            // Curtis CEM3379 4-pole analog VCF + VCA + Stereo Pan
            uint16_t resCv = (v < 4) ? dac.resLeft : dac.resRight;
            float vL = 0.0f, vR = 0.0f;
            cem3379_[v].process(mixed, dac.vcfCv[v], resCv, dac.vcaCv[v], dac.panCv[v], vL, vR);
            sumL += vL;
            sumR += vR;

            float vm = std::max(std::abs(vL), std::abs(vR));
            if (vm > blkVoicePeak[v]) blkVoicePeak[v] = vm;
        }

        // Scale 8-voice analog summing bus to nominal headroom before stereo BBD chorus
        sumL *= 0.42f;
        sumR *= 0.42f;

        // Dual Analog Stereo BBD Chorus driven live by $E400 relays + $E774/$E776 LFO DACs
        float chL = sumL, chR = sumR;
        chorus_.process(sumL, sumR,
                        board.chorusLeftOn(), board.chorusRightOn(),
                        dac.chorusLfoL, dac.chorusLfoR,
                        chL, chR);

        // Master Stereo Volume + Balance + Audio Mute Relay ($E778, $E77A, $E400 bit 2)
        // Note: 68000's auto-gain curve ($0E4C..$0EC6) outputs ~0..0x7FFF in $E778/$E77A
        float targetMasterL = std::min(1.6f, static_cast<float>(dac.masterVolL) * (1.0f / 22000.0f));
        float targetMasterR = std::min(1.6f, static_cast<float>(dac.masterVolR) * (1.0f / 22000.0f));
        float targetMute    = board.audioUnmuted() ? 1.0f : 0.0f;

        masterLSmooth_ += mixAlpha_ * (targetMasterL - masterLSmooth_);
        masterRSmooth_ += mixAlpha_ * (targetMasterR - masterRSmooth_);
        muteSmooth_    += mixAlpha_ * (targetMute - muteSmooth_);

        float yL = chL * masterLSmooth_ * muteSmooth_;
        float yR = chR * masterRSmooth_ * muteSmooth_;

        // DC blocker (8 Hz HPF)
        float hpL = yL - dcX1L_ + dcCoeff_ * dcY1L_;
        if (std::abs(hpL) < 1e-20f) hpL = 0.0f;
        dcX1L_ = yL; dcY1L_ = hpL;
        float hpR = yR - dcX1R_ + dcCoeff_ * dcY1R_;
        if (std::abs(hpR) < 1e-20f) hpR = 0.0f;
        dcX1R_ = yR; dcY1R_ = hpR;

        // Gentle analog output bus soft-clipping (prevents hard digital overs on 8-voice unison)
        float finalL = (hpL == 0.0f) ? 0.0f : (VsChorus::fastTanh(hpL * 0.95f) * 0.96f);
        float finalR = (hpR == 0.0f) ? 0.0f : (VsChorus::fastTanh(hpR * 0.95f) * 0.96f);

        outL[i] = finalL;
        outR[i] = finalR;

        blkPeakL = std::max(blkPeakL, std::abs(finalL));
        blkPeakR = std::max(blkPeakR, std::abs(finalR));

        // Decimate stereo mono-sum into 256-sample oscilloscope ring buffer (every 2 samples)
        if ((i & 1) == 0) {
            scopeRing_[scopePos_] = 0.5f * (finalL + finalR);
            scopePos_ = (scopePos_ + 1) & 255;
        }
    }

    // Smooth UI telemetry decay
    peakL_ = std::max(blkPeakL, peakL_ * 0.88f);
    peakR_ = std::max(blkPeakR, peakR_ * 0.88f);
    for (int v = 0; v < 8; ++v) {
        voiceLevels_[v] = std::max(blkVoicePeak[v], voiceLevels_[v] * 0.86f);
    }
}

} // namespace pvs
