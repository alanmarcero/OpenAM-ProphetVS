#include "../dsp/Cem3379Voice.h"
#include "../dsp/ProphetVsEngine.h"
#include "../dsp/VsChorus.h"
#include "../emu/ProphetVsBoard.h"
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

    std::printf("PASS: test_vs_circuits — all analog circuit & 68000 integration tests passed!\n");
    return 0;
}
