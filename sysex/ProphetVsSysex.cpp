#include "ProphetVsSysex.h"

#include <algorithm>
#include <cstring>

namespace pvs {

namespace {

bool isSciProphetVsHeader(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len < 5)
        return false;
    return data[0] == 0xF0u && data[1] == 0x01u && data[2] == 0x0Au && data[len - 1] == 0xF7u;
}

bool decodeNibblesMsbFirst(const uint8_t* nibs, size_t byteCount, uint8_t* out) noexcept {
    if (nibs == nullptr || out == nullptr)
        return false;
    for (size_t i = 0; i < byteCount; ++i) {
        const uint8_t hi = nibs[i * 2u];
        const uint8_t lo = nibs[i * 2u + 1u];
        if (hi > 0x0Fu || lo > 0x0Fu)
            return false;
        out[i] = static_cast<uint8_t>((hi << 4u) | lo);
    }
    return true;
}

void encodeNibblesMsbFirst(const uint8_t* src, size_t byteCount, uint8_t* dst) noexcept {
    for (size_t i = 0; i < byteCount; ++i) {
        dst[i * 2u] = static_cast<uint8_t>((src[i] >> 4u) & 0x0Fu);
        dst[i * 2u + 1u] = static_cast<uint8_t>(src[i] & 0x0Fu);
    }
}

uint16_t readLe16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(uint16_t(p[0]) | (uint16_t(p[1]) << 8u));
}

uint32_t readLe32(const uint8_t* p) noexcept {
    return uint32_t(p[0])
         | (uint32_t(p[1]) << 8u)
         | (uint32_t(p[2]) << 16u)
         | (uint32_t(p[3]) << 24u);
}

uint32_t readBe32(const uint8_t* p) noexcept {
    return (uint32_t(p[0]) << 24u)
         | (uint32_t(p[1]) << 16u)
         | (uint32_t(p[2]) << 8u)
         | uint32_t(p[3]);
}

bool readVlq(const uint8_t* data, size_t end, size_t& pos, uint32_t& valOut) noexcept {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        if (pos >= end)
            return false;
        const uint8_t b = data[pos++];
        v = (v << 7u) | uint32_t(b & 0x7Fu);
        if ((b & 0x80u) == 0u) {
            valOut = v;
            return true;
        }
    }
    return false;
}

// Minimal RFC 1951 raw DEFLATE decoder for pure C++17 ZIP extraction (zero external libs).
struct BitReader {
    const uint8_t* src = nullptr;
    size_t len = 0;
    size_t bytePos = 0;
    uint32_t bitBuf = 0;
    int bitCount = 0;

    bool ensure(int n) noexcept {
        while (bitCount < n) {
            if (bytePos >= len)
                return false;
            bitBuf |= static_cast<uint32_t>(src[bytePos++]) << bitCount;
            bitCount += 8;
        }
        return true;
    }

    bool readBits(int n, uint32_t& out) noexcept {
        if (n == 0) {
            out = 0;
            return true;
        }
        if (!ensure(n))
            return false;
        out = bitBuf & ((1u << n) - 1u);
        bitBuf >>= n;
        bitCount -= n;
        return true;
    }

    void alignByte() noexcept {
        const int drop = bitCount & 7;
        bitBuf >>= drop;
        bitCount -= drop;
    }
};

struct HuffTable {
    static constexpr int kMaxBits = 15;
    std::array<uint16_t, kMaxBits + 1> count{};
    std::array<uint16_t, 320> symbols{};

    bool build(const uint8_t* lengths, int numSyms) noexcept {
        count.fill(0);
        for (int i = 0; i < numSyms; ++i) {
            if (lengths[i] > kMaxBits)
                return false;
            ++count[lengths[i]];
        }
        if (count[0] == numSyms)
            return true;

        int left = 1;
        for (int b = 1; b <= kMaxBits; ++b) {
            left = (left << 1) - int(count[b]);
            if (left < 0)
                return false;
        }

        std::array<uint16_t, kMaxBits + 1> offsets{};
        for (int b = 1; b < kMaxBits; ++b)
            offsets[b + 1] = static_cast<uint16_t>(offsets[b] + count[b]);

        for (int s = 0; s < numSyms; ++s) {
            const uint8_t l = lengths[s];
            if (l != 0)
                symbols[offsets[l]++] = static_cast<uint16_t>(s);
        }
        return true;
    }

