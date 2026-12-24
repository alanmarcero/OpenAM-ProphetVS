#include "../dsp/Cem3379Voice.h"
#include "../dsp/ProphetVsEngine.h"
#include "../dsp/VsChorus.h"
#include "../emu/ProphetVsBoard.h"
#include "../src/suite/SafetyLimiter.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>

using namespace pvs;

static std::vector<uint8_t> readBin(const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

#define CHECK(cond, msg) do { \
    if (!(cond)) { std::printf("FAIL: %s (line %d)\n", msg, __LINE__); std::exit(1); } \
} while (0)

static double measureRmsAtFreq(Cem3379Voice& vcf, double sr, double freqHz, uint16_t cutoffDac, uint16_t resDac) {
    vcf.prepare(sr);
    constexpr double kPi = 3.14159265358979323846;
    // Settle smoothers & filter state with continuous sine phase!
    float l = 0, r = 0;
    int settleN = static_cast<int>(sr * 0.12);
    for (int i = 0; i < settleN; ++i) {
        float x = static_cast<float>(0.25 * std::sin(2.0 * kPi * freqHz * i / sr));
        vcf.process(x, cutoffDac, resDac, 65535, 32768, l, r);
    }
    double acc = 0.0;
    int n = static_cast<int>(sr * 0.06);
    for (int i = settleN; i < settleN + n; ++i) {
        float x = static_cast<float>(0.25 * std::sin(2.0 * kPi * freqHz * i / sr));
        vcf.process(x, cutoffDac, resDac, 65535, 32768, l, r);
        acc += static_cast<double>(l) * l + static_cast<double>(r) * r;
    }
    return std::sqrt(acc / n);
}

static double measureBiquadRms(const ProphetVsEngine::BiquadCoeffs& bq, double sr, double freqHz) {
    constexpr double kPi = 3.14159265358979323846;
    float z1 = 0.0f, z2 = 0.0f;
    const int settleN = static_cast<int>(sr * 0.05);
    const int measN = static_cast<int>(sr * 0.05);
    for (int i = 0; i < settleN; ++i) {
        const float x = static_cast<float>(0.5 * std::sin(2.0 * kPi * freqHz * i / sr));
        (void)ProphetVsEngine::processReconBiquad(bq, x, z1, z2);
    }
    double acc = 0.0;
    for (int i = settleN; i < settleN + measN; ++i) {
        const float x = static_cast<float>(0.5 * std::sin(2.0 * kPi * freqHz * i / sr));
        const float y = ProphetVsEngine::processReconBiquad(bq, x, z1, z2);
        acc += static_cast<double>(y) * y;
    }
    return std::sqrt(acc / measN);
}

static std::pair<uint16_t, uint16_t> osStereoBalDac(int32_t d1, int32_t balSigned) {
    // Exact OS r1.2 $0EA6..$0EC6 formula: D0 = (2 * D1 * bal) >> 16; R = D1 + D0; L = D1 - D0.
    const int32_t d0 = (2 * d1 * balSigned) >> 16;
    const uint16_t r = static_cast<uint16_t>(std::clamp(d1 + d0, 0, 65535));
    const uint16_t l = static_cast<uint16_t>(std::clamp(d1 - d0, 0, 65535));
    return { l, r };
}

static std::pair<double, double> measureEngineGain(ProphetVsEngine& eng, ProphetVsBoard& board,
                                                   uint16_t volL, uint16_t volR) {
    board.write16(0xFFE778u, volL);
    board.write16(0xFFE77Au, volR);
    std::vector<float> bufL(256), bufR(256);
    for (int b = 0; b < 10; ++b)
        eng.renderBlock(board, bufL.data(), bufR.data(), 256);
    double accL = 0.0, accR = 0.0;
    constexpr int kMeasBlocks = 8;
    for (int b = 0; b < kMeasBlocks; ++b) {
        eng.renderBlock(board, bufL.data(), bufR.data(), 256);
        for (int i = 0; i < 256; ++i) {
            CHECK(std::isfinite(bufL[i]) && std::isfinite(bufR[i]), "Engine output finite");
            CHECK(std::abs(bufL[i]) < 1.0f && std::abs(bufR[i]) < 1.0f, "Engine output bounded < 1.0");
            accL += static_cast<double>(bufL[i]) * bufL[i];
            accR += static_cast<double>(bufR[i]) * bufR[i];
        }
    }
    const double n = static_cast<double>(kMeasBlocks * 256);
    return { std::sqrt(accL / n), std::sqrt(accR / n) };
}

