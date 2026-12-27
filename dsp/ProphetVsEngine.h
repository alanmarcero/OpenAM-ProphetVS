#pragma once
#include "../emu/ProphetVsBoard.h"
#include "Cem3379Voice.h"
#include "VsChorus.h"
#include <array>
#include <cstdint>

namespace pvs {

// Full hardware-driven Prophet VS hybrid audio engine:
//   - Steps the 8.000 MHz MC68000 CPU & motherboard in lockstep with host audio
//   - Runs 4x I-625 custom digital oscillator chips @ 31.25 kHz / voice
//     (19-bit phase accumulators, 12-bit signed Wave RAM, 4 octave tables, LFSR noise)
//   - Runs 4x CEM5510 vector mixers (32 smoothed S&H channels)
//   - Runs 8x Curtis CEM3379 4-pole analog VCF + VCA + stereo panners
//   - Runs Dual Analog Stereo BBD Chorus & Master Auto-Gain VCA
class ProphetVsEngine {
public:
    ProphetVsEngine();

    void prepare(double sampleRate);
    void resetAudio();
    void primeFromBoard(const ProphetVsBoard& board) noexcept;

    // Render `numSamples` stereo float frames directly from live emulated silicon.
    void renderBlock(ProphetVsBoard& board, float* outL, float* outR, int numSamples);

    // Optional DAC mode: true = authentic 31.25 kHz zero-order-hold 12-bit I-625 + analog recon LPF,
    // false = linearly interpolated 12-bit wavetable readout (smoother ultra-highs).
    void setAuthenticDacMode(bool authentic) { authenticDac_ = authentic; }
    bool authenticDacMode() const { return authenticDac_; }

    struct BiquadCoeffs {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    };

    // Pure helpers for I-625 noise stepping and post-CEM5510 Butterworth reconstruction LPF.
    static uint16_t advanceNoiseLfsr(uint16_t state) noexcept;
    static BiquadCoeffs makeButterworthLpf(double fc, double sampleRate) noexcept;
    static float processReconBiquad(const BiquadCoeffs& c, float x, float& z1, float& z2) noexcept;

    // Live audio telemetry for UI oscilloscope & voice meters
    const std::array<float, 8>& voiceLevels() const { return voiceLevels_; }
    float outputPeakL() const { return peakL_; }
    float outputPeakR() const { return peakR_; }
    const std::array<float, 256>& scopeBuffer() const { return scopeRing_; }
    int scopeWritePos() const { return scopePos_; }

private:
    void stepI625Clock(const ProphetVsBoard& board);

    double sampleRate_ = 48000.0;
    double cpuCyclesPerSample_ = 8000000.0 / 48000.0;
    double cpuCycleAccum_ = 0.0;

    // 31,250 Hz hardware voice-DAC clock accumulator
    double voiceTicksPerSample_ = 31250.0 / 48000.0;
    double voiceTickAccum_ = 0.0;

    bool authenticDac_ = true;

    // 8 voices x 4 oscillators I-625 phase accumulators (19-bit), LFSRs & 4-sample history
    std::array<std::array<uint32_t, 4>, 8> phase_{};
    std::array<std::array<uint16_t, 4>, 8> lfsr_{};
    std::array<std::array<std::array<float, 4>, 4>, 8> oscHist_{};
    std::array<std::array<float, 4>, 8> oscBoxcar_{};
    double invVoiceTicksPerSample_ = 48000.0 / 31250.0;

    // 4x CEM5510 vector mixer gain smoothers + post-DAC Butterworth reconstruction LPF per voice
    std::array<std::array<float, 4>, 8> mixSmooth_{};
    std::array<float, 8> smoothBqZ1_{};
    std::array<float, 8> smoothBqZ2_{};
    float mixAlpha_ = 0.01f;
    float gateRelAlpha_ = 0.0005f;
    BiquadCoeffs reconBq_{};
    BiquadCoeffs smoothBq_{};

    // 8x Curtis CEM3379 analog voice chips
    std::array<Cem3379Voice, 8> cem3379_{};

    // Dual analog BBD chorus
    VsChorus chorus_{};

    // Master VCA smoothers + DC blocker
    float masterLSmooth_ = 0.0f;
    float masterRSmooth_ = 0.0f;
    float muteSmooth_ = 0.0f;
    float dcX1L_ = 0.0f, dcY1L_ = 0.0f;
    float dcX1R_ = 0.0f, dcY1R_ = 0.0f;
    float dcCoeff_ = 0.999f;

    // Telemetry
    std::array<float, 8> voiceLevels_{};
    float peakL_ = 0.0f;
    float peakR_ = 0.0f;
    std::array<float, 256> scopeRing_{};
    int scopePos_ = 0;
};

} // namespace pvs