    bool decode(BitReader& br, int& symOut) const noexcept {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            uint32_t bit = 0;
            if (!br.readBits(1, bit))
                return false;
            code |= int(bit);
            const int cnt = int(count[len]);
            if (code - cnt < first) {
                symOut = int(symbols[static_cast<size_t>(index + (code - first))]);
                return true;
            }
            index += cnt;
            first = (first + cnt) << 1;
            code <<= 1;
        }
        return false;
    }
};

bool decodeHuffmanBlock(BitReader& br, const HuffTable& litLen, const HuffTable& distTab,
                        std::vector<uint8_t>& out, size_t maxBytes) {
    static constexpr uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    for (;;) {
        int sym = 0;
        if (!litLen.decode(br, sym))
            return false;
        if (sym < 256) {
            if (out.size() >= maxBytes)
                return false;
            out.push_back(static_cast<uint8_t>(sym));
            continue;
        }
        if (sym == 256)
            return true;

        const int lenIdx = sym - 257;
        if (lenIdx < 0 || lenIdx >= 29)
            return false;
        uint32_t extra = 0;
        if (!br.readBits(kLenExtra[lenIdx], extra))
            return false;
        const size_t copyLen = static_cast<size_t>(kLenBase[lenIdx]) + extra;

        int distSym = 0;
        if (!distTab.decode(br, distSym) || distSym < 0 || distSym >= 30)
            return false;
        uint32_t distExtra = 0;
        if (!br.readBits(kDistExtra[distSym], distExtra))
            return false;
        const size_t dist = static_cast<size_t>(kDistBase[distSym]) + distExtra;
        if (dist == 0 || dist > out.size() || out.size() + copyLen > maxBytes)
            return false;

        for (size_t i = 0; i < copyLen; ++i)
            out.push_back(out[out.size() - dist]);
    }
}

