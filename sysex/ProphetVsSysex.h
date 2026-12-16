#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pvs {

inline constexpr size_t kPackedProgramBytes = 82;
inline constexpr size_t kProgramCount = 100;
inline constexpr size_t kProgramBankBytes = kPackedProgramBytes * kProgramCount; // 8,200 B
inline constexpr size_t kUserWaveCount = 32;
inline constexpr size_t kBytesPerWave = 192;
inline constexpr size_t kWaveBankBytes = kUserWaveCount * kBytesPerWave; // 6,144 B

inline constexpr size_t kSingleProgramSysexSize = 169; // F0 01 0A <prog> <164 nibbles> F7
inline constexpr size_t kProgramBankSysexSize = 16405; // F0 01 0A 64 <16400 nibbles> F7
inline constexpr size_t kWaveBankSysexSize = 12293;    // F0 01 0A 7F <12288 nibbles> F7
inline constexpr size_t kMaxZipUncompressedBytes = 16u * 1024u * 1024u;

enum class SysexMessageKind : uint8_t {
    Unknown = 0,
    SingleProgram,
    AllPrograms,
    AllWaves,
    DumpRequest,
    EnableAllMidiParams
};

struct DecodedSysexSummary {
    bool hasProgramBank = false;
    bool hasWaveBank = false;
    std::array<uint8_t, kProgramBankBytes> programBank{};
    std::array<uint8_t, kWaveBankBytes> waveBank{};
    std::vector<std::pair<int, std::array<uint8_t, kPackedProgramBytes>>> singlePrograms;
    std::vector<std::vector<uint8_t>> rawOtherMessages;
};

SysexMessageKind classifySysexMessage(const uint8_t* data, size_t len) noexcept;

std::array<uint8_t, kSingleProgramSysexSize> encodeSingleProgramSysex(
    int prog0to99, const uint8_t* packed82) noexcept;

bool decodeSingleProgramSysex(
    const uint8_t* data, size_t len, int& progOut,
    std::array<uint8_t, kPackedProgramBytes>& packedOut) noexcept;

std::vector<uint8_t> encodeProgramBankSysex(const uint8_t* bank8200);

bool decodeProgramBankSysex(
    const uint8_t* data, size_t len,
    std::array<uint8_t, kProgramBankBytes>& bankOut) noexcept;

std::vector<uint8_t> encodeWaveBankSysex(const uint8_t* waves6144);

bool decodeWaveBankSysex(
    const uint8_t* data, size_t len,
    std::array<uint8_t, kWaveBankBytes>& wavesOut) noexcept;

std::array<uint8_t, 5> makeDumpRequestSysex(uint8_t target) noexcept;
std::array<uint8_t, 4> makeEnableAllMidiParamsSysex() noexcept;

uint16_t computeNvramChecksum(const uint8_t* bank8200) noexcept;

std::vector<std::vector<uint8_t>> extractSysexMessagesFromBytes(const uint8_t* data, size_t len);
std::vector<std::vector<uint8_t>> extractSysexMessagesFromZip(const uint8_t* zipData, size_t zipLen);

bool decodeSysexCollection(
    const std::vector<std::vector<uint8_t>>& messages,
    DecodedSysexSummary& out);

} // namespace pvs