int main() {
    // 1. CEM3379 4-pole slope (-24 dB/oct) & sample-rate invariance (44.1 / 48 / 96 kHz)
    double prevGain400 = -1.0;
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        Cem3379Voice v;
        // Mid cutoff (~800 Hz): cutoffDac ~ 34500 -> 24 * 770^(0.526) ~ 792 Hz
        uint16_t cut = 34500;
        double gPass = measureRmsAtFreq(v, sr, 120.0, cut, 0);
        double gOct1 = measureRmsAtFreq(v, sr, 3200.0, cut, 0);
        double gOct2 = measureRmsAtFreq(v, sr, 6400.0, cut, 0);
        double slopeDb = 20.0 * std::log10((gOct2 + 1e-12) / (gOct1 + 1e-12));
        std::printf("CEM3379 @ %.0f Hz: passRMS=%.4f, 3.2k->6.4k slope = %.2f dB/oct\n", sr, gPass, slopeDb);
        CHECK(slopeDb < -21.5 && slopeDb > -26.5, "CEM3379 4-pole -24 dB/oct rolloff");
        if (prevGain400 > 0.0) {
            double diffDb = std::abs(20.0 * std::log10(gPass / prevGain400));
            CHECK(diffDb < 0.25, "CEM3379 multi-sample-rate invariance < 0.25 dB");
        }
        prevGain400 = gPass;
    }

    // 2. CEM3379 high-resonance stability & stereo pan law
    {
        Cem3379Voice v;
        v.prepare(48000.0);
        float l = 0, r = 0, pk = 0;
        for (int i = 0; i < 8000; ++i) {
            float imp = (i == 1000) ? 0.5f : 0.0f;
            v.process(imp, 38000, 65535, 65535, 32768, l, r);
            CHECK(std::isfinite(l) && std::isfinite(r), "CEM3379 finite at max resonance");
            if (i > 4000) pk = std::max(pk, std::abs(l));
        }
        std::printf("CEM3379 Res=65535 sustained self-osc peak: %.4f\n", pk);
        CHECK(pk > 0.05f && pk < 2.0f, "CEM3379 clean sustained self-oscillation at max resonance");

        // Pan law: Left (0), Center (32768), Right (65535)
        float ll, lr, cl, cr, rl, rr;
        v.prepare(48000.0);
        for (int i = 0; i < 4000; ++i) v.process(0.5f, 65535, 0, 65535, 0, ll, lr);
        for (int i = 0; i < 4000; ++i) v.process(0.5f, 65535, 0, 65535, 32768, cl, cr);
        for (int i = 0; i < 4000; ++i) v.process(0.5f, 65535, 0, 65535, 65535, rl, rr);
        std::printf("CEM3379 Pan: L=(%.3f,%.3f) C=(%.3f,%.3f) R=(%.3f,%.3f)\n", ll, lr, cl, cr, rl, rr);
        CHECK(std::abs(ll) > 0.3f && std::abs(lr) < 0.01f, "Pan full Left");
        CHECK(std::abs(cl - cr) < 0.02f, "Pan Center balanced");
        CHECK(std::abs(rr) > 0.3f && std::abs(rl) < 0.01f, "Pan full Right");
        float ql, qr;
        for (int i = 0; i < 4000; ++i) v.process(0.5f, 65535, 0, 65535, 16384, ql, qr);
        std::printf("CEM3379 Pan: quarter=(%.3f,%.3f) C/L=%.3f (L+R)/L at C=%.3f\n", ql, qr, cl / ll, (cl + cr) / ll);
        CHECK(std::abs(cl / ll - 0.5f) < 0.005f && std::abs((cl + cr) / ll - 1.0f) < 0.005f && std::abs(ql / qr - 3.0f) < 0.02f,
              "CEM3379 pan: complementary linear gains, half of maximum at center");
        CHECK(std::abs(cl - 0.334f) < 0.003f, "CEM3379 pan: sqrt(2) make-up keeps the centered level");

        // Smooth CEM3379 VCA release tail on abrupt 65535 -> 0 DAC step (Amp R4 = 0)
        v.prepare(48000.0);
        constexpr double kTwoPi440 = 2.0 * 3.14159265358979323846 * 440.0 / 48000.0;
        int smp = 0;
        while (smp < 2400) {
            v.process(static_cast<float>(0.5 * std::sin(kTwoPi440 * smp)), 65535, 0, 65535, 32768, l, r);
            ++smp;
        }
        double relFirst = 0.0, relLast = 0.0, relPrev = -1.0, relMaxDrop = 0.0;
        int relQuietWins = 0;
        bool relCliff = false;
        int w = 0;
        while (w < 30) {
            double sq = 0.0;
            int k = 0;
            while (k < 480) {
                const float x = static_cast<float>(0.5 * std::sin(kTwoPi440 * smp));
                v.process(x, 65535, 0, 0, 32768, l, r);
                sq += 0.5 * (double(l) * l + double(r) * r);
                ++smp;
                ++k;
            }
            const double wrms = std::sqrt(sq / 480.0);
            if (w == 0) relFirst = wrms;
            relLast = wrms;
            if (wrms > 1.5e-6 && wrms < 5.0e-4) ++relQuietWins;
            if (relPrev > 0.0126 && wrms < 1.5e-5) relCliff = true;
            if (relPrev > 0.0 && wrms > 1.5e-5)
                relMaxDrop = std::max(relMaxDrop, 20.0 * std::log10(relPrev / wrms));
            relPrev = wrms;
            ++w;
        }
        std::printf("CEM3379 fast release: first=%.4f last=%.7f maxDrop=%.2f dB quietWins=%d\n",
                    relFirst, relLast, relMaxDrop, relQuietWins);
        CHECK(relFirst > 0.08 && !relCliff && relMaxDrop < 10.0 && relQuietWins >= 2 && relLast < 1.0e-6,
              "CEM3379 VCA release glides smoothly through <-66 dB tail to silence");
    }

    // 3. Dual Analog BBD Chorus stereo decorrelation & bypass unity
    {
        VsChorus ch;
        ch.prepare(48000.0);
        constexpr double kPi = 3.14159265358979323846;
        double diffAcc = 0.0, lAcc = 0.0, rAcc = 0.0;
        // Measure over 1 full LFO cycle (1.0 Hz = 48000 samples) so comb peaks average evenly
        for (int i = 0; i < 56000; ++i) {
            float x = static_cast<float>(0.4 * std::sin(2.0 * kPi * 330.0 * i / 48000.0));
            uint16_t lfo = static_cast<uint16_t>(32768 + 26000 * std::sin(2.0 * kPi * 1.0 * i / 48000.0));
            float oL = 0, oR = 0;
            ch.process(x, x, true, true, lfo, lfo, oL, oR);
            if (i >= 8000) {
                diffAcc += (oL - oR) * (oL - oR);
                lAcc += oL * oL;
                rAcc += oR * oR;
            }
        }
        double stereoSep = std::sqrt(diffAcc / 48000.0);
        double balDb = std::abs(10.0 * std::log10((lAcc + 1e-12) / (rAcc + 1e-12)));
        std::printf("VsChorus stereo width RMS=%.4f, L/R balance=%.3f dB\n", stereoSep, balDb);
        CHECK(stereoSep > 0.05 && balDb < 0.15, "Dual BBD Chorus stereo widening & balance");
    }

    // 4. Full hardware integration checks with real Prophet VS v1.2 ROM
    auto msb = readBin("roms/PROPHET VS 12 [Most Significant Bit].BIN");
    auto lsb = readBin("roms/PROPHET VS 12 [Least Significant Bit].BIN");
    if (!msb.empty() && !lsb.empty()) {
        ProphetVsBoard board;
        CHECK(board.loadRomSplit(msb.data(), msb.size(), lsb.data(), lsb.size()), "Load v1.2 ROM");
        board.reset(true);
        board.bootToReady();

        // Check Joystick 4 corners sum to 0xFFFF in live CEM5510 DAC registers!
        board.selectProgram(30); // VECT LAB (static center mix env)
        board.stepCycles(1600000);
        board.keyboardNoteOn(60, 100);
        const float corners[4][2] = { {-1, 0}, {0, 1}, {1, 0}, {0, -1} };
        for (int c = 0; c < 4; ++c) {
            board.setJoystick(corners[c][0], corners[c][1]);
            board.stepCycles(800000);
            uint32_t sum = 0;
            for (int o = 0; o < 4; ++o) sum += board.dac().mixGain[0][o];
            std::printf("Joystick corner %d (%.0f,%.0f): mix=[%u,%u,%u,%u] sum=%u\n",
                        c, corners[c][0], corners[c][1],
                        board.dac().mixGain[0][0], board.dac().mixGain[0][1],
                        board.dac().mixGain[0][2], board.dac().mixGain[0][3], sum);
            CHECK(sum == 65535u, "CEM5510 vector weights sum identically to 65535");
        }

        // pvs-01 (live OS r1.2): verify $E778/$E77A actually exceed 35200 on hard pan at masterVol=0.92 and 1.0
        board.selectProgram(31); // INIT VS (full sustain VCA so auto-gain stays at 1.0)
        board.stepCycles(1600000);
        board.keyboardNoteOn(60, 100);
        board.stepCycles(800000);
        for (float mv : { 0.92f, 1.0f }) {
            board.setMasterVolume(mv);
            board.setStereoBalance(0.0f);
            board.stepCycles(800000);
            const uint16_t cL = board.dac().masterVolL;
            const uint16_t cR = board.dac().masterVolR;
            board.setStereoBalance(-1.0f);
            board.stepCycles(800000);
            const uint16_t lPan = board.dac().masterVolL;
            board.setStereoBalance(1.0f);
            board.stepCycles(800000);
            const uint16_t rPan = board.dac().masterVolR;
            std::printf("OS r1.2 masterVol=%.2f DAC: center=(%u,%u) hardL=%u hardR=%u\n", mv, cL, cR, lPan, rPan);
            CHECK(lPan > 50000u && rPan > 50000u, "OS r1.2 drives $E778/$E77A well above legacy 35200 clamp");
            const double boostL = 20.0 * std::log10(static_cast<double>(lPan) / std::max(1u, static_cast<unsigned>(cL)));
            const double boostR = 20.0 * std::log10(static_cast<double>(rPan) / std::max(1u, static_cast<unsigned>(cR)));
            CHECK(std::abs(boostL - 6.02) < 0.15 && std::abs(boostR - 6.02) < 0.15,
                  "OS r1.2 hard pan DAC gain is +6.02 dB over center");
        }
        board.keyboardNoteOff(60);

        // Check Data Entry slider updates Filter Cutoff on real 68000 firmware!
        board.tapButton(ButtonId::FilterCutoff, 35);
        board.stepCycles(800000);
        board.setDataSlider(0.15f);
        board.stepCycles(800000);
        int cutLow = board.workRamByte(0xC00C);
        board.setDataSlider(0.92f);
        board.stepCycles(800000);
        int cutHigh = board.workRamByte(0xC00C);
        std::printf("Data Entry Slider -> 68000 Cutoff: low=%d, high=%d (LCD: '%s')\n",
                    cutLow, cutHigh, board.lcd().getLineAscii(0).c_str());
        CHECK(cutLow < 30 && cutHigh > 75, "Data Entry slider drives live 68000 parameter editing");

        // Check Chorus L/R toggles & Split/Double & Arpeggiator LEDs!
        bool prevChorL = board.ledChorusL();
        board.tapButton(ButtonId::ChorusLeft, 35);
        board.stepCycles(800000);
        CHECK(board.ledChorusL() != prevChorL, "Chorus Left button toggles hardware LED & relay");

        board.tapButton(ButtonId::ArpOn, 35);
        board.stepCycles(800000);
        CHECK(board.ledArpOn(), "Arp On button illuminates hardware ARP ON LED");

        // Check Sustain pedal emits MIDI CC 64 via MC6850 ACIA
        (void)board.drainMidiOut();
        board.setSustainPedal(true);
        board.stepCycles(800000);
        auto midiOut = board.drainMidiOut();
        bool foundCc64 = false;
        for (size_t i = 0; i + 2 < midiOut.size(); ++i) {
            if ((midiOut[i] & 0xF0) == 0xB0 && midiOut[i + 1] == 64 && midiOut[i + 2] == 127) foundCc64 = true;
        }
        std::printf("Sustain Pedal MIDI TX bytes=%zu foundCC64=%d\n", midiOut.size(), foundCc64);
        CHECK(foundCc64, "Sustain pedal emits authentic MIDI CC 64=127 via MC6850 ACIA");

        // pvs-02 (live OS r1.2 contract): draining queued Program Change before restoreEditBuffer preserves edits
        board.selectProgram(0);
        board.stepCycles(800000);
        const uint8_t storedCut = board.workRamByte(0xC00C);
        const uint8_t editedCut = static_cast<uint8_t>((storedCut + 23) % 100);
        auto editBuf = board.captureEditBuffer();
        editBuf[0x0C] = editedCut;
        // Reproducing the old bug: enqueue PC, overwrite immediately without stepping -> OS r1.2 clobbers $C00C
        board.selectProgram(0);
        board.restoreEditBuffer(editBuf);
        board.stepCycles(800000);
        CHECK(board.workRamByte(0xC00C) == storedCut,
              "Confirm OS r1.2 $3CA8 overwrites un-drained restoreEditBuffer");
        // Fixed sequence: enqueue PC, step/drain, then restoreEditBuffer -> edit survives subsequent execution
        board.selectProgram(0);
        while (board.pendingMidiRxCount() > 0) board.stepCycles(4096);
        board.stepCycles(800000);
        board.restoreEditBuffer(editBuf);
        board.stepCycles(800000);
        CHECK(board.workRamByte(0xC00C) == editedCut,
              "Draining queued Program Change before restoreEditBuffer preserves edited parameter");

        CHECK(board.cpu().illegalCount == 0, "Zero illegal 68000 instructions");
    }

    // 5. Regression checks: CEM3379 (1-G) stability, overdrive bounds, VsChorus unprepared, renderBlock null
    {
        for (double sr : { 44100.0, 48000.0, 96000.0 }) {
            Cem3379Voice v;
            v.prepare(sr);
            float l = 0, r = 0;
            for (int i = 0; i < 2000; ++i) v.process(0.0f, 58000, 48000, 65535, 32768, l, r);
            v.process(0.5f, 58000, 48000, 65535, 32768, l, r);
            float tailPk = 0.0f;
            for (int i = 0; i < 12000; ++i) {
                v.process(0.0f, 58000, 48000, 65535, 32768, l, r);
                if (i > 6000) tailPk = std::max(tailPk, std::abs(l));
            }
            CHECK(tailPk < 1e-4f, "CEM3379 must not prematurely self-oscillate at high cutoff with k < 4");
        }

        Cem3379Voice vExt;
        vExt.prepare(48000.0);
        for (int i = 0; i < 4000; ++i) {
            float l = 0, r = 0;
            vExt.process((i & 1) ? 100.0f : -100.0f, 65535, 65535, 65535, 32768, l, r);
            CHECK(std::isfinite(l) && std::isfinite(r) && std::abs(l) < 10.0f, "CEM3379 bounded under extreme overdrive");
        }

        VsChorus unprep;
        float uL = 0, uR = 0;
        unprep.process(0.25f, -0.5f, true, true, 32768, 32768, uL, uR);
        CHECK(uL == 0.25f && uR == -0.5f, "VsChorus passes dry safely before prepare()");

        ProphetVsBoard dummyBoard;
        ProphetVsEngine dummyEng;
        dummyEng.renderBlock(dummyBoard, nullptr, nullptr, 0);
        dummyEng.renderBlock(dummyBoard, nullptr, nullptr, 64);
    }

    // 6. pvs-01: Master stereo balance pan boost (+6.02 dB preserved, no premature 1.6f clamp)
    {
        std::vector<uint8_t> stubRom(ProphetVsBoard::kRomSize, 0);
        stubRom[0] = 0xFF; stubRom[1] = 0xFF; stubRom[2] = 0xD0; stubRom[3] = 0x00;
        stubRom[4] = 0x00; stubRom[5] = 0x00; stubRom[6] = 0x01; stubRom[7] = 0x00;
        stubRom[0x0100] = 0x60; stubRom[0x0101] = 0xFE; // BRA.S -2 idle loop (IRQs masked)

        ProphetVsBoard board;
        CHECK(board.loadRomInterleaved(stubRom.data(), stubRom.size()), "Load minimal stub ROM");
        board.reset(false);
        board.write16(0xFFE400u, 0x0C00u); // unmuted, chorus OFF

        // Load low-amplitude 128-sample sine into I-625 chip 0 bank 0 table 0 (linear region below tanh)
        constexpr double kPi = 3.14159265358979323846;
        for (int i = 0; i < 128; ++i) {
            const int s12 = static_cast<int>(std::lround(48.0 * std::sin(2.0 * kPi * i / 128.0)));
            const uint16_t u12 = static_cast<uint16_t>(s12 & 0x0FFFu);
            board.write16(0x016000u, static_cast<uint16_t>(0x8200u | i)); // hi byte addr
            board.write8(0xFFE801u, static_cast<uint8_t>((u12 >> 4) & 0xFFu));
            board.write16(0x016000u, static_cast<uint16_t>(0x8000u | i)); // lo nibble addr
            board.write8(0xFFE801u, static_cast<uint8_t>((u12 & 0x0Fu) << 4));
        }
        board.write16(0x016000u, 0x4000u);  // bank 0, oct 0, wave mode
        board.write16(0x016002u, 10000u);   // ~595 Hz @ 31.25 kHz
        board.write16(0xFFE700u, 65535u);   // voice 0 osc A mix gain = 1.0
        board.write16(0xFFE740u, 65535u);   // voice 0 VCA = 1.0
        board.write16(0xFFE750u, 65535u);   // voice 0 VCF wide open
        board.write16(0xFFE760u, 32768u);   // voice 0 pan center
        board.write16(0xFFE770u, 0u);       // res = 0

        ProphetVsEngine eng;
        eng.prepare(48000.0);

        for (int32_t d1 : { 30197, 32767 }) {
            const auto [cL, cR] = osStereoBalDac(d1, 0);
            const auto [lPanL, lPanR] = osStereoBalDac(d1, -32767);
            const auto [rPanL, rPanR] = osStereoBalDac(d1, 32767);
            const auto [gcL, gcR] = measureEngineGain(eng, board, cL, cR);
            const auto [glL, glR] = measureEngineGain(eng, board, lPanL, lPanR);
            const auto [grL, grR] = measureEngineGain(eng, board, rPanL, rPanR);
            const double boostLDb = 20.0 * std::log10(glL / gcL);
            const double boostRDb = 20.0 * std::log10(grR / gcR);
            std::printf("Master D1=%d: centerRMS=(%.5f,%.5f) hardPanBoost=(%+.2f,%+.2f) dB\n",
                        d1, gcL, gcR, boostLDb, boostRDb);
            CHECK(std::abs(boostLDb - 6.02) < 0.1 && std::abs(boostRDb - 6.02) < 0.1,
                  "pvs-01: hard-pan gain matches +6.02 dB (+/-0.1 dB) relative to center");
            CHECK(glR < 1e-5 && grL < 1e-5, "pvs-01: opposite channel muted on hard pan");
        }

        // Full-scale safety check at D1=32767 hard-pan L/R
        for (int i = 0; i < 128; ++i) {
            const int s12 = static_cast<int>(std::lround(2047.0 * std::sin(2.0 * kPi * i / 128.0)));
            const uint16_t u12 = static_cast<uint16_t>(s12 & 0x0FFFu);
            board.write16(0x016000u, static_cast<uint16_t>(0x8200u | i));
            board.write8(0xFFE801u, static_cast<uint8_t>((u12 >> 4) & 0xFFu));
            board.write16(0x016000u, static_cast<uint16_t>(0x8000u | i));
            board.write8(0xFFE801u, static_cast<uint8_t>((u12 & 0x0Fu) << 4));
        }
        (void)measureEngineGain(eng, board, 65534u, 0u);
        (void)measureEngineGain(eng, board, 0u, 65534u);
    }

    // 7. pvs-03: I-625 Wave #127 LFSR 13-bit stepping (period 65535, low autocorrelation, flat PSD)
    {
        constexpr int kPeriod = 65535;
        std::vector<uint8_t> seen(65536, 0);
        std::vector<double> xs(kPeriod);
        uint16_t state = 0xACE1u;
        double sum = 0.0;
        for (int i = 0; i < kPeriod; ++i) {
            CHECK(state != 0u && seen[state] == 0u, "pvs-03: LFSR visits unique non-zero states");
            seen[state] = 1u;
            state = ProphetVsEngine::advanceNoiseLfsr(state);
            const double x = static_cast<double>(static_cast<int>(state & 0x0FFFu) - 2048) / 2048.0;
            xs[static_cast<size_t>(i)] = x;
            sum += x;
        }
        CHECK(state == 0xACE1u, "pvs-03: LFSR preserves full 65,535-sample period");

        const double mean = sum / kPeriod;
        double var = 0.0;
        for (double x : xs) var += (x - mean) * (x - mean);
        var /= kPeriod;
        for (int k = 1; k <= 4; ++k) {
            double cov = 0.0;
            for (int i = 0; i < kPeriod; ++i)
                cov += (xs[static_cast<size_t>(i)] - mean) * (xs[static_cast<size_t>((i + k) % kPeriod)] - mean);
            const double rk = cov / (kPeriod * var);
            std::printf("LFSR lag r[%d] = %+.5f\n", k, rk);
            CHECK(std::abs(rk) < 0.015, "pvs-03: LFSR lag autocorrelation |r[k]| < 0.015");
        }

        // Exact Wiener-Khinchin PSD from autocorrelation lags (1..64) gives exact full-period LF/HF tilt.
        constexpr double kPi = 3.14159265358979323846;
        std::vector<double> rLag(65, 1.0);
        for (int k = 1; k <= 64; ++k) {
            double cov = 0.0;
            for (int i = 0; i < kPeriod; ++i)
                cov += (xs[static_cast<size_t>(i)] - mean) * (xs[static_cast<size_t>((i + k) % kPeriod)] - mean);
            rLag[static_cast<size_t>(k)] = cov / (kPeriod * var);
        }
        auto psdDb = [&](double freqHz) {
            double s = 1.0;
            const double w = 2.0 * kPi * freqHz / 31250.0;
            for (int k = 1; k <= 64; ++k)
                s += 2.0 * rLag[static_cast<size_t>(k)] * std::cos(w * k);
            return 10.0 * std::log10(std::max(1e-12, s));
        };
        const double lfDb = psdDb(100.0);
        const double hfDb = psdDb(15500.0);
        const double tiltDb = lfDb - hfDb;
        std::printf("LFSR PSD: 100Hz=%+.3f dB, 15.5kHz=%+.3f dB, tilt=%+.3f dB\n", lfDb, hfDb, tiltDb);
        CHECK(std::abs(tiltDb) < 0.25, "pvs-03: LFSR LF-to-HF spectral tilt within +/-0.25 dB");
    }

    // 8. pvs-04: authenticDac_ bilinear 2-pole Butterworth post-DAC LPF invariance (44.1 / 48 / 96 kHz)
    {
        for (double sr : { 44100.0, 48000.0, 96000.0 }) {
            const auto bq = ProphetVsEngine::makeButterworthLpf(std::min(13800.0, sr * 0.42), sr);
            const double gRef = measureBiquadRms(bq, sr, 100.0);
            const double gTarget = gRef * 0.7071067811865475; // -3.0103 dB
            double lo = 8000.0, hi = 18000.0;
            for (int it = 0; it < 20; ++it) {
                const double mid = 0.5 * (lo + hi);
                if (measureBiquadRms(bq, sr, mid) > gTarget) lo = mid;
                else hi = mid;
            }
            const double fcMeas = 0.5 * (lo + hi);
            const double attenNyqDb = 20.0 * std::log10(measureBiquadRms(bq, sr, 15625.0) / gRef);
            std::printf("Recon LPF @ %.0f Hz: -3dB=%.1f Hz, 15.625kHz=%+.2f dB\n", sr, fcMeas, attenNyqDb);
            CHECK(std::abs(fcMeas - 13800.0) <= 100.0,
                  "pvs-04: Butterworth recon LPF holds 13.8 kHz (+/-100 Hz) across sample rates");
            CHECK(attenNyqDb < -4.0 && attenNyqDb > -7.0,
                  "pvs-04: Butterworth 15.625 kHz attenuation matches expected range");
        }
    }

    // 9. SoftClip passes a -6 dBFS sine unchanged and holds a +6 dBFS sine under the ceiling
    {
        suite::SafetyLimiter lim;
        lim.prepare(48000.0);
        lim.setMode(suite::SafetyLimiter::Mode::SoftClip);
        std::vector<float> quiet(4800), loud(4800);
        for (size_t i = 0; i < quiet.size(); ++i) {
            quiet[i] = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 1000.0 * static_cast<double>(i) / 48000.0));
            loud[i] = 4.0f * quiet[i];
        }
        const std::vector<float> quietIn = quiet;
        lim.process(quiet.data(), quiet.data(), static_cast<int>(quiet.size()));
        lim.process(loud.data(), loud.data(), static_cast<int>(loud.size()));
        float maxChange = 0.0f, loudPeak = 0.0f;
        for (size_t i = 0; i < quiet.size(); ++i) {
            maxChange = std::max(maxChange, std::abs(quiet[i] - quietIn[i]));
            loudPeak = std::max(loudPeak, std::abs(loud[i]));
        }
        std::printf("SoftClip: -6 dBFS max change=%.6f, +6 dBFS peak=%.4f\n", maxChange, loudPeak);
        CHECK(maxChange == 0.0f && loudPeak <= std::pow(10.0f, lim.ceilingDb() * 0.05f),
              "SoftClip passes -6 dBFS unchanged and stays under the ceiling");
    }

    std::printf("PASS: test_vs_circuits — all analog circuit & 68000 integration tests passed!\n");
    return 0;
}