bool inflateRawDeflate(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, size_t maxBytes) {
    BitReader br{ src, srcLen, 0, 0, 0 };
    uint32_t isFinal = 0;
    while (isFinal == 0u) {
        uint32_t btype = 0;
        if (!br.readBits(1, isFinal) || !br.readBits(2, btype))
            return false;

        if (btype == 0u) {
            br.alignByte();
            uint32_t lenLo = 0;
            uint32_t nlen = 0;
            if (!br.readBits(16, lenLo) || !br.readBits(16, nlen))
                return false;
            if ((lenLo ^ 0xFFFFu) != nlen)
                return false;
            if (out.size() + lenLo > maxBytes || br.bytePos + lenLo > br.len)
                return false;
            out.insert(out.end(), br.src + br.bytePos, br.src + br.bytePos + lenLo);
            br.bytePos += lenLo;
            continue;
        }

        if (btype == 1u) {
            std::array<uint8_t, 288> litLens{};
            for (int i = 0; i <= 143; ++i) litLens[static_cast<size_t>(i)] = 8;
            for (int i = 144; i <= 255; ++i) litLens[static_cast<size_t>(i)] = 9;
            for (int i = 256; i <= 279; ++i) litLens[static_cast<size_t>(i)] = 7;
            for (int i = 280; i <= 287; ++i) litLens[static_cast<size_t>(i)] = 8;
            std::array<uint8_t, 32> distLens{};
            distLens.fill(5);
            HuffTable lt, dt;
            if (!lt.build(litLens.data(), 288) || !dt.build(distLens.data(), 32))
                return false;
            if (!decodeHuffmanBlock(br, lt, dt, out, maxBytes))
                return false;
            continue;
        }

        if (btype != 2u)
            return false;

        uint32_t hlit = 0, hdist = 0, hclen = 0;
        if (!br.readBits(5, hlit) || !br.readBits(5, hdist) || !br.readBits(4, hclen))
            return false;
        const int numLit = int(hlit) + 257;
        const int numDist = int(hdist) + 1;
        const int numCode = int(hclen) + 4;
        if (numLit > 286 || numDist > 30)
            return false;

        static constexpr uint8_t kOrder[19] = {
            16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
        };
        std::array<uint8_t, 19> codeLens{};
        for (int i = 0; i < numCode; ++i) {
            uint32_t v = 0;
            if (!br.readBits(3, v))
                return false;
            codeLens[kOrder[i]] = static_cast<uint8_t>(v);
        }
        HuffTable codeTab;
        if (!codeTab.build(codeLens.data(), 19))
            return false;

        std::array<uint8_t, 320> allLens{};
        int idx = 0;
        const int total = numLit + numDist;
        while (idx < total) {
            int sym = 0;
            if (!codeTab.decode(br, sym))
                return false;
            if (sym < 16) {
                allLens[static_cast<size_t>(idx++)] = static_cast<uint8_t>(sym);
                continue;
            }
            uint8_t repeatVal = 0;
            uint32_t extra = 0;
            int repeatCount = 0;
            if (sym == 16) {
                if (idx == 0 || !br.readBits(2, extra))
                    return false;
                repeatVal = allLens[static_cast<size_t>(idx - 1)];
                repeatCount = 3 + int(extra);
            }
            if (sym == 17) {
                if (!br.readBits(3, extra))
                    return false;
                repeatCount = 3 + int(extra);
            }
            if (sym == 18) {
                if (!br.readBits(7, extra))
                    return false;
                repeatCount = 11 + int(extra);
            }
            if (repeatCount == 0 || idx + repeatCount > total)
                return false;
            for (int r = 0; r < repeatCount; ++r)
                allLens[static_cast<size_t>(idx++)] = repeatVal;
        }

        HuffTable lt, dt;
        if (!lt.build(allLens.data(), numLit) || !dt.build(allLens.data() + numLit, numDist))
            return false;
        if (!decodeHuffmanBlock(br, lt, dt, out, maxBytes))
            return false;
    }
    return true;
}

void extractRawSysexChunks(const uint8_t* data, size_t len, std::vector<std::vector<uint8_t>>& out) {
    size_t i = 0;
    while (i < len) {
        if (data[i] != 0xF0u) {
            ++i;
            continue;
        }
        const size_t start = i++;
        while (i < len && data[i] != 0xF7u && (data[i] & 0x80u) == 0u)
            ++i;
        if (i < len && data[i] == 0xF7u) {
            ++i;
            out.emplace_back(data + start, data + i);
        }
    }
}

