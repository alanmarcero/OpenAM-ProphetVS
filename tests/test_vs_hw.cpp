#include "../dsp/ProphetVsEngine.h"
#include "../emu/ProphetVsBoard.h"
#include <chrono>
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

// Estimate fundamental frequency using autocorrelation / zero-crossing on clean sine
static double measureZeroCrossingFreq(const std::vector<float>& buf, double sr, size_t start, size_t count) {
    int crossings = 0;
    double firstPos = -1.0, lastPos = -1.0;
    for (size_t i = start + 1; i < start + count && i < buf.size(); ++i) {
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) {
            double frac = -buf[i - 1] / (buf[i] - buf[i - 1]);
            double pos = static_cast<double>(i - 1) + frac;
            if (firstPos < 0.0) firstPos = pos;
            lastPos = pos;
            ++crossings;
        }
    }
    if (crossings < 4 || lastPos <= firstPos) return 0.0;
    return static_cast<double>(crossings - 1) * sr / (lastPos - firstPos);
}

int main() {
    auto msb = readBin("roms/PROPHET VS 12 [Most Significant Bit].BIN");
    auto lsb = readBin("roms/PROPHET VS 12 [Least Significant Bit].BIN");
    if (msb.empty() || lsb.empty()) {
        std::printf("SKIP: Prophet VS v1.2 ROMs not found in roms/\n");
        return 0;
    }

    ProphetVsBoard board;
    CHECK(board.loadRomSplit(msb.data(), msb.size(), lsb.data(), lsb.size()), "Load v1.2 High/Low EPROMs");

    board.reset(true);
    // Run briefly to observe splash screen!
    board.stepCycles(400000);
    std::string splash0 = board.lcd().getLineAscii(0);
    std::string splash1 = board.lcd().getLineAscii(1);
    std::printf("Boot Splash LCD:\n  |%s|\n  |%s|\n", splash0.c_str(), splash1.c_str());
    CHECK(splash0.find("PROPHET VS") != std::string::npos, "Splash shows PROPHET VS");
    CHECK(splash1.find("r1.2") != std::string::npos, "Splash shows r1.2");

    // Finish boot to ready state
    board.bootToReady();
    std::string ready0 = board.lcd().getLineAscii(0);
    std::string ready1 = board.lcd().getLineAscii(1);
    std::printf("Ready LCD (unmuted=%d 7seg=%d%d chorus=%d/%d illegal=%llu):\n  |%s|\n  |%s|\n",
                board.audioUnmuted(), board.sevenSegLeftDigit(), board.sevenSegRightDigit(),
                board.chorusLeftOn(), board.chorusRightOn(),
                static_cast<unsigned long long>(board.cpu().illegalCount),
                ready0.c_str(), ready1.c_str());
    CHECK(board.audioUnmuted(), "Audio unmute relay energized after boot");
    CHECK(board.cpu().illegalCount == 0, "Zero illegal 68000 instructions during boot");
    CHECK(ready0.find("VECTOR 1") != std::string::npos || ready1.find("VECTOR 1") != std::string::npos,
          "Ready LCD shows Program 00 VECTOR 1");

    // Verify I-625 Wave RAM loaded by the 68000 firmware
    int nonZeroWaveSamples = 0;
    for (int c = 0; c < 4; ++c) {
        for (int s = 0; s < 512; ++s) {
            if (board.i625()[c].wave12[s] != 0) ++nonZeroWaveSamples;
        }
    }
    std::printf("I-625 Wave RAM non-zero samples (4 chips): %d / 2048\n", nonZeroWaveSamples);
    CHECK(nonZeroWaveSamples > 1500, "68000 uploaded 12-bit wave tables into all 4 I-625 chips");

    // Test front-panel button tap: FILTER CUTOFF
    board.tapButton(ButtonId::FilterCutoff, 35);
    board.stepCycles(800000); // 100 ms
    std::string cut0 = board.lcd().getLineAscii(0);
    std::string cut1 = board.lcd().getLineAscii(1);
    std::printf("After FilterCutoff button:\n  |%s|\n  |%s|\n", cut0.c_str(), cut1.c_str());
    CHECK(cut0.find("CUTOFF") != std::string::npos, "Front-panel FilterCutoff button responds on LCD");

    // Test pure A4 (440.00 Hz) tuning on Init Patch (Program 31 = Wave 32 Cosine at corner A, Cutoff=99, Chorus=OFF!)
    ProphetVsEngine engine;
    const double sr = 48000.0;
    engine.prepare(sr);

    board.selectProgram(31); // INIT VS (Waves 32,33,34,35, Cutoff=99, Res=0, Chorus=OFF)
    std::vector<float> bufL(512), bufR(512);
    for (int b = 0; b < 25; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);

    // Move Joystick to pure Osc A (-1, 0) or corner so we isolate Wave 32 (Cosine) — let's check corners!
    // Wait: test corners (-1,0) vs (0,1) — on Init Patch Wave 32 is Cosine! Let's check mixGain[0] after note on.
    board.setJoystick(-1.0f, 0.0f);
    for (int b = 0; b < 10; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);

    // Send MIDI Note On A4 (MIDI 69, vel 110) via 6850 ACIA
    uint8_t noteOn[3] = { 0x90, 69, 110 };
    board.sendMidiIn(noteOn, 3);

    std::vector<float> recL;
    recL.reserve(24000);
    for (int b = 0; b < 40; ++b) {
        engine.renderBlock(board, bufL.data(), bufR.data(), 512);
        recL.insert(recL.end(), bufL.begin(), bufL.end());
    }

    float maxPk = 0.0f;
    for (float s : recL) maxPk = std::max(maxPk, std::abs(s));
    std::printf("A4 (MIDI 69) on INIT VS: peak=%.4f, I625[0].v0 freqInc=%u ctrl=0x%04X, VCA=%u, VCF=%u, Mix=[%u,%u,%u,%u]\n",
                maxPk, board.i625()[0].voices[0].freqInc, board.i625()[0].voices[0].ctrl,
                board.dac().vcaCv[0], board.dac().vcfCv[0],
                board.dac().mixGain[0][0], board.dac().mixGain[0][1],
                board.dac().mixGain[0][2], board.dac().mixGain[0][3]);
    CHECK(maxPk > 0.05f && maxPk < 0.99f, "Clean audible A4 waveform output");

    double fMeasured = measureZeroCrossingFreq(recL, sr, 4096, 12000);
    double centsErr = 1200.0 * std::log2(fMeasured / 440.0);
    std::printf("Measured A4 frequency = %.3f Hz (error = %+.2f cents)\n", fMeasured, centsErr);
    CHECK(std::abs(centsErr) < 2.0, "A4 pitch accuracy within +/-2 cents of 440.00 Hz");

    uint8_t noteOff[3] = { 0x80, 69, 0 };
    board.sendMidiIn(noteOff, 3);
    for (int b = 0; b < 20; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);

    // Verify smooth 10 ms RMS release tails on live 68000 ROM for fast (Prog 31 INIT VS) & medium (Prog 0) release
    {
        const int relProgs[2] = { 31, 0 };
        const int relWinCounts[2] = { 35, 160 };
        std::vector<float> winL(480), winR(480);
        int pi = 0;
        while (pi < 2) {
            board.selectProgram(relProgs[pi]);
            int settle = 0;
            while (settle < 20) {
                engine.renderBlock(board, winL.data(), winR.data(), 480);
                ++settle;
            }
            board.keyboardNoteOn(60, 110);
            int hold = 0;
            while (hold < 25) {
                engine.renderBlock(board, winL.data(), winR.data(), 480);
                ++hold;
            }
            board.keyboardNoteOff(60);
            double firstRms = 0.0, lastRms = 0.0, prevRms = -1.0, maxDropDb = 0.0;
            int quietWins = 0;
            bool cliff = false;
            int w = 0;
            while (w < relWinCounts[pi]) {
                engine.renderBlock(board, winL.data(), winR.data(), 480);
                double sq = 0.0;
                int s = 0;
                while (s < 480) {
                    sq += 0.5 * (double(winL[size_t(s)]) * winL[size_t(s)] + double(winR[size_t(s)]) * winR[size_t(s)]);
                    ++s;
                }
                const double wrms = std::sqrt(sq / 480.0);
                if (w == 0) firstRms = wrms;
                lastRms = wrms;
                if (wrms > 1.5e-6 && wrms < 5.0e-4) ++quietWins;
                if (prevRms > 0.0126 && wrms < 1.5e-5) cliff = true;
                if (prevRms > 0.0 && wrms > 1.5e-5)
                    maxDropDb = std::max(maxDropDb, 20.0 * std::log10(prevRms / wrms));
                prevRms = wrms;
                ++w;
            }
            std::printf("Prophet VS Prog %d release: first=%.4f last=%.7f maxDrop=%.2f dB quietWins=%d\n",
                        relProgs[pi], firstRms, lastRms, maxDropDb, quietWins);
            CHECK(firstRms > 0.02 && !cliff && maxDropDb < 18.0 && quietWins >= 2 && lastRms < 1.5e-5,
                  "Prophet VS 68000 + CEM3379 release fades smoothly through <-66 dB tail to silence");
            ++pi;
        }
    }

    // Test all 32 curated patches: load via Program Change, play C-maj9 chord via 68B01 Keyboard, verify audio!
    int okPatches = 0;
    float worstPeak = 0.0f;
    for (int p = 0; p < 32; ++p) {
        board.selectProgram(p);
        for (int b = 0; b < 12; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);
        board.setJoystick(0.0f, 0.0f);
        const int chord[] = { 48, 55, 59, 62, 64 };
        for (int n : chord) board.keyboardNoteOn(n, 100);
        float pk = 0.0f;
        bool bad = false;
        for (int b = 0; b < 28; ++b) {
            engine.renderBlock(board, bufL.data(), bufR.data(), 512);
            for (int i = 0; i < 512; ++i) {
                if (!std::isfinite(bufL[i]) || !std::isfinite(bufR[i])) bad = true;
                pk = std::max(pk, std::max(std::abs(bufL[i]), std::abs(bufR[i])));
            }
        }
        for (int n : chord) board.keyboardNoteOff(n);
        for (int b = 0; b < 10; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);
        if (bad || pk <= 0.02f || pk > 1.0f) {
            std::printf("  Patch %02d ('%s') curProg=%d unmute=%d bad=%d pk=%.5f exc=%llu(vec=%d pc=0x%06X) ill=%llu(op=0x%04X pc=0x%06X)\n",
                        p, board.getProgramName(p).c_str(), board.currentProgram(), board.audioUnmuted(), bad, pk,
                        static_cast<unsigned long long>(board.cpu().exceptionCount),
                        board.cpu().lastExceptionVec, board.cpu().lastExceptionPc,
                        static_cast<unsigned long long>(board.cpu().illegalCount),
                        board.cpu().lastIllegalOp, board.cpu().lastIllegalPc);
            std::printf("    VCA=[%u,%u,%u,%u,%u,%u,%u,%u] master=%u/%u\n",
                        board.dac().vcaCv[0], board.dac().vcaCv[1], board.dac().vcaCv[2], board.dac().vcaCv[3],
                        board.dac().vcaCv[4], board.dac().vcaCv[5], board.dac().vcaCv[6], board.dac().vcaCv[7],
                        board.dac().masterVolL, board.dac().masterVolR);
            std::printf("    PC trace:");
            for (int t = 0; t < 16; ++t) {
                std::printf(" %06X", board.cpu().pcTrace[(board.cpu().pcTraceIdx + t) & 15]);
            }
            std::printf("\n");
            std::printf("    LCD: |%s| / |%s|\n", board.lcd().getLineAscii(0).c_str(), board.lcd().getLineAscii(1).c_str());
        }
        CHECK(!bad && pk > 0.02f && pk <= 1.0f, "Curated patch produces clean finite stereo audio");
        worstPeak = std::max(worstPeak, pk);
        ++okPatches;
    }
    std::printf("Verified %d / 32 curated Prophet VS patches (maxPeak=%.4f, 0 NaN/clipping)!\n", okPatches, worstPeak);

    // Dense turbo MIDI must not overflow the firmware's 256-byte receive ring and lose note-offs.
    board.setTurboMidi(true);
    board.selectProgram(0);
    for (int b = 0; b < 12; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);
    std::vector<uint8_t> burst;
    for (int n = 48; n < 64; ++n) burst.insert(burst.end(), { 0x90, static_cast<uint8_t>(n), 100 });
    for (int i = 0; i < 64; ++i) burst.insert(burst.end(), { 0xB0, 1, static_cast<uint8_t>(i * 2), 0xE0, 0, static_cast<uint8_t>(i * 2) });
    for (int n = 48; n < 64; ++n) burst.insert(burst.end(), { 0x80, static_cast<uint8_t>(n), 0 });
    burst.insert(burst.end(), { 0xE0, 0, 64, 0xB0, 1, 0 });
    board.sendMidiIn(burst.data(), burst.size());
    for (int b = 0; b < 100; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);
    for (int n = 36; n < 96; ++n) {
        const uint8_t legato[6] = { 0x90, static_cast<uint8_t>(n), 100, 0x80, static_cast<uint8_t>(n - 1), 0 };
        board.sendMidiIn(legato, sizeof(legato));
        engine.renderBlock(board, bufL.data(), bufR.data(), 29);
    }
    const uint8_t lastOff[3] = { 0x80, 95, 0 };
    board.sendMidiIn(lastOff, sizeof(lastOff));
    for (int b = 0; b < 300; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);
    float tailPk = 0.0f;
    for (int b = 0; b < 50; ++b) {
        engine.renderBlock(board, bufL.data(), bufR.data(), 512);
        for (int i = 0; i < 512; ++i) tailPk = std::max(tailPk, std::max(std::abs(bufL[i]), std::abs(bufR[i])));
    }
    std::printf("Dense turbo MIDI release tail peak = %.6f\n", tailPk);
    CHECK(tailPk < 1e-4f, "Dense turbo MIDI leaves no stuck note");

    // Benchmark full-load 8-voice chord CPU usage (1.0 second of 48 kHz stereo audio)
    board.selectProgram(0);
    for (int b = 0; b < 12; ++b) engine.renderBlock(board, bufL.data(), bufR.data(), 512);
    for (int n : { 48, 52, 55, 59, 62, 64, 67, 71 }) board.keyboardNoteOn(n, 105);
    auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < 94; ++b) { // 94 * 512 = 48128 samples (~1.003 sec)
        engine.renderBlock(board, bufL.data(), bufR.data(), 512);
    }
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::printf("8-voice full-load benchmark (1.0s @ 48kHz): %.1f ms (%.1f%% single-core, %.1fx realtime)\n",
                ms, ms * 0.1, 1000.0 / ms);
    CHECK(board.cpu().illegalCount == 0, "Zero illegal 68000 opcodes across entire test suite");

    std::printf("PASS: test_vs_hw — Prophet VS v1.2 hardware silicon verified!\n");
    return 0;
}
