#include "../emu/ProphetVsBoard.h"
#include "../src/suite/MidiOutFramer.h"
#include "../sysex/ProphetVsSysex.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace pvs;

namespace {

int gFails = 0;

void check(bool cond, const char* msg, int line) {
    if (cond)
        return;
    std::printf("FAIL (line %d): %s\n", line, msg);
    ++gFails;
}

#define CHECK(c, m) check((c), (m), __LINE__)

std::vector<uint8_t> readFileBytes(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return {};
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void writeBe32(std::vector<uint8_t>& dst, uint32_t v) {
    dst.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
    dst.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
    dst.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
    dst.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void writeLe16(std::vector<uint8_t>& dst, uint16_t v) {
    dst.push_back(static_cast<uint8_t>(v & 0xFFu));
    dst.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
}

void writeLe32(std::vector<uint8_t>& dst, uint32_t v) {
    dst.push_back(static_cast<uint8_t>(v & 0xFFu));
    dst.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
    dst.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
    dst.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
}

void writeVlq(std::vector<uint8_t>& dst, uint32_t v) {
    uint8_t buf[4]{};
    int n = 0;
    buf[n++] = static_cast<uint8_t>(v & 0x7Fu);
    while ((v >>= 7u) != 0u)
        buf[n++] = static_cast<uint8_t>((v & 0x7Fu) | 0x80u);
    while (n > 0)
        dst.push_back(buf[--n]);
}

std::vector<uint8_t> wrapInSmfWithSplitContinuation(const std::vector<uint8_t>& syx) {
    std::vector<uint8_t> trk;
    // Delta 0, F0 first half (without leading F0), delta 0, F7 continuation second half.
    const size_t split = syx.size() / 2u;
    trk.push_back(0x00u);
    trk.push_back(0xF0u);
    writeVlq(trk, static_cast<uint32_t>(split - 1u));
    trk.insert(trk.end(), syx.begin() + 1, syx.begin() + static_cast<std::ptrdiff_t>(split));

    trk.push_back(0x00u);
    trk.push_back(0xF7u);
    writeVlq(trk, static_cast<uint32_t>(syx.size() - split));
    trk.insert(trk.end(), syx.begin() + static_cast<std::ptrdiff_t>(split), syx.end());

    // End of Track meta event.
    trk.push_back(0x00u);
    trk.push_back(0xFFu);
    trk.push_back(0x2Fu);
    trk.push_back(0x00u);

    std::vector<uint8_t> smf = { 'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 'M', 'T', 'r', 'k' };
    writeBe32(smf, static_cast<uint32_t>(trk.size()));
    smf.insert(smf.end(), trk.begin(), trk.end());
    return smf;
}

std::vector<uint8_t> buildStoredZip(const std::string& filename, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> z;
    // Local file header.
    writeLe32(z, 0x04034B50u);
    writeLe16(z, 20u);
    writeLe16(z, 0u);
    writeLe16(z, 0u); // Method 0 = STORED
    writeLe16(z, 0u);
    writeLe16(z, 0u);
    writeLe32(z, 0u);
    writeLe32(z, static_cast<uint32_t>(payload.size()));
    writeLe32(z, static_cast<uint32_t>(payload.size()));
    writeLe16(z, static_cast<uint16_t>(filename.size()));
    writeLe16(z, 0u);
    z.insert(z.end(), filename.begin(), filename.end());
    z.insert(z.end(), payload.begin(), payload.end());

    const uint32_t cdStart = static_cast<uint32_t>(z.size());
    writeLe32(z, 0x02014B50u);
    writeLe16(z, 20u);
    writeLe16(z, 20u);
    writeLe16(z, 0u);
    writeLe16(z, 0u);
    writeLe16(z, 0u);
    writeLe16(z, 0u);
    writeLe32(z, 0u);
    writeLe32(z, static_cast<uint32_t>(payload.size()));
    writeLe32(z, static_cast<uint32_t>(payload.size()));
    writeLe16(z, static_cast<uint16_t>(filename.size()));
    writeLe16(z, 0u);
    writeLe16(z, 0u);
    writeLe16(z, 0u);
    writeLe16(z, 0u);
    writeLe32(z, 0u);
    writeLe32(z, 0u);
    z.insert(z.end(), filename.begin(), filename.end());

    const uint32_t cdSize = static_cast<uint32_t>(z.size()) - cdStart;
    writeLe32(z, 0x06054B50u);
    writeLe16(z, 0u);
    writeLe16(z, 0u);
    writeLe16(z, 1u);
    writeLe16(z, 1u);
    writeLe32(z, cdSize);
    writeLe32(z, cdStart);
    writeLe16(z, 0u);
    return z;
}

void testAllBundledBanksRoundTrip(const std::string& presetsDir) {
    static constexpr const char* kPatchBanks[] = {
        "sci_factory_set1_patches.syx",
        "sci_factory_rom_cart_patches.syx",
        "sci_factory_cart1_patches.syx",
        "sci_midi_set5_patches.syx",
        "sci_midi_set3_patches.syx",
        "cary_collection_patches.syx",
        "vs_keyboard_library_patches.syx",
        "christian_internal_patches.syx",
        "john_moser_patches.syx"
    };
    static constexpr const char* kWaveBanks[] = {
        "sci_factory_set1_waves.syx",
        "sci_factory_rom_cart_waves.syx",
        "sci_midi_set3_5_waves.syx",
        "cary_collection_waves.syx",
        "vs_keyboard_library_waves.syx",
        "christian_internal_waves.syx",
        "john_moser_waves.syx",
        "akwf_cc0_waves.syx"
    };

    for (const char* name : kPatchBanks) {
        const auto bytes = readFileBytes(presetsDir + "/" + name);
        CHECK(bytes.size() == kProgramBankSysexSize, name);
        std::array<uint8_t, kProgramBankBytes> bank{};
        CHECK(decodeProgramBankSysex(bytes.data(), bytes.size(), bank), "Decode 16,405 B program bank");
        const auto reencoded = encodeProgramBankSysex(bank.data());
        CHECK(reencoded == bytes, "Byte-for-byte program bank round-trip");

        ProphetVsBoard board;
        board.loadProgramBank(bank.data(), false);
        CHECK(board.verifyNvramChecksum(), "Loaded program bank updates $B808 checksum");

        // Verify single-program 169B MSB-first round-trip on slots 0, 31, 33, 99.
        for (int p : { 0, 31, 33, 99 }) {
            const auto packed = board.exportPackedProgram(p, false);
            const auto singleSyx = encodeSingleProgramSysex(p, packed.data());
            CHECK(singleSyx.size() == kSingleProgramSysexSize, "Single program SysEx is 169 B");
            int decodedProg = -1;
            std::array<uint8_t, kPackedProgramBytes> decodedPacked{};
            CHECK(decodeSingleProgramSysex(singleSyx.data(), singleSyx.size(), decodedProg, decodedPacked),
                  "Decode 169 B single program");
            CHECK(decodedProg == p && decodedPacked == packed, "169 B single program exact match");
        }
    }

    for (const char* name : kWaveBanks) {
        const auto bytes = readFileBytes(presetsDir + "/" + name);
        CHECK(bytes.size() == kWaveBankSysexSize, name);
        std::array<uint8_t, kWaveBankBytes> waves{};
        CHECK(decodeWaveBankSysex(bytes.data(), bytes.size(), waves), "Decode 12,293 B wave bank");
        const auto reencoded = encodeWaveBankSysex(waves.data());
        CHECK(reencoded == bytes, "Byte-for-byte wave bank round-trip");
    }

    // Verify clean Set 1 dump specifics (slot #31 == ELFIN, slot #33 CHIFF 1 Osc B == 32).
    const auto set1Bytes = readFileBytes(presetsDir + "/sci_factory_set1_patches.syx");
    std::array<uint8_t, kProgramBankBytes> set1Bank{};
    CHECK(decodeProgramBankSysex(set1Bytes.data(), set1Bytes.size(), set1Bank), "Decode clean Set 1");
    ProphetVsBoard board;
    board.loadProgramBank(set1Bank.data(), false);
    CHECK(board.getProgramNameInBank(0, false) == "ZENNY 1 ", "Set 1 slot #00 == ZENNY 1");
    CHECK(board.getProgramNameInBank(31, false) == "ELFIN   ", "Set 1 slot #31 == ELFIN (zero bit corruption)");
    std::array<uint8_t, 116> f33{};
    board.unpackProgramFromBank(33, false, f33);
    CHECK(board.getProgramNameInBank(33, false) == "CHIFF 1 ", "Set 1 slot #33 == CHIFF 1");
    CHECK(f33[1] == 32u, "Set 1 slot #33 Osc B Wave == 32 (not corrupted 96)");
    // Verify legacy >99 slots (12, 42, 93, 98, 99) unpack cleanly.
    for (int p : { 12, 42, 93, 98, 99 }) {
        std::array<uint8_t, 116> fp{};
        board.unpackProgramFromBank(p, false, fp);
        CHECK(board.getProgramNameInBank(p, false).size() == 8u, "Legacy Set 1 slot unpacks cleanly");
    }
}

void testFramerAndExtractors(const std::string& presetsDir) {
    const auto bankSyx = readFileBytes(presetsDir + "/sci_factory_set1_patches.syx");
    const auto waveSyx = readFileBytes(presetsDir + "/sci_factory_set1_waves.syx");

    // 1. MidiOutFramer<32768> frames both 16,405 B bank and 12,293 B wave dumps without overflow.
    suite::MidiOutFramer<32768> framer32k;
    std::vector<size_t> emittedSizes;
    auto emitCb = [&](const uint8_t*, int len, int) noexcept {
        emittedSizes.push_back(static_cast<size_t>(len));
    };
    framer32k.pushBytes(bankSyx.data(), bankSyx.size(), 0, emitCb);
    framer32k.pushBytes(waveSyx.data(), waveSyx.size(), 0, emitCb);
    CHECK(emittedSizes.size() == 2u && emittedSizes[0] == kProgramBankSysexSize && emittedSizes[1] == kWaveBankSysexSize,
          "MidiOutFramer<32768> emits full 16,405 B bank + 12,293 B wave dumps");

    // Verify default 8192-byte framer drops oversized bank dump (proves bug #3 regression guard).
    suite::MidiOutFramer<> framer8k;
    size_t droppedCount = 0;
    framer8k.pushBytes(bankSyx.data(), bankSyx.size(), 0, [&](const uint8_t*, int, int) noexcept { ++droppedCount; });
    CHECK(droppedCount == 0u, "Default 8192B framer drops 16,405 B dump, justifying <32768>");

    // 2. Combined raw .syx (Program Bank + Wave Bank in one buffer).
    std::vector<uint8_t> combined = bankSyx;
    combined.insert(combined.end(), waveSyx.begin(), waveSyx.end());
    const auto rawMsgs = extractSysexMessagesFromBytes(combined.data(), combined.size());
    DecodedSysexSummary sum;
    CHECK(decodeSysexCollection(rawMsgs, sum) && sum.hasProgramBank && sum.hasWaveBank,
          "Combined Program + Wave .syx extracts both dumps");

    // 3. SMF (.mid) extraction with F7 continuation chunks.
    const auto smf = wrapInSmfWithSplitContinuation(bankSyx);
    const auto smfMsgs = extractSysexMessagesFromBytes(smf.data(), smf.size());
    CHECK(smfMsgs.size() == 1u && smfMsgs[0] == bankSyx, "SMF .mid SysEx reassembles F0+F7 continuation verbatim");

    // 4. ZIP archive extraction (STORED).
    const auto zipBytes = buildStoredZip("combined.syx", combined);
    const auto zipMsgs = extractSysexMessagesFromBytes(zipBytes.data(), zipBytes.size());
    DecodedSysexSummary zipSum;
    CHECK(decodeSysexCollection(zipMsgs, zipSum) && zipSum.hasProgramBank && zipSum.hasWaveBank,
          "ZIP archive extracts embedded Prophet VS Program + Wave SysEx");

    // 5. Malformed / truncated / bad-nibble rejection.
    std::vector<uint8_t> badNibble = bankSyx;
    badNibble[100] = 0x10u; // Invalid nibble > 0x0F
    std::array<uint8_t, kProgramBankBytes> dummyBank{};
    CHECK(!decodeProgramBankSysex(badNibble.data(), badNibble.size(), dummyBank), "Reject bad nibble > 0x0F");
    CHECK(!decodeProgramBankSysex(bankSyx.data(), bankSyx.size() - 1u, dummyBank), "Reject truncated program bank");
    std::array<uint8_t, kWaveBankBytes> dummyWaves{};
    CHECK(!decodeWaveBankSysex(waveSyx.data(), waveSyx.size() - 1u, dummyWaves), "Reject truncated wave bank");

    const auto en = makeEnableAllMidiParamsSysex();
    CHECK(classifySysexMessage(en.data(), en.size()) == SysexMessageKind::EnableAllMidiParams,
          "Enable All MIDI Parameters F0 01 7E F7 classified");
    const auto req = makeDumpRequestSysex(0x64u);
    CHECK(classifySysexMessage(req.data(), req.size()) == SysexMessageKind::DumpRequest,
          "Dump Request F0 01 00 64 F7 classified");
}

void testCartridgeVsInternalSwitching(const std::string& presetsDir) {
    const auto set1P = readFileBytes(presetsDir + "/sci_factory_set1_patches.syx");
    const auto set1W = readFileBytes(presetsDir + "/sci_factory_set1_waves.syx");
    const auto cartP = readFileBytes(presetsDir + "/sci_factory_rom_cart_patches.syx");
    const auto cartW = readFileBytes(presetsDir + "/sci_factory_rom_cart_waves.syx");

    std::array<uint8_t, kProgramBankBytes> bInt{}, bCart{};
    std::array<uint8_t, kWaveBankBytes> wInt{}, wCart{};
    CHECK(decodeProgramBankSysex(set1P.data(), set1P.size(), bInt), "Decode Set 1 patches");
    CHECK(decodeWaveBankSysex(set1W.data(), set1W.size(), wInt), "Decode Set 1 waves");
    CHECK(decodeProgramBankSysex(cartP.data(), cartP.size(), bCart), "Decode Cart patches");
    CHECK(decodeWaveBankSysex(cartW.data(), cartW.size(), wCart), "Decode Cart waves");

    ProphetVsBoard board;
    board.loadProgramBank(bInt.data(), false);
    board.loadWaveBank(wInt.data(), false);
    board.loadProgramBank(bCart.data(), true);
    board.loadWaveBank(wCart.data(), true);

    board.setCartModeNoRom(false);
    CHECK(!board.ledCart(), "Internal mode clears Cartridge LED");
    CHECK(board.getProgramName(0) == "ZENNY 1 ", "Internal mode reads Internal NVRAM program 0");
    std::array<int16_t, 128> wInt0{}, wCart0{};
    board.getWaveformSamples(0, wInt0);

    board.setCartModeNoRom(true);
    CHECK(board.ledCart(), "Cartridge mode illuminates Cartridge LED");
    CHECK(board.getProgramName(0) == "NEWRHOAD", "Cartridge mode reads Cartridge program 0");
    CHECK(board.getCurrentProgramName() == "NEWRHOAD", "Active workRam reflects Cartridge program 0");
    board.getWaveformSamples(0, wCart0);
    CHECK(wInt0 != wCart0, "getWaveformSamples(0) switches cleanly between Internal and Cartridge User Waves");

    CHECK(computeNvramChecksum(bInt.data()) != 0u, "Non-zero $B808 word-sum checksum");
}

} // namespace

int main(int argc, char** argv) {
    const std::string presetsDir = (argc > 1) ? std::string(argv[1]) : "presets";
    testAllBundledBanksRoundTrip(presetsDir);
    testFramerAndExtractors(presetsDir);
    testCartridgeVsInternalSwitching(presetsDir);
    std::printf("test_vs_sysex: %s (%d failures)\n", gFails == 0 ? "PASS" : "FAIL", gFails);
    return gFails == 0 ? 0 : 1;
}