void extractSmfSysexChunks(const uint8_t* data, size_t len, std::vector<std::vector<uint8_t>>& out) {
    if (len < 14 || std::memcmp(data, "MThd", 4) != 0)
        return;
    const uint32_t hdrLen = readBe32(data + 4);
    size_t pos = 8u + static_cast<size_t>(hdrLen);
    while (pos + 8u <= len) {
        if (std::memcmp(data + pos, "MTrk", 4) != 0)
            return;
        const uint32_t trkLen = readBe32(data + pos + 4);
        pos += 8u;
        const size_t end = std::min(len, pos + static_cast<size_t>(trkLen));

        std::vector<uint8_t> cur;
        bool inSysex = false;
        uint8_t runningStatus = 0;
        while (pos < end) {
            uint32_t delta = 0;
            if (!readVlq(data, end, pos, delta) || pos >= end)
                break;
            const uint8_t status = data[pos];

            if (status == 0xF0u || status == 0xF7u) {
                ++pos;
                uint32_t mlen = 0;
                if (!readVlq(data, end, pos, mlen) || pos + mlen > end)
                    break;
                if (status == 0xF0u) {
                    cur.clear();
                    cur.reserve(static_cast<size_t>(mlen) + 1u);
                    cur.push_back(0xF0u);
                    cur.insert(cur.end(), data + pos, data + pos + mlen);
                    inSysex = true;
                }
                if (status == 0xF7u && inSysex)
                    cur.insert(cur.end(), data + pos, data + pos + mlen);
                pos += mlen;
                if (inSysex && !cur.empty() && cur.back() == 0xF7u) {
                    out.push_back(std::move(cur));
                    cur.clear();
                    inSysex = false;
                }
                continue;
            }

            if (status == 0xFFu) {
                ++pos;
                if (pos >= end)
                    break;
                ++pos;
                uint32_t mlen = 0;
                if (!readVlq(data, end, pos, mlen) || pos + mlen > end)
                    break;
                pos += mlen;
                continue;
            }

            if ((status & 0x80u) != 0u) {
                runningStatus = status;
                ++pos;
            }
            const uint8_t cmd = runningStatus & 0xF0u;
            if (cmd == 0xC0u || cmd == 0xD0u) {
                pos += 1u;
                continue;
            }
            if (cmd == 0x80u || cmd == 0x90u || cmd == 0xA0u || cmd == 0xB0u || cmd == 0xE0u) {
                pos += 2u;
                continue;
            }
            break;
        }
        pos = end;
    }
}

} // namespace

SysexMessageKind classifySysexMessage(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len < 4)
        return SysexMessageKind::Unknown;
    if (len == 4 && data[0] == 0xF0u && data[1] == 0x01u && data[2] == 0x7Eu && data[3] == 0xF7u)
        return SysexMessageKind::EnableAllMidiParams;
    if (len == 5 && data[0] == 0xF0u && data[1] == 0x01u && data[2] == 0x00u && data[4] == 0xF7u)
        return SysexMessageKind::DumpRequest;
    if (!isSciProphetVsHeader(data, len))
        return SysexMessageKind::Unknown;
    if (len == kSingleProgramSysexSize && data[3] < kProgramCount)
        return SysexMessageKind::SingleProgram;
    if (len == kProgramBankSysexSize && data[3] == 0x64u)
        return SysexMessageKind::AllPrograms;
    if (len == kWaveBankSysexSize && data[3] == 0x7Fu)
        return SysexMessageKind::AllWaves;
    return SysexMessageKind::Unknown;
}

std::array<uint8_t, kSingleProgramSysexSize> encodeSingleProgramSysex(
    int prog0to99, const uint8_t* packed82) noexcept {
    std::array<uint8_t, kSingleProgramSysexSize> out{};
    out[0] = 0xF0u;
    out[1] = 0x01u;
    out[2] = 0x0Au;
    out[3] = static_cast<uint8_t>(std::clamp(prog0to99, 0, 99));
    if (packed82 != nullptr)
        encodeNibblesMsbFirst(packed82, kPackedProgramBytes, out.data() + 4u);
    out[kSingleProgramSysexSize - 1u] = 0xF7u;
    return out;
}

bool decodeSingleProgramSysex(
    const uint8_t* data, size_t len, int& progOut,
    std::array<uint8_t, kPackedProgramBytes>& packedOut) noexcept {
    if (classifySysexMessage(data, len) != SysexMessageKind::SingleProgram)
        return false;
    std::array<uint8_t, kPackedProgramBytes> tmp{};
    if (!decodeNibblesMsbFirst(data + 4u, kPackedProgramBytes, tmp.data()))
        return false;
    progOut = static_cast<int>(data[3]);
    packedOut = tmp;
    return true;
}

std::vector<uint8_t> encodeProgramBankSysex(const uint8_t* bank8200) {
    std::vector<uint8_t> out(kProgramBankSysexSize, 0u);
    out[0] = 0xF0u;
    out[1] = 0x01u;
    out[2] = 0x0Au;
    out[3] = 0x64u;
    if (bank8200 != nullptr)
        encodeNibblesMsbFirst(bank8200, kProgramBankBytes, out.data() + 4u);
    out[kProgramBankSysexSize - 1u] = 0xF7u;
    return out;
}

