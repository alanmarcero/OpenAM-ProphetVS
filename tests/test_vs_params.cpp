#include "../emu/ProphetVsBoard.h"
#include "../src/ProphetVsParams.h"

#include <array>
#include <cstdio>
#include <set>
#include <string>

using namespace pvsparams;

namespace {

int gFails = 0;

void check(bool cond, const char* msg, int line) {
    if (cond)
        return;
    std::printf("FAIL (line %d): %s\n", line, msg);
    ++gFails;
}

#define CHECK(c, m) check((c), (m), __LINE__)

void testCatalogUniquenessAndOffsets() {
    const auto& specs = allParams();
    CHECK(specs.size() == kParamCount, "All 143 synthesis & routing parameters registered");

    std::set<std::string> seenIds;
    std::set<uint16_t> seenNrpns;
    std::set<uint16_t> seenWorkRamSlots; // (offset << 4) | (bitIndex + 1)

    for (size_t i = 0; i < specs.size(); ++i) {
        const auto& s = specs[i];
        CHECK(static_cast<size_t>(s.id) == i, "ParamId enum matches table index");
        CHECK(s.apvtsId != nullptr && s.apvtsId[0] != '\0', "Non-empty apvtsId");
        CHECK(seenIds.insert(s.apvtsId).second, "Unique apvtsId");
        CHECK(seenNrpns.insert(s.nrpn).second, "Unique NRPN address");
        CHECK(indexForNrpn(s.nrpn) == static_cast<int>(i), "indexForNrpn round-trips");
        CHECK(s.workRamOffset < kEditBufferBytes, "Work RAM offset within 116-byte edit buffer");
        const uint16_t slotKey = static_cast<uint16_t>((uint16_t(s.workRamOffset) << 4u) | uint16_t(s.bitIndex + 1));
        CHECK(seenWorkRamSlots.insert(slotKey).second, "Unique (workRamOffset, bitIndex)");
        CHECK(s.minVal <= s.defaultVal && s.defaultVal <= s.maxVal, "Default within [min, max]");
        CHECK(s.minVal < s.maxVal, "Non-degenerate range");
        CHECK(!formatValue(s, s.minVal).empty() && !formatValue(s, s.maxVal).empty(), "Non-empty formatValue");
    }

    // Verified critical OS r1.2 offsets.
    CHECK(spec(ParamId::OscAWave).workRamOffset == 0x00 && spec(ParamId::OscAWave).nrpn == 0x0000, "Osc A Wave == 0x0000");
    CHECK(spec(ParamId::OscDWave).workRamOffset == 0x03 && spec(ParamId::OscDWave).nrpn == 0x0003, "Osc D Wave == 0x0003");
    CHECK(spec(ParamId::UnisonDetune).workRamOffset == 0x40 && spec(ParamId::UnisonDetune).nrpn == 0x0040 && spec(ParamId::UnisonDetune).maxVal == 7,
          "Unison Detune == 0x0040 (0..7)");
    CHECK(spec(ParamId::Glide).workRamOffset == 0x41 && spec(ParamId::Glide).nrpn == 0x0041 && spec(ParamId::Glide).maxVal == 99,
          "Glide == 0x0041 (0..99)");
    CHECK(spec(ParamId::ProgramVol).workRamOffset == 0x45 && spec(ParamId::ProgramVol).nrpn == 0x0045 && spec(ParamId::ProgramVol).maxVal == 99,
          "Program Volume == 0x0045 (0..99)");
    CHECK(spec(ParamId::ModPresChorusDepth).nrpn == 0x012E && spec(ParamId::ModPresChorusDepth).workRamOffset == 0x6A && spec(ParamId::ModPresChorusDepth).bitIndex == 6,
          "Pressure 15th bit (bit 14) == 0x012E ($C06A bit 6)");
    CHECK(spec(ParamId::ModWhlChorusDepth).nrpn == 0x0162 && spec(ParamId::ModWhlChorusDepth).workRamOffset == 0x73 && spec(ParamId::ModWhlChorusDepth).bitIndex == 2,
          "Mod Wheel bit 2 == 0x0162 ($C073 bit 2)");
    CHECK(spec(ParamId::SplitPoint).stockNrpnNoOp && spec(ParamId::ArpRate).stockNrpnNoOp,
          "SplitPoint (0x003C) and ArpRate (0x0056) flagged as stock OS r1.2 no-ops");
}

void testScaledNrpnExactRoundTrip() {
    const auto& specs = allParams();
    for (const auto& s : specs) {
        for (int v = s.minVal; v <= s.maxVal; ++v) {
            const uint8_t d2 = encodeNrpnDataByte(s, v);
            const int decoded = decodeNrpnDataByte(s, d2);
            if (decoded != v) {
                std::printf("NRPN ROUND-TRIP MISMATCH: %s (0x%04X) v=%d -> d2=0x%02X -> %d\n",
                            s.apvtsId, s.nrpn, v, d2, decoded);
                ++gFails;
                break;
            }
            const auto msg = encodeNrpnMessage(s, v, 3u);
            CHECK(msg[0] == 0xB3u && msg[1] == 98u, "Reversed order byte 0: CC 98 (NRPN LSB)");
            CHECK(msg[3] == 0xB3u && msg[4] == 99u, "Reversed order byte 3: CC 99 (NRPN MSB)");
            CHECK(msg[6] == 0xB3u && msg[7] == 38u, "Reversed order byte 6: CC 38 (Data LSB)");
            CHECK(msg[9] == 0xB3u && msg[10] == 6u, "Reversed order byte 9: CC 6 (Data MSB)");
            const uint8_t reconD2 = static_cast<uint8_t>((msg[11] << 1u) | ((msg[8] >> 6u) & 1u));
            CHECK(reconD2 == d2, "CC 38 + CC 6 reconstruct exact d2 byte");
        }
    }

    // Mandatory OS r1.2 $5132 bounds guard (MSB == 0 must clamp LSB <= 0x65).
    CHECK(isSafeNrpnAddress(0x00u, 0x65u), "MSB 0 LSB 0x65 is safe");
    CHECK(!isSafeNrpnAddress(0x00u, 0x66u), "MSB 0 LSB 0x66 rejected by bounds guard");
    CHECK(!isSafeNrpnAddress(0x00u, 0x7Fu), "MSB 0 LSB 0x7F rejected by bounds guard");
    CHECK(isSafeNrpnAddress(0x01u, 0x2Eu), "MSB 1 LSB 0x2E (Pressure bit 14) is safe");
    CHECK(!isSafeNrpnAddress(0x01u, 0x2Fu), "MSB 1 LSB 0x2F out-of-range rejected");
}

void testWorkRamAndCuratedModMatrix() {
    // Work-RAM read/write round-trip across every parameter including signed & mod bits.
    std::array<uint8_t, kEditBufferBytes> ram{};
    for (const auto& s : allParams()) {
        writeParamToWorkRam(s, ram.data(), s.minVal);
        CHECK(readParamFromWorkRam(s, ram.data()) == s.minVal, "Work-RAM round-trip at minVal");
        writeParamToWorkRam(s, ram.data(), s.maxVal);
        CHECK(readParamFromWorkRam(s, ram.data()) == s.maxVal, "Work-RAM round-trip at maxVal");
        writeParamToWorkRam(s, ram.data(), s.defaultVal);
        CHECK(readParamFromWorkRam(s, ram.data()) == s.defaultVal, "Work-RAM round-trip at defaultVal");
    }

    // Verify Bug #8 fix in ProphetVsBoard::populateCuratedVectorBank().
    pvs::ProphetVsBoard board;
    board.populateCuratedVectorBank();
    std::array<uint8_t, 116> f{};
    board.unpackProgramFromBank(0, false, f);
    CHECK(f[0x67] == 0x0Fu, "Curated bank: LFO1 -> Freq A-D (0x67 == 0x0F)");
    CHECK(f[0x6B] == 0x00u, "Curated bank: Pressure lo-byte clean (0x6B == 0x00, no accidental Velocity bug)");
    CHECK(f[0x6D] == 0x01u, "Curated bank: Velocity -> Filter Env (0x6D == 0x01)");
    CHECK(f[0x6F] == 0x01u, "Curated bank: Keyboard -> Filter Cutoff (0x6F == 0x01)");
    CHECK(f[0x73] == 0x01u, "Curated bank: ModWheel -> LFO1 Amt (0x73 == 0x01)");
    CHECK(isRoutingCellActive(f.data(), 0, 0), "Routing cell LFO1->Freq active");
    CHECK(!isRoutingCellActive(f.data(), 2, 1), "Routing cell Pressure->Filter inactive");
    CHECK(isRoutingCellActive(f.data(), 3, 1), "Routing cell Velocity->Filter active");
    CHECK(isRoutingCellActive(f.data(), 4, 1), "Routing cell Keyboard->Filter active");
    CHECK(isRoutingCellActive(f.data(), 6, 3), "Routing cell ModWheel->LFO active");

    // Verify Bug #4 fix: lcdBacklightOn() active-high on $E400 bit 11.
    CHECK(board.lcdBacklightOn(), "EL LCD backlight defaults ON ($E400 bit 11 == 1)");
}

void testOsLcdLabels() {
    const auto labels = [](ParamId id) {
        std::string out;
        for (int v = spec(id).minVal; v <= spec(id).maxVal; ++v)
            out += formatValue(spec(id), v) + " ";
        return out;
    };
    CHECK(labels(ParamId::Lfo1Shape) == "TRI SQR SAW RAMP RND ", "LFO shapes follow ROM $1A6A");
    CHECK(labels(ParamId::ArpMode) == "NORM LATCH EXTND ", "Arp modes follow ROM $1DE9");
    CHECK(labels(ParamId::ArpScan) == "UP DOWN UP/DN ASGN REV RND ", "Arp scans follow ROM $1E08");
    CHECK(labels(ParamId::ArpSplit) == "OFF RGHT LEFT DUAL ", "Arp splits follow ROM $1E3C");
    CHECK(labels(ParamId::ArpVoicing) == "MONO POLY ", "Arp voicing follows ROM $1E33");
    CHECK(formatValue(spec(ParamId::ArpRate), 0) == "EXT", "Arp rate 0 is the external clock");
}

void testSplitPointKey() {
    const auto& s = spec(ParamId::SplitPoint);
    std::array<uint8_t, kEditBufferBytes> ram{};
    ram[s.workRamOffset] = 61; // VS Factory Set 1 split programs
    CHECK(readParamFromWorkRam(s, ram.data()) == 61
          && formatValue(s, 0) == "C1"
          && formatValue(s, 35) == "C1"
          && formatValue(s, 36) == "C1"
          && formatValue(s, 61) == "C#3"
          && formatValue(s, 96) == "C6",
          "Split Point reads $C03C and clamps MIDI 0..36 to C1 as OS r1.2 $2B68 does");
}

void testLinkProgramNrpnNeedsSplitOrDouble() {
    const auto& link = spec(ParamId::LinkProgram);
    const auto ramInMode = [](int kbMode) {
        std::array<uint8_t, kEditBufferBytes> ram{};
        writeParamToWorkRam(spec(ParamId::KbMode), ram.data(), kbMode);
        return ram;
    };
    CHECK(!shouldSendNrpn(link, ramInMode(0).data()), "Single mode writes Link Program to RAM, not as an NRPN");
    CHECK(shouldSendNrpn(link, ramInMode(1).data()), "Split mode sends Link Program as an NRPN");
    CHECK(shouldSendNrpn(link, ramInMode(2).data()), "Double mode sends Link Program as an NRPN");
}

} // namespace

int main() {
    testCatalogUniquenessAndOffsets();
    testScaledNrpnExactRoundTrip();
    testWorkRamAndCuratedModMatrix();
    testOsLcdLabels();
    testSplitPointKey();
    testLinkProgramNrpnNeedsSplitOrDouble();
    std::printf("test_vs_params: %s (%d failures)\n", gFails == 0 ? "PASS" : "FAIL", gFails);
    return gFails == 0 ? 0 : 1;
}