bool decodeProgramBankSysex(
    const uint8_t* data, size_t len,
    std::array<uint8_t, kProgramBankBytes>& bankOut) noexcept {
    if (classifySysexMessage(data, len) != SysexMessageKind::AllPrograms)
        return false;
    std::array<uint8_t, kProgramBankBytes> tmp{};
    if (!decodeNibblesMsbFirst(data + 4u, kProgramBankBytes, tmp.data()))
        return false;
    bankOut = tmp;
    return true;
}

std::vector<uint8_t> encodeWaveBankSysex(const uint8_t* waves6144) {
    std::vector<uint8_t> out(kWaveBankSysexSize, 0u);
    out[0] = 0xF0u;
    out[1] = 0x01u;
    out[2] = 0x0Au;
    out[3] = 0x7Fu;
    if (waves6144 != nullptr)
        encodeNibblesMsbFirst(waves6144, kWaveBankBytes, out.data() + 4u);
    out[kWaveBankSysexSize - 1u] = 0xF7u;
    return out;
}

bool decodeWaveBankSysex(
    const uint8_t* data, size_t len,
    std::array<uint8_t, kWaveBankBytes>& wavesOut) noexcept {
    if (classifySysexMessage(data, len) != SysexMessageKind::AllWaves)
        return false;
    std::array<uint8_t, kWaveBankBytes> tmp{};
    if (!decodeNibblesMsbFirst(data + 4u, kWaveBankBytes, tmp.data()))
        return false;
    wavesOut = tmp;
    return true;
}

std::array<uint8_t, 5> makeDumpRequestSysex(uint8_t target) noexcept {
    return { 0xF0u, 0x01u, 0x00u, static_cast<uint8_t>(target & 0x7Fu), 0xF7u };
}

std::array<uint8_t, 4> makeEnableAllMidiParamsSysex() noexcept {
    return { 0xF0u, 0x01u, 0x7Eu, 0xF7u };
}

uint16_t computeNvramChecksum(const uint8_t* bank8200) noexcept {
    if (bank8200 == nullptr)
        return 0u;
    uint16_t sum = 0u;
    for (size_t off = 0; off < kProgramBankBytes; off += 2u) {
        const uint16_t w = static_cast<uint16_t>((uint16_t(bank8200[off]) << 8u) | bank8200[off + 1u]);
        sum = static_cast<uint16_t>(sum + w);
    }
    return sum;
}

std::vector<std::vector<uint8_t>> extractSysexMessagesFromBytes(const uint8_t* data, size_t len) {
    std::vector<std::vector<uint8_t>> out;
    if (data == nullptr || len < 4)
        return out;
    if (len >= 14 && std::memcmp(data, "MThd", 4) == 0) {
        extractSmfSysexChunks(data, len, out);
        return out;
    }
    if (len >= 30 && data[0] == 'P' && data[1] == 'K' && data[2] == 0x03u && data[3] == 0x04u)
        return extractSysexMessagesFromZip(data, len);
    extractRawSysexChunks(data, len, out);
    return out;
}

std::vector<std::vector<uint8_t>> extractSysexMessagesFromZip(const uint8_t* zipData, size_t zipLen) {
    std::vector<std::vector<uint8_t>> out;
    if (zipData == nullptr || zipLen < 22)
        return out;

    // Locate End of Central Directory (EOCD) signature 0x06054B50 from the tail.
    const size_t minSearch = (zipLen > 65557u) ? (zipLen - 65557u) : 0u;
    size_t eocd = zipLen;
    for (size_t p = zipLen - 22u; ; --p) {
        if (readLe32(zipData + p) == 0x06054B50u) {
            eocd = p;
            break;
        }
        if (p == minSearch)
            break;
    }
    if (eocd == zipLen)
        return out;

    const uint16_t numEntries = readLe16(zipData + eocd + 10u);
    const uint32_t cdSize = readLe32(zipData + eocd + 12u);
    const uint32_t cdOffset = readLe32(zipData + eocd + 16u);
    if (static_cast<size_t>(cdOffset) + static_cast<size_t>(cdSize) > zipLen)
        return out;

    size_t totalUncompressed = 0u;
    size_t pos = cdOffset;
    for (uint16_t e = 0; e < numEntries && pos + 46u <= zipLen; ++e) {
        if (readLe32(zipData + pos) != 0x02014B50u)
            break;
        const uint16_t method = readLe16(zipData + pos + 10u);
        const uint32_t compSize = readLe32(zipData + pos + 20u);
        const uint32_t uncompSize = readLe32(zipData + pos + 24u);
        const uint16_t nameLen = readLe16(zipData + pos + 28u);
        const uint16_t extraLen = readLe16(zipData + pos + 30u);
        const uint16_t commentLen = readLe16(zipData + pos + 32u);
        const uint32_t localOff = readLe32(zipData + pos + 42u);
        pos += 46u + nameLen + extraLen + commentLen;

        if (uncompSize == 0u || uncompSize > kMaxZipUncompressedBytes)
            continue;
        if (totalUncompressed + uncompSize > kMaxZipUncompressedBytes)
            break;
        if (static_cast<size_t>(localOff) + 30u > zipLen)
            continue;
        if (readLe32(zipData + localOff) != 0x04034B50u)
            continue;

        const uint16_t lNameLen = readLe16(zipData + localOff + 26u);
        const uint16_t lExtraLen = readLe16(zipData + localOff + 28u);
        const size_t dataStart = static_cast<size_t>(localOff) + 30u + lNameLen + lExtraLen;
        if (dataStart + compSize > zipLen)
            continue;

        std::vector<uint8_t> entryBytes;
        bool ok = false;
        if (method == 0u && compSize == uncompSize) {
            entryBytes.assign(zipData + dataStart, zipData + dataStart + compSize);
            ok = true;
        }
        if (method == 8u) {
            entryBytes.reserve(uncompSize);
            ok = inflateRawDeflate(zipData + dataStart, compSize, entryBytes, uncompSize);
        }
        if (!ok || entryBytes.empty())
            continue;

        totalUncompressed += entryBytes.size();
        auto extracted = extractSysexMessagesFromBytes(entryBytes.data(), entryBytes.size());
        for (auto& msg : extracted)
            out.push_back(std::move(msg));
    }
    return out;
}

bool decodeSysexCollection(
    const std::vector<std::vector<uint8_t>>& messages,
    DecodedSysexSummary& out) {
    out = DecodedSysexSummary{};
    bool decodedAny = false;
    for (const auto& m : messages) {
        const auto kind = classifySysexMessage(m.data(), m.size());
        if (kind == SysexMessageKind::AllPrograms) {
            if (decodeProgramBankSysex(m.data(), m.size(), out.programBank)) {
                out.hasProgramBank = true;
                decodedAny = true;
            }
            continue;
        }
        if (kind == SysexMessageKind::AllWaves) {
            if (decodeWaveBankSysex(m.data(), m.size(), out.waveBank)) {
                out.hasWaveBank = true;
                decodedAny = true;
            }
            continue;
        }
        if (kind == SysexMessageKind::SingleProgram) {
            int prog = 0;
            std::array<uint8_t, kPackedProgramBytes> packed{};
            if (decodeSingleProgramSysex(m.data(), m.size(), prog, packed)) {
                out.singlePrograms.emplace_back(prog, packed);
                decodedAny = true;
            }
            continue;
        }
        if (!m.empty() && m.front() == 0xF0u && m.back() == 0xF7u)
            out.rawOtherMessages.push_back(m);
    }
    return decodedAny;
}

} // namespace pvs
