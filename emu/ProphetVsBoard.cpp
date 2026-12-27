#include "ProphetVsBoard.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace pvs {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Exact 116-field bit-width descriptor from Prophet VS v1.2 ROM @ $48F6
constexpr uint8_t kPackWidths[116] = {
    7, 7, 7, 7, 5, 5, 5, 5, 7, 7, 7, 7, 7, 7, 7, 3,
    3, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 3, 3, 7, 7,
    7, 7, 7, 7, 7, 7, 7, 7, 3, 3, 7, 7, 7, 7, 7, 7,
    7, 7, 7, 7, 7, 7, 7, 7, 7, 3, 3, 2, 7, 7, 5, 7,
    3, 7, 2, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 5, 5,
    5, 5, 5, 5, 5, 5, 7, 2, 3, 2, 2, 2, 1, 1, 1, 1,
    7, 7, 8, 8, 8, 8, 2, 8, 2, 8, 7, 8, 0, 5, 0, 4,
    0, 2, 0, 3
};

// Prophet VS 32-character program name alphabet (ROM @ $1A2F)
constexpr const char* kNameAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ12345 ";

uint8_t encodeNameChar(char c) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    for (uint8_t i = 0; i < 32; ++i) {
        if (kNameAlphabet[i] == c) return i;
    }
    return 31; // space
}

char decodeNameChar(uint8_t idx) {
    return kNameAlphabet[idx & 31];
}

void setProgramName(std::array<uint8_t, 116>& f, const char* name) {
    for (int i = 0; i < 8; ++i) {
        char c = (name && name[i] != '\0') ? name[i] : ' ';
        f[0x4E + i] = encodeNameChar(c);
        if (name && name[i] == '\0') name = nullptr;
    }
}

uint8_t clampU(int v, int lo, int hi) {
    return static_cast<uint8_t>(std::clamp(v, lo, hi));
}

} // namespace

ProphetVsBoard::ProphetVsBoard() : cpu_(this) {
    cpu_.setFastMemory(rom_.data(), nvram_.data(), workRam_.data(), cartRam_.data());
    initVirtualCartridge();
    populateCuratedVectorBank();
    // Seed cartRam_ and live workRam_ so no-ROM mode never shows blank "AAAAAAAA" names.
    std::memcpy(cartRam_.data(), nvram_.data(), 0x3808u);
    selectProgramNoRom(0, false);
}

void ProphetVsBoard::initVirtualCartridge() {
    cartRam_.fill(0);
    // Mark virtual 16KB RAM cartridge header at $13FF8 ("VS" + type 3 = RAM cart)
    // Header layout checked by $0378:
    //   $13FF8: 'V' (0x56), $13FFA: 'S' (0x53), $13FFC: 0x03 (RAM cart)
    cartRam_[0x3FF8] = 'V';
    cartRam_[0x3FFA] = 'S';
    cartRam_[0x3FFC] = 0x03;
}

bool ProphetVsBoard::loadRomSplit(const uint8_t* msb32k, size_t msbLen,
                                  const uint8_t* lsb32k, size_t lsbLen) {
    if (!msb32k || !lsb32k || msbLen < 32768 || lsbLen < 32768) return false;
    for (size_t i = 0; i < 32768; ++i) {
        rom_[i * 2]     = msb32k[i];
        rom_[i * 2 + 1] = lsb32k[i];
    }
    // Sanity check 68000 vector table: initial SSP in $FFFFxxxx and PC in $0000xxxx
    uint32_t ssp = (uint32_t(rom_[0]) << 24) | (uint32_t(rom_[1]) << 16) | (uint32_t(rom_[2]) << 8) | rom_[3];
    uint32_t pc  = (uint32_t(rom_[4]) << 24) | (uint32_t(rom_[5]) << 16) | (uint32_t(rom_[6]) << 8) | rom_[7];
    if ((ssp & 0xFFFF0000u) != 0xFFFF0000u || pc < 0x0080 || pc >= 0x8000) {
        // Try swapped MSB/LSB automatically in case files were reversed
        for (size_t i = 0; i < 32768; ++i) {
            rom_[i * 2]     = lsb32k[i];
            rom_[i * 2 + 1] = msb32k[i];
        }
        ssp = (uint32_t(rom_[0]) << 24) | (uint32_t(rom_[1]) << 16) | (uint32_t(rom_[2]) << 8) | rom_[3];
        pc  = (uint32_t(rom_[4]) << 24) | (uint32_t(rom_[5]) << 16) | (uint32_t(rom_[6]) << 8) | rom_[7];
        if ((ssp & 0xFFFF0000u) != 0xFFFF0000u || pc < 0x0080 || pc >= 0x8000) {
            romLoaded_ = false;
            return false;
        }
    }
    romLoaded_ = true;
    return true;
}

bool ProphetVsBoard::loadRomInterleaved(const uint8_t* rom64k, size_t len) {
    if (!rom64k || len < kRomSize) return false;
    std::memcpy(rom_.data(), rom64k, kRomSize);
    uint32_t ssp = (uint32_t(rom_[0]) << 24) | (uint32_t(rom_[1]) << 16) | (uint32_t(rom_[2]) << 8) | rom_[3];
    uint32_t pc  = (uint32_t(rom_[4]) << 24) | (uint32_t(rom_[5]) << 16) | (uint32_t(rom_[6]) << 8) | rom_[7];
    if ((ssp & 0xFFFF0000u) != 0xFFFF0000u || pc < 0x0080 || pc >= 0x8000) {
        romLoaded_ = false;
        return false;
    }
    romLoaded_ = true;
    return true;
}

void ProphetVsBoard::reset(bool initFactoryIfInvalid) {
    workRam_.fill(0);
    deferredEdit_.fill({});
    lcd_.reset();
    acia_.reset();
    for (auto& chip : i625_) chip = I625ChipState{};
    dac_ = DacBankState{};
    latchE400_ = 0x0800;
    latchE500_ = 0x03FF;
    switchRows_.fill(0);
    buttonPhysHeld_.fill(0);
    buttonReleaseCountdown_.fill(0);
    sustainDown_ = false;
    arpFootswitchDown_ = false;
    keyFifo_.clear();
    irq1Accum_ = 0;
    irq1Pending_ = false;
    irq2Pending_ = false;
    adcLatchedResult_ = adcValues_[0]; // Pitch wheel center (0x5C) for boot calibration ($02D8)

    if (initFactoryIfInvalid && !verifyNvramChecksum()) {
        populateCuratedVectorBank();
    }

    if (romLoaded_) {
        cpu_.reset();
    }
}

void ProphetVsBoard::bootToReady(int maxCycles) {
    if (!romLoaded_) return;
    int ran = 0;
    // Wait until firmware sets audio unmute relay ($E400 bit 2 / $C9F8 bit 2) and runs several IRQ1 ticks
    int postUnmuteCycles = 0;
    while (ran < maxCycles) {
        int chunk = 2048;
        stepCycles(chunk);
        ran += chunk;
        if (audioUnmuted()) {
            postUnmuteCycles += chunk;
            if (postUnmuteCycles >= 200000) break; // ~25 ms after unmute so all DACs/LCD settle
        }
    }
}

void ProphetVsBoard::updateIrqLine() {
    uint8_t lvl = 0;
    if (acia_.irqActive()) lvl = 3;
    else if (irq2Pending_) lvl = 2;
    else if (irq1Pending_) lvl = 1;
    cpu_.setIrqLevel(lvl);
}

int ProphetVsBoard::stepCycles(int cpuCycles) {
    if (!romLoaded_) return 0;
    int totalExecuted = 0;
    int remaining = cpuCycles;
    while (remaining > 0) {
        int slice = std::min(remaining, 256);
        int executed = 0;
        while (executed < slice) {
            updateIrqLine();
            int c = cpu_.step();
            executed += c;
            irq1Accum_ += c;
            if (irq1Accum_ >= kIrq1Divisor) {
                irq1Accum_ -= kIrq1Divisor;
                irq1Pending_ = true;
            }
            // OS r1.2 keeps MIDI In in a 256-byte ring (head $CAB0, tail $CAB2) and loses all of it on overflow.
            // Hold new bytes in the ACIA queue while the ring is half full.
            acia_.stepCycles(c, midiInRingFill() >= 128);
        }
        // Update momentary button release timers
        for (int i = 0; i < 56; ++i) {
            if (buttonReleaseCountdown_[i] > 0) {
                buttonReleaseCountdown_[i] -= executed;
                if (buttonReleaseCountdown_[i] <= 0) {
                    buttonReleaseCountdown_[i] = 0;
                    if (!buttonPhysHeld_[i])
                        switchRows_[i >> 3] &= static_cast<uint8_t>(~(1u << (i & 7)));
                }
            }
        }
        totalExecuted += executed;
        remaining -= executed;
        midiInIdleCycles_ = midiInIdle() ? std::min(midiInIdleCycles_ + executed, kMidiInSettleCycles) : 0;
    }
    for (size_t i = 0; i < deferredEdit_.size(); ++i) {
        auto& d = deferredEdit_[i];
        if (!d.pending)
            continue;
        if (workRam_[i] != d.before)
            d.pending = false;
        else if (midiInIdleCycles_ >= kMidiInSettleCycles) {
            workRam_[i] = d.value;
            d.pending = false;
        }
    }
    return totalExecuted;
}

void ProphetVsBoard::writeEditBuffer(const std::array<uint8_t, 116>& buf, bool defer) noexcept {
    const auto shown = captureEditBuffer();
    for (size_t i = 0; i < buf.size(); ++i) {
        if (buf[i] == shown[i])
            continue;
        auto& d = deferredEdit_[i];
        if (defer)
            d = { true, buf[i], d.pending ? d.before : workRam_[i] };
        else {
            workRam_[i] = buf[i];
            d.pending = false;
        }
    }
}

void ProphetVsBoard::setButtonHeld(ButtonId btn, bool held) {
    int idx = static_cast<int>(btn);
    if (idx < 0 || idx >= 56) return;
    buttonPhysHeld_[idx] = held;
    if (held) {
        switchRows_[idx >> 3] |= static_cast<uint8_t>(1u << (idx & 7));
        // Guarantee at least 30 ms of switch closure so quick clicks within a single audio buffer
        // are always scanned by the 68000 firmware, while continuous holds stay latched until release.
        buttonReleaseCountdown_[idx] = std::max(buttonReleaseCountdown_[idx], 30 * 8000);
    } else if (buttonReleaseCountdown_[idx] <= 0) {
        switchRows_[idx >> 3] &= static_cast<uint8_t>(~(1u << (idx & 7)));
    }
}

void ProphetVsBoard::tapButton(ButtonId btn, int holdMs) {
    int idx = static_cast<int>(btn);
    if (idx < 0 || idx >= 56) return;
    switchRows_[idx >> 3] |= static_cast<uint8_t>(1u << (idx & 7));
    buttonReleaseCountdown_[idx] = std::max(holdMs, 15) * 8000; // 8000 cycles per ms @ 8 MHz
}

void ProphetVsBoard::pressButtonCombo(ButtonId modifier, ButtonId key, int holdMs) {
    int m = static_cast<int>(modifier);
    int k = static_cast<int>(key);
    if (m < 0 || m >= 56 || k < 0 || k >= 56) return;
    switchRows_[m >> 3] |= static_cast<uint8_t>(1u << (m & 7));
    switchRows_[k >> 3] |= static_cast<uint8_t>(1u << (k & 7));
    buttonReleaseCountdown_[m] = std::max(holdMs + 15, 30) * 8000;
    buttonReleaseCountdown_[k] = std::max(holdMs, 15) * 8000;
}

void ProphetVsBoard::setSustainPedal(bool down) { sustainDown_ = down; }
void ProphetVsBoard::setArpFootswitch(bool down) { arpFootswitchDown_ = down; }

void ProphetVsBoard::setPitchWheel(float bipolar) {
    float v = std::clamp(bipolar, -1.0f, 1.0f);
    // Hardware range: 0x00 .. 0xB8 with center at 0x5C (92)
    adcValues_[0] = clampU(static_cast<int>(std::lround((v + 1.0f) * 92.0f)), 0, 184);
}

void ProphetVsBoard::setModWheel(float unipolar) {
    float v = std::clamp(unipolar, 0.0f, 1.0f);
    // Hardware range: 0x00 .. 0xB6 (mulu #$B4 -> 0x7FFF at 182)
    adcValues_[1] = clampU(static_cast<int>(std::lround(v * 182.0f)), 0, 255);
}

void ProphetVsBoard::setJoystick(float x, float y) {
    float cx = std::clamp(x, -1.0f, 1.0f);
    float cy = std::clamp(y, -1.0f, 1.0f);
    // Physical Prophet VS joystick diamond: A=Left (-X), B=Top (+Y), C=Right (+X), D=Bottom (-Y)
    adcValues_[2] = clampU(static_cast<int>(std::lround((cx + 1.0f) * 127.5f)), 0, 255);
    adcValues_[3] = clampU(static_cast<int>(std::lround((1.0f - cy) * 127.5f)), 0, 255);
}

void ProphetVsBoard::setDataSlider(float unipolar) {
    adcValues_[4] = clampU(static_cast<int>(std::lround(std::clamp(unipolar, 0.0f, 1.0f) * 255.0f)), 0, 255);
}

void ProphetVsBoard::setMasterVolume(float unipolar) {
    adcValues_[5] = clampU(static_cast<int>(std::lround(std::clamp(unipolar, 0.0f, 1.0f) * 255.0f)), 0, 255);
}

void ProphetVsBoard::setStereoBalance(float bipolar) {
    adcValues_[6] = clampU(static_cast<int>(std::lround((std::clamp(bipolar, -1.0f, 1.0f) + 1.0f) * 127.5f)), 0, 255);
}

void ProphetVsBoard::setPressure(float unipolar) {
    adcValues_[7] = clampU(static_cast<int>(std::lround(std::clamp(unipolar, 0.0f, 1.0f) * 255.0f)), 0, 255);
}

void ProphetVsBoard::keyboardNoteOn(int midiNote, int velocity) {
    uint8_t n = clampU(midiNote, 1, 127);
    uint8_t v = clampU(velocity, 1, 127);
    if (keyFifo_.size() < 250) {
        keyFifo_.push_back(static_cast<uint8_t>(0x80u | n));
        keyFifo_.push_back(v);
        irq2Pending_ = true;
    }
}

void ProphetVsBoard::keyboardNoteOff(int midiNote) {
    uint8_t n = clampU(midiNote, 1, 127);
    if (keyFifo_.size() < 250) {
        keyFifo_.push_back(n); // Bit 7 = 0 -> Note Off
        irq2Pending_ = true;
    }
}

void ProphetVsBoard::sendMidiIn(const uint8_t* bytes, size_t len) {
    acia_.pushMidiIn(bytes, len);
}

void ProphetVsBoard::selectProgram(int prog0to99) {
    const int p = std::clamp(prog0to99, 0, 99);
    if (!romLoaded_) {
        selectProgramNoRom(p, ledCart());
        return;
    }
    // The new program replaces deferred edits.
    deferredEdit_.fill({});
    // Send MIDI Program Change on current receive channel so firmware runs $3CA8.
    const uint8_t ch = nvram_[0x3813] & 0x0Fu;
    const uint8_t msg[2] = { static_cast<uint8_t>(0xC0u | ch), static_cast<uint8_t>(p) };
    sendMidiIn(msg, 2);
}

void ProphetVsBoard::selectProgramNoRom(int prog0to99, bool fromCart) {
    const int p = std::clamp(prog0to99, 0, 99);
    std::array<uint8_t, 116> fields{};
    unpackProgramFromBank(p, fromCart, fields);
    for (size_t i = 0; i < 116u; ++i)
        workRam_[i] = fields[i];
    workRam_[0x0A7Du] = static_cast<uint8_t>(p);

    const uint8_t tens = static_cast<uint8_t>((p / 10) & 0x0Fu);
    const uint8_t ones = static_cast<uint8_t>((p % 10) & 0x0Fu);
    latchE400_ = static_cast<uint16_t>((latchE400_ & 0xFF00u) | tens | (ones << 4u) | 0x0800u);

    const uint8_t chorusMode = fields[0x42] & 0x03u;
    const uint8_t kbMode = fields[0x3B] & 0x03u;
    uint16_t e500 = 0x03FFu;
    if (kbMode == 1u) e500 &= static_cast<uint16_t>(~0x0001u);
    if (kbMode == 2u) e500 &= static_cast<uint16_t>(~0x0002u);
    if ((chorusMode & 1u) != 0u) e500 &= static_cast<uint16_t>(~0x0008u);
    if ((chorusMode & 2u) != 0u) e500 &= static_cast<uint16_t>(~0x0010u);
    if (fromCart) e500 &= static_cast<uint16_t>(~0x0020u);
    latchE500_ = e500;
}

void ProphetVsBoard::syncNoRomLeds() noexcept {
    if (romLoaded_)
        return;
    const uint8_t chorusMode = workRam_[0x42] & 0x03u;
    const uint8_t kbMode = workRam_[0x3B] & 0x03u;
    const bool fromCart = ledCart();
    uint16_t e500 = 0x03FFu;
    if (kbMode == 1u) e500 &= static_cast<uint16_t>(~0x0001u);
    if (kbMode == 2u) e500 &= static_cast<uint16_t>(~0x0002u);
    if ((chorusMode & 1u) != 0u) e500 &= static_cast<uint16_t>(~0x0008u);
    if ((chorusMode & 2u) != 0u) e500 &= static_cast<uint16_t>(~0x0010u);
    if (fromCart) e500 &= static_cast<uint16_t>(~0x0020u);
    latchE500_ = e500;
}

void ProphetVsBoard::setCartModeNoRom(bool cart) {
    if (romLoaded_)
        return;
    selectProgramNoRom(currentProgram(), cart);
}

int ProphetVsBoard::currentProgram() const {
    return static_cast<int>(workRamByte(0xCA7D) & 0x7Fu);
}

std::string ProphetVsBoard::getProgramName(int prog0to99) const {
    return getProgramNameInBank(prog0to99, ledCart());
}

std::string ProphetVsBoard::getProgramNameInBank(int prog0to99, bool fromCart) const {
    std::array<uint8_t, 116> f{};
    unpackProgramFromBank(prog0to99, fromCart, f);
    std::string s(8, ' ');
    for (int i = 0; i < 8; ++i) s[static_cast<size_t>(i)] = decodeNameChar(f[static_cast<size_t>(0x4E + i)]);
    return s;
}

std::string ProphetVsBoard::getCurrentProgramName() const {
    std::string s(8, ' ');
    for (int i = 0; i < 8; ++i) s[static_cast<size_t>(i)] = decodeNameChar(workRamByte(static_cast<uint16_t>(0xC04E + i)));
    return s;
}

void ProphetVsBoard::unpackProgram(int prog0to99, std::array<uint8_t, 116>& outFields) const {
    unpackProgramFromBank(prog0to99, ledCart(), outFields);
}

void ProphetVsBoard::unpackProgramFromBank(int prog0to99, bool fromCartridge, std::array<uint8_t, 116>& outFields) const {
    const auto& mem = fromCartridge ? cartRam_ : nvram_;
    const int p = std::clamp(prog0to99, 0, 99);
    size_t wordOff = static_cast<size_t>(p) * 0x52u;
    uint32_t bitBuf = 0;
    int bitsLeft = 0;

    auto nextBit = [&]() -> uint32_t {
        if (bitsLeft == 0) {
            const uint16_t w = static_cast<uint16_t>((mem[wordOff] << 8u) | mem[wordOff + 1u]);
            wordOff += 2u;
            bitBuf = w;
            bitsLeft = 16;
        }
        const uint32_t b = (bitBuf >> 15u) & 1u;
        bitBuf = (bitBuf << 1u) & 0xFFFFu;
        --bitsLeft;
        return b;
    };

    for (int i = 0; i < 116; ++i) {
        uint8_t val = 0;
        for (int b = 0; b < kPackWidths[i]; ++b) {
            val = static_cast<uint8_t>((val << 1u) | nextBit());
        }
        outFields[static_cast<size_t>(i)] = val;
    }
    // Sign-extend 7-bit signed Mix Env X/Y ($2F..$38) and Voice Pan ($46..$4D).
    for (int i = 0x2F; i <= 0x38; ++i)
        outFields[static_cast<size_t>(i)] = static_cast<uint8_t>(static_cast<int8_t>(outFields[static_cast<size_t>(i)] << 1u) >> 1);
    for (int i = 0x46; i <= 0x4D; ++i)
        outFields[static_cast<size_t>(i)] = static_cast<uint8_t>(static_cast<int8_t>(outFields[static_cast<size_t>(i)] << 1u) >> 1);
}

void ProphetVsBoard::packProgram(int prog0to99, const std::array<uint8_t, 116>& fields) {
    packProgramToBank(prog0to99, ledCart(), fields);
}

void ProphetVsBoard::packProgramToBank(int prog0to99, bool toCartridge, const std::array<uint8_t, 116>& fields) {
    auto& mem = toCartridge ? cartRam_ : nvram_;
    const int p = std::clamp(prog0to99, 0, 99);
    size_t wordOff = static_cast<size_t>(p) * 0x52u;
    uint16_t curWord = 0;
    int bitCount = 0;

    auto pushBit = [&](uint32_t bit) {
        curWord = static_cast<uint16_t>((curWord << 1u) | (bit & 1u));
        ++bitCount;
        if (bitCount == 16) {
            mem[wordOff]     = static_cast<uint8_t>(curWord >> 8u);
            mem[wordOff + 1u] = static_cast<uint8_t>(curWord & 0xFFu);
            wordOff += 2u;
            curWord = 0;
            bitCount = 0;
        }
    };

    for (int i = 0; i < 116; ++i) {
        const int w = kPackWidths[i];
        const uint8_t v = fields[static_cast<size_t>(i)];
        for (int b = w - 1; b >= 0; --b)
            pushBit((v >> b) & 1u);
    }
    if (bitCount > 0) {
        curWord <<= (16 - bitCount);
        mem[wordOff]     = static_cast<uint8_t>(curWord >> 8u);
        mem[wordOff + 1u] = static_cast<uint8_t>(curWord & 0xFFu);
    }
}

void ProphetVsBoard::loadProgramBank(const uint8_t* bank8200, bool toCartridge) {
    if (bank8200 == nullptr)
        return;
    auto& mem = toCartridge ? cartRam_ : nvram_;
    std::memcpy(mem.data(), bank8200, 0x2008u);
    if (!toCartridge) {
        updateNvramChecksum();
        if (!romLoaded_ && !ledCart())
            selectProgramNoRom(currentProgram(), false);
        return;
    }
    cartRam_[0x3FF8] = 'V';
    cartRam_[0x3FFA] = 'S';
    cartRam_[0x3FFC] = 0x03;
    if (!romLoaded_ && ledCart())
        selectProgramNoRom(currentProgram(), true);
}

void ProphetVsBoard::loadWaveBank(const uint8_t* waves6144, bool toCartridge) {
    if (waves6144 == nullptr)
        return;
    auto& mem = toCartridge ? cartRam_ : nvram_;
    std::memcpy(mem.data() + 0x2008u, waves6144, 0x1800u);
    if (toCartridge) {
        cartRam_[0x3FF8] = 'V';
        cartRam_[0x3FFA] = 'S';
        cartRam_[0x3FFC] = 0x03;
    }
}

void ProphetVsBoard::loadSingleProgram(int prog0to99, const uint8_t* packed82, bool toCartridge) {
    if (packed82 == nullptr)
        return;
    const int p = std::clamp(prog0to99, 0, 99);
    auto& mem = toCartridge ? cartRam_ : nvram_;
    std::memcpy(mem.data() + static_cast<size_t>(p) * 0x52u, packed82, 0x52u);
    if (!toCartridge) {
        updateNvramChecksum();
        if (!romLoaded_ && !ledCart() && currentProgram() == p)
            selectProgramNoRom(p, false);
        return;
    }
    cartRam_[0x3FF8] = 'V';
    cartRam_[0x3FFA] = 'S';
    cartRam_[0x3FFC] = 0x03;
    if (!romLoaded_ && ledCart() && currentProgram() == p)
        selectProgramNoRom(p, true);
}

std::array<uint8_t, 82> ProphetVsBoard::exportPackedProgram(int prog0to99, bool fromCartridge) const {
    std::array<uint8_t, 82> out{};
    const int p = std::clamp(prog0to99, 0, 99);
    const auto& mem = fromCartridge ? cartRam_ : nvram_;
    std::memcpy(out.data(), mem.data() + static_cast<size_t>(p) * 0x52u, 0x52u);
    return out;
}

void ProphetVsBoard::keepLcdBacklightAwake() noexcept {
    // Reset OS r1.2 268.4s EL backlight countdown at $C796 and assert BKLT EN.
    workRam_[0x0796u] = 0xFFu;
    workRam_[0x0797u] = 0xFFu;
    latchE400_ |= 0x0800u;
}

void ProphetVsBoard::updateNvramChecksum() {
    // Exact checksum computed by ROM @ $035E: sum of 0x1004 (4100) big-endian 16-bit words
    // from $8000..$A007 (all 100 packed programs = 8200 bytes), stored at $B808!
    uint16_t sum = 0;
    for (size_t off = 0; off < 0x2008; off += 2) {
        uint16_t w = static_cast<uint16_t>((nvram_[off] << 8) | nvram_[off + 1]);
        sum = static_cast<uint16_t>(sum + w);
    }
    nvram_[0x3808] = static_cast<uint8_t>(sum >> 8);
    nvram_[0x3809] = static_cast<uint8_t>(sum & 0xFFu);
}

bool ProphetVsBoard::verifyNvramChecksum() const {
    uint16_t sum = 0;
    for (size_t off = 0; off < 0x2008; off += 2) {
        uint16_t w = static_cast<uint16_t>((nvram_[off] << 8) | nvram_[off + 1]);
        sum = static_cast<uint16_t>(sum + w);
    }
    uint16_t stored = static_cast<uint16_t>((nvram_[0x3808] << 8) | nvram_[0x3809]);
    // Also require non-zero checksum or non-blank globals
    return sum == stored && (nvram_[0x380A] != 0 || nvram_[0x380B] != 0 || nvram_[0x380C] != 0);
}

void ProphetVsBoard::loadNvram(const uint8_t* data, size_t len) {
    if (!data || len == 0) return;
    std::memcpy(nvram_.data(), data, std::min(len, kNvramSize));
}

void ProphetVsBoard::getWaveformSamples(int waveNum, std::array<int16_t, 128>& out12) const {
    getWaveformSamplesFromBank(waveNum, ledCart(), out12);
}

void ProphetVsBoard::getWaveformSamplesFromBank(int waveNum, bool fromCartridge, std::array<int16_t, 128>& out12) const {
    const int w = std::clamp(waveNum, 0, 127);
    if (w == 127) {
        uint32_t lfsr = 0xACE1u;
        for (int i = 0; i < 128; ++i) {
            lfsr = (lfsr >> 1u) ^ (-(lfsr & 1u) & 0xB400u);
            out12[static_cast<size_t>(i)] = static_cast<int16_t>(static_cast<int>(lfsr & 0xFFFu) - 2048);
        }
        return;
    }

    const uint8_t* base = nullptr;
    if (w < 32) {
        const auto& mem = fromCartridge ? cartRam_ : nvram_;
        base = &mem[0x2008u + static_cast<size_t>(w) * 0xC0u];
    }
    if (w >= 32 && romLoaded_) {
        const size_t off = 0xA0C0u + static_cast<size_t>(w) * 0xC0u;
        if (off + 0xC0u <= kRomSize)
            base = &rom_[off];
    }

    if (base == nullptr) {
        // Synthesize a clean deterministic preview shape for ROM waves when no EPROM is loaded.
        const int idx = w - 32;
        for (int i = 0; i < 128; ++i) {
            const double ph = (2.0 * kPi * i) / 128.0;
            double v = std::cos(ph);
            if (idx == 1) v = 1.0 - (2.0 * i) / 128.0;
            if (idx == 2) v = (i < 64) ? 0.92 : -0.92;
            if (idx >= 3) {
                const int h1 = 1 + (idx % 5);
                const int h2 = 2 + ((idx * 3) % 11);
                v = 0.62 * std::sin(ph * h1) + 0.38 * std::cos(ph * h2 + 0.25 * idx);
            }
            out12[static_cast<size_t>(i)] = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(v * 1980.0)), -2047, 2047));
        }
        return;
    }

    for (int i = 0; i < 128; ++i) {
        const uint8_t hi = base[i];
        const uint8_t loByte = base[128 + (i >> 1)];
        const uint8_t nib = ((i & 1) == 0) ? (loByte >> 4u) : (loByte & 0x0Fu);
        const uint16_t u12 = static_cast<uint16_t>((hi << 4u) | nib);
        out12[static_cast<size_t>(i)] = static_cast<int16_t>((u12 & 0x800u) ? (u12 | 0xF000u) : u12);
    }
}

void ProphetVsBoard::populateCuratedVectorBank() {
    nvram_.fill(0);

    // 1. Initialize Prophet VS global parameters ($B80A..$B821) exactly like ROM @ $02EC
    nvram_[0x380A] = 0x00; nvram_[0x380B] = 0x02; // $B80A = 2 (pitch bend range default)
    nvram_[0x380C] = 0x01; nvram_[0x380D] = 0x2C; // $B80C = 300 cents
    nvram_[0x3810] = 0x00; nvram_[0x3811] = 0x06; // $B810 = 6 clocks/step
    nvram_[0x3813] = 0x00; // MIDI RX Left channel = 1 (0-based)
    nvram_[0x3815] = 0x00; // MIDI RX Right channel = 1
    nvram_[0x3817] = 0x03; // MIDI Wheels = TX+RX
    nvram_[0x3819] = 0x03; // MIDI Programs = TX+RX
    nvram_[0x381B] = 0x03; // MIDI Pressure = TX+RX
    nvram_[0x381D] = 0x03; // MIDI Joystick/Parameters = TX+RX
    nvram_[0x381F] = 0x00; // MIDI Receive Mode = 0 (Omni Poly! Matches ROM @ $0316)
    nvram_[0x3820] = 0x00; nvram_[0x3821] = 0x00; // Local keyboard ON (0 = enabled)
    nvram_[0x3D82] = 0x00; nvram_[0x3D83] = 0x00; // Current program = 00

    // 2. Synthesize 32 expressive additive/FM/spectral User Waveforms (slots 0..31 at $A008)
    for (int w = 0; w < 32; ++w) {
        uint8_t* dst = &nvram_[0x2008 + static_cast<size_t>(w) * 0xC0u];
        std::array<double, 128> raw{};
        double maxAbs = 1e-6;
        for (int i = 0; i < 128; ++i) {
            double ph = (2.0 * kPi * i) / 128.0;
            double v = 0.0;
            if (w < 8) {
                // Organ / additive harmonic series
                int maxH = 3 + w * 2;
                for (int h = 1; h <= maxH; ++h) {
                    double amp = ((h & 1) ? 1.0 : 0.45) / std::pow(double(h), 0.75);
                    v += amp * std::sin(ph * h + 0.15 * w);
                }
            } else if (w < 16) {
                // Bell / FM metallic ratios
                double ratio = 1.0 + (w - 7) * 0.5;
                double idx = 1.2 + (w - 8) * 0.35;
                v = std::sin(ph + idx * std::sin(ph * ratio));
            } else if (w < 24) {
                // Vocal formant clusters
                double f1 = 2.0 + (w - 16) * 0.5;
                double f2 = 6.0 + (w - 16) * 1.0;
                v = 0.65 * std::sin(ph) + 0.45 * std::sin(ph * std::round(f1))
                  + 0.35 * std::sin(ph * std::round(f2)) + 0.2 * std::sin(ph * (std::round(f2) + 1.0));
            } else {
                // Crunchy PWM / sync-like digital timbres
                double duty = 0.12 + 0.09 * (w - 24);
                double saw = (i / 128.0) * 2.0 - 1.0;
                double pulse = ((i / 128.0) < duty) ? 1.0 : -1.0;
                v = 0.5 * pulse + 0.5 * std::sin(ph * (2 + (w - 24))) * (1.0 - 0.3 * std::abs(saw));
            }
            raw[i] = v;
            maxAbs = std::max(maxAbs, std::abs(v));
        }
        for (int i = 0; i < 128; ++i) {
            int s12 = std::clamp(static_cast<int>(std::lround((raw[i] / maxAbs) * 2040.0)), -2047, 2047);
            uint16_t u12 = static_cast<uint16_t>(s12 & 0x0FFFu);
            dst[i] = static_cast<uint8_t>((u12 >> 4) & 0xFFu);
            if ((i & 1) == 0) dst[128 + (i >> 1)] = static_cast<uint8_t>((u12 & 0x0Fu) << 4);
            else              dst[128 + (i >> 1)] |= static_cast<uint8_t>(u12 & 0x0Fu);
        }
    }

    // 3. Helper to construct a clean 116-field Prophet VS Program
    auto makeBase = [&]() {
        std::array<uint8_t, 116> f{};
        // Waves A,B,C,D = 32..35 (Cosine, Saw, Square, Complex)
        f[0] = 33; f[1] = 34; f[2] = 44; f[3] = 56;
        // Coarse 0..24 (0 = unison, 12 = +1 oct), Fine 0..99
        f[4] = 0; f[5] = 0; f[6] = 0; f[7] = 0;
        f[8] = 0; f[9] = 6; f[10] = 3; f[11] = 10;
        // Filter Cutoff, Res, EnvAmt
        f[0x0C] = 74; f[0x0D] = 18; f[0x0E] = 35;
        // LFO1/2 shapes & rates
        f[0x0F] = 0; f[0x10] = 0;
        f[0x11] = 46; f[0x12] = 32;
        // Amp Env Rates (1,2,3,4,4A) & Levels (0,1,2,3)
        f[0x13] = 8; f[0x14] = 28; f[0x15] = 42; f[0x16] = 38; f[0x17] = 50;
        f[0x18] = 0; f[0x19] = 99; f[0x1A] = 86; f[0x1B] = 78;
        // Fil Env Rates & Levels
        f[0x1E] = 14; f[0x1F] = 36; f[0x20] = 48; f[0x21] = 44; f[0x22] = 55;
        f[0x23] = 20; f[0x24] = 92; f[0x25] = 65; f[0x26] = 48; f[0x27] = 15;
        // Mix Env Rates & X/Y points (signed 7-bit -63..+63)
        f[0x2A] = 35; f[0x2B] = 48; f[0x2C] = 54; f[0x2D] = 45; f[0x2E] = 55;
        f[0x2F] = static_cast<uint8_t>(-45); // X0
        f[0x30] = static_cast<uint8_t>(+48); // X1
        f[0x31] = static_cast<uint8_t>(+20); // X2
        f[0x32] = static_cast<uint8_t>(-30); // X3
        f[0x33] = static_cast<uint8_t>(0);   // X4
        f[0x34] = static_cast<uint8_t>(+40); // Y0
        f[0x35] = static_cast<uint8_t>(+30); // Y1
        f[0x36] = static_cast<uint8_t>(-45); // Y2
        f[0x37] = static_cast<uint8_t>(-20); // Y3
        f[0x38] = static_cast<uint8_t>(0);   // Y4
        f[0x39] = 1; // Mix Env Loop: 0-3 forward-back!
        f[0x3A] = 0; // Repeat infinite while held
        // Chorus Left+Right ON, gentle shimmer
        f[0x42] = 3; f[0x43] = 28; f[0x44] = 42;
        // Program volume
        f[0x45] = 82;
        // Stereo Voice Pan spread across 8 voices (-48..+48)
        constexpr int8_t kSpread[8] = { -42, 42, -26, 26, -52, 52, -14, 14 };
        for (int v = 0; v < 8; ++v) f[0x46 + v] = static_cast<uint8_t>(kSpread[v]);
        // Arp defaults
        f[0x56] = 70; f[0x5C] = 1; f[0x5D] = 1;
        // Mod matrix defaults: LFO1 -> Freq A-D, Velocity -> Fil Env, Keyboard -> Filter, ModWheel -> LFO1 Amt.
        f[0x60] = 0;
        f[0x61] = 0;
        f[0x63] = 42;
        f[0x64] = 36;
        f[0x67] = 0x0F; // LFO1 -> Freq A-D
        f[0x6B] = 0x00; // Pressure inactive
        f[0x6D] = 0x01; // Velocity -> Filter Env
        f[0x6F] = 0x01; // Keyboard -> Filter Cutoff
        f[0x73] = 0x01; // ModWheel -> LFO1 Amt
        return f;
    };

    struct PresetSpec {
        const char* name;
        uint8_t wA, wB, wC, wD;
        uint8_t cA, cB, cC, cD;
        uint8_t fA, fB, fC, fD;
        uint8_t cutoff, res, fEnv;
        uint8_t aR1, aR2, aR3, aR4, aL1, aL2, aL3;
        uint8_t mR1, mR2, mR3, mLoop;
        int8_t  mx0, mx1, mx2, mx3, my0, my1, my2, my3;
        uint8_t chorusOn, cRate, cDepth;
        uint8_t unison, glide, arpOn;
    };

    const PresetSpec specs[] = {
        // 00: Iconic Prophet VS vector morphing pad
        { "VECTOR 1",  33, 48, 64, 82,  0, 0,12, 0,  0, 7, 4,11,  68,26,42,  24,42,50,48, 99,88,80,  42,54,58, 1, -55, 52, 24,-42,  48, 22,-54,-18,  3,26,48, 0, 0, 0 },
        // 01: Lush warm analog-digital hybrid brass
        { "VS BRASS",  33, 33, 34, 41,  0, 0, 0,12,  0, 8,14, 4,  58,22,58,   8,24,34,30, 99,86,78,  18,32,44, 0, -40, 40, 20,  0,  35,-30, 10,  0,  3,22,36, 0, 0, 0 },
        // 02: Crystalline glassy FM bell keys
        { "GLASSBEL",  52, 74, 91, 10,  0,12,12, 0,  0, 3, 6, 2,  84,14,32,   1,38,54,52, 99,55,22,  20,38,52, 0, -60, 10, 58, 20,  55,-50,-20, 40,  3,30,45, 0, 0, 0 },
        // 03: Cinematic dark industrial / NIN-inspired vector drone
        { "VOLCANIC",  34, 67, 98,118,  0, 0, 7,12,  0,11, 5,15,  54,48,52,  32,56,64,58, 99,92,86,  48,60,64, 2, -60, 58,-48, 52, -52, 55, 48,-58,  3,18,62, 0, 0, 0 },
        // 04: Shimmering digital choir pad
        { "VS CHOIR",  45, 60, 78, 18,  0, 0,12, 0,  0, 6, 3, 9,  64,20,30,  38,48,56,56, 99,90,84,  50,58,62, 1, -48, 44, 30,-40,  42,-42,-28, 38,  3,28,54, 0, 0, 0 },
        // 05: Punchy resonant vector bass
        { "VECTBASS",  33, 34, 38, 55,  0, 0, 0, 0,  0, 5, 0, 9,  44,42,68,   0,22,30,18, 99,72,48,  10,24,32, 0, -58, 52, 12,-20,  48,-40,-10, 10,  0,20,25, 0, 0, 0 },
        // 06: Silky stereo ensemble strings
        { "VS STRNG",  33, 37, 42, 49,  0, 0,12, 0,  0, 9, 5,14,  72,12,26,  34,44,54,54, 99,90,85,  46,56,60, 1, -42, 42, 18,-25,  38, 28,-38,-22,  3,34,64, 0, 0, 0 },
        // 07: Plucked vector harp / koto
        { "VECTHARP",  58, 86, 32, 12,  0,12, 0, 0,  0, 2, 0, 4,  78,18,46,   0,28,44,40, 99,45,10,  12,30,42, 0, -62, 56, 15,  0,  58,-48,-35, 10,  3,26,38, 0, 0, 0 },
        // 08: Digital electric piano / tines
        { "VS TINES",  32, 62, 88,  9,  0,12, 0, 0,  0, 2, 4, 1,  74,10,36,   0,36,52,38, 99,58,28,  14,34,48, 0, -55, 50, 30, 10,  50,-42,-10,  5,  3,24,42, 0, 0, 0 },
        // 09: Sweeping resonant filter motion pad
        { "POLARIS ",  40, 72, 95,112,  0,12, 7, 0,  0, 7, 3,12,  48,54,62,  40,56,62,62, 99,92,88,  52,62,66, 2, -62, 60, 35,-55,  58,-54,-48, 52,  3,20,58, 0, 0, 0 },
        // 10: Steel drums / mallet percussion
        { "STEELDR ",  66, 94, 14, 32,  0,12,19, 0,  0, 4, 2, 6,  82,22,40,   0,22,36,28, 99,38, 8,   8,20,30, 0, -60, 48, 22,  0,  55,-52,-15,  0,  3,32,35, 0, 0, 0 },
        // 11: Thick Unison Lead with glide
        { "UNISLEAD",  33, 34, 46, 70,  0, 0,12, 0,  0, 6, 3,10,  66,38,48,   2,20,30,22, 99,88,82,  22,34,42, 0, -45, 45, 25,-15,  35,-25, 20,  0,  3,28,40, 2,26, 0 },
        // 12: Airy breathy flute + noise chiff
        { "CHIFFFLT",  32, 54,127, 43,  0, 0, 0,12,  0, 3, 0, 5,  70,18,34,   8,24,38,32, 99,82,74,   8,22,36, 0,  10,-52, 48, 30, -58, 45, 25, 20,  3,25,38, 0, 0, 0 },
        // 13: Spectral cathedral organ
        { "VS ORGAN",   3, 50, 76, 32,  0,12,19, 0,  0, 2, 1, 3,  86, 8,16,   2,12,20,16, 99,95,95,  30,40,48, 1, -35, 35, 20,-20,  35, 25,-35,-25,  3,48,52, 0, 0, 0 },
        // 14: Deep sub-space ambience
        { "AMBIENCE",  32, 69,104, 21,  0,12, 0, 7,  0, 8, 4,11,  56,36,44,  48,62,68,68, 99,94,90,  58,66,70, 2, -60, 55,-50, 58,  55,-58, 52,-48,  3,16,68, 0, 0, 0 },
        // 15: Crisp synth clav / funk keys
        { "VECTCLAV",  34, 47, 83, 27,  0, 0,12, 0,  0, 3, 2, 5,  62,34,64,   0,18,28,16, 99,52,18,   6,16,26, 0, -58, 58, 10,-10,  48,-48,-10, 10,  0,24,30, 0, 0, 0 },
        // 16: Crystalline vector wave sequence
        { "WAVEMORF",  35, 65, 92,116,  0, 0,12, 0,  0, 4, 2, 7,  76,30,40,  10,30,40,44, 99,86,80,  26,28,30, 2, -62, 62, 62,-62,  62, 62,-62,-62,  3,30,48, 0, 0, 0 },
        // 17: Warm Curtis 24dB poly synth
        { "CURTIS 8",  33, 33, 34, 32,  0, 0, 0, 0,  0, 9,16, 4,  52,32,56,   4,26,38,34, 99,82,72,  24,38,46, 0, -35, 35, 10,-10,  30,-30, 15,  0,  3,24,52, 0, 0, 0 },
        // 18: Metallic industrial clang
        { "METALLIC",  11, 79,108,123,  0, 7,14, 0,  0, 5, 9, 3,  80,44,50,   0,32,48,46, 99,58,24,  18,34,44, 1, -60, 58,-30, 40,  58,-52, 42,-48,  3,36,44, 0, 0, 0 },
        // 19: Dreamy fifths pad
        { "FIFTHPAD",  33, 51, 80, 32,  0, 7,12, 0,  0, 6, 3, 9,  66,22,38,  32,48,58,56, 99,90,84,  48,58,64, 1, -50, 48, 25,-35,  45,-40,-35, 35,  3,22,56, 0, 0, 0 },
        // 20: Crisp digital harpsichord
        { "VSHARPSI",  34, 59, 89, 25,  0,12, 0, 0,  0, 2, 1, 3,  88,12,24,   0,26,40,22, 99,48,14,  10,24,36, 0, -56, 54, 20,  0,  52,-48,-10,  0,  3,28,32, 0, 0, 0 },
        // 21: Sci-fi radar / arpeggio pulse
        { "STARARP ",  34, 71,102, 15,  0,12, 0, 7,  0, 3, 6, 2,  64,46,58,   0,16,24,20, 99,58,20,  16,24,30, 2, -62, 60,-50, 55,  60,-55, 50,-55,  3,34,48, 0, 0, 0 },
        // 22: Soft velvet Rhodes pad
        { "VELVETVS",  32, 44, 68, 17,  0, 0,12, 0,  0, 5, 2, 7,  60,16,32,  14,38,50,48, 99,82,70,  40,52,58, 1, -44, 40, 22,-32,  38, 18,-42,-20,  3,24,54, 0, 0, 0 },
        // 23: Bright synthwave stab
        { "SYNTHWAV",  33, 34, 53, 84,  0, 0,12, 0,  0, 7,12, 4,  62,28,62,   0,20,30,24, 99,68,36,  12,26,38, 0, -52, 48, 18,-12,  46,-42, 12,  0,  3,32,46, 0, 0, 0 },
        // 24: Acoustic-ish digital marimba
        { "VSMARIMB",  32, 61, 87,  6,  0,12,19, 0,  0, 1, 2, 1,  78,16,38,   0,16,26,22, 99,32, 4,   6,14,22, 0, -60, 52, 10,  0,  54,-50,-10,  0,  0,20,20, 0, 0, 0 },
        // 25: Ice crystal shimmer
        { "ICEGLASS",  75, 96,115, 13, 12,12, 0, 0,  0, 4, 8, 2,  86,28,36,  28,46,56,60, 99,86,78,  44,54,60, 2, -58, 56,-42, 48,  52,-48, 46,-52,  3,26,60, 0, 0, 0 },
        // 26: Deep resonant sweep
        { "REZSWEEP",  33, 39, 63, 99,  0, 0, 0,12,  0, 8,14, 6,  38,68,72,  22,48,58,50, 99,90,82,  38,50,58, 1, -54, 52, 20,-42,  48,-44,-30, 32,  3,22,52, 0, 0, 0 },
        // 27: Classic vocal ahh synth
        { "VOXFORM ",  19, 20, 22, 77,  0, 0,12, 0,  0, 5, 3, 8,  68,24,28,  26,42,50,48, 99,88,82,  44,54,60, 1, -46, 46, 26,-36,  42,-36,-32, 34,  3,26,50, 0, 0, 0 },
        // 28: Gritty 12-bit aliasing lead
        { "ALIAS12B",  85,105,120, 30,  0,12, 0, 7,  0, 4, 8, 2,  90,34,30,   0,18,28,22, 99,84,78,  18,28,36, 1, -58, 56, 30,-44,  52,-50, 28,-38,  3,30,42, 0,14, 0 },
        // 29: Warm analog cello / bowed strings
        { "VS CELLO",  33, 46, 57, 32,  0, 0, 0, 0,  0, 5, 9, 2,  56,22,42,  26,38,48,40, 99,86,80,  36,48,54, 0, -40, 38, 15,-20,  36,-28, 10,  0,  3,22,46, 0, 0, 0 },
        // 30: Pure 4-corner Vector Lab (Cos / Saw / Sqr / Bell)
        { "VECT LAB",  32, 33, 34, 74,  0, 0, 0, 0,  0, 2, 4, 1,  88,16,24,   2,24,36,32, 99,90,85,  30,40,50, 0,   0,  0,  0,  0,   0,  0,  0,  0,  0,24,35, 0, 0, 0 },
        // 31: Clean Init Patch (Basic)
        { "INIT VS ",  32, 33, 34, 35,  0, 0, 0, 0,  0, 0, 0, 0,  99, 0, 0,   0, 0, 0, 0, 99,99,99,   0, 0, 0, 0,   0,  0,  0,  0,   0,  0,  0,  0,  0,40,45, 0, 0, 0 },
    };

    constexpr int numSpecs = static_cast<int>(sizeof(specs) / sizeof(specs[0]));
    for (int i = 0; i < 100; ++i) {
        const auto& sp = specs[i % numSpecs];
        auto f = makeBase();
        f[0] = sp.wA; f[1] = sp.wB; f[2] = sp.wC; f[3] = sp.wD;
        f[4] = sp.cA; f[5] = sp.cB; f[6] = sp.cC; f[7] = sp.cD;
        f[8] = sp.fA; f[9] = sp.fB; f[10] = sp.fC; f[11] = sp.fD;
        f[0x0C] = sp.cutoff; f[0x0D] = sp.res; f[0x0E] = sp.fEnv;
        f[0x13] = sp.aR1; f[0x14] = sp.aR2; f[0x15] = sp.aR3; f[0x16] = sp.aR4; f[0x17] = sp.aR4;
        f[0x18] = 0; f[0x19] = sp.aL1; f[0x1A] = sp.aL2; f[0x1B] = sp.aL3;
        f[0x2A] = sp.mR1; f[0x2B] = sp.mR2; f[0x2C] = sp.mR3; f[0x2D] = sp.mR3; f[0x2E] = sp.mR3;
        f[0x2F] = static_cast<uint8_t>(sp.mx0);
        f[0x30] = static_cast<uint8_t>(sp.mx1);
        f[0x31] = static_cast<uint8_t>(sp.mx2);
        f[0x32] = static_cast<uint8_t>(sp.mx3);
        f[0x33] = 0;
        f[0x34] = static_cast<uint8_t>(sp.my0);
        f[0x35] = static_cast<uint8_t>(sp.my1);
        f[0x36] = static_cast<uint8_t>(sp.my2);
        f[0x37] = static_cast<uint8_t>(sp.my3);
        f[0x38] = 0;
        f[0x39] = sp.mLoop;
        f[0x40] = sp.unison;
        f[0x41] = sp.glide;
        f[0x42] = sp.chorusOn;
        f[0x43] = sp.cRate;
        f[0x44] = sp.cDepth;
        setProgramName(f, sp.name);
        packProgram(i, f);
    }

    updateNvramChecksum();
}

void ProphetVsBoard::handleDacWrite(uint32_t offset, uint16_t val) {
    // $E700..$E73E: 32 words = 8 voices x 4 oscillators (A,B,C,D) CEM5510 mix gains
    if (offset < 0x40u) {
        int idx = static_cast<int>(offset >> 1);
        dac_.mixGain[idx >> 2][idx & 3] = val;
    } else if (offset < 0x50u) {
        dac_.vcaCv[(offset - 0x40u) >> 1] = val;
    } else if (offset < 0x60u) {
        dac_.vcfCv[(offset - 0x50u) >> 1] = val;
    } else if (offset < 0x70u) {
        dac_.panCv[(offset - 0x60u) >> 1] = val;
    } else {
        switch (offset) {
            case 0x70u: dac_.resLeft = val; break;
            case 0x72u: dac_.resRight = val; break;
            case 0x74u: dac_.chorusLfoL = val; break;
            case 0x76u: dac_.chorusLfoR = val; break;
            case 0x78u: dac_.masterVolL = val; break;
            case 0x7Au: dac_.masterVolR = val; break;
            default: break;
        }
    }
}

void ProphetVsBoard::handleI625WriteWord(uint32_t offset, uint16_t val) {
    if (offset >= 0x80u) return;
    int voice = static_cast<int>(offset >> 4);
    int chip  = static_cast<int>((offset >> 2) & 3u);
    bool isFreq = (offset & 2u) != 0;

    auto& c = i625_[chip];
    if (!isFreq) {
        if (val & 0x8000u) {
            // Wave RAM Write Address latch (bit 10=bank, bit 9=hi/lo, bits 8..0=addr 0..511)
            c.writeAddrReg = val;
        } else if (val & 0x4000u) {
            // Full control register write (bit 3=noise, bit 2=bank, bits 1..0=octave table)
            c.voices[voice].ctrl = val;
        } else {
            // Fast IRQ1 octave-table update: preserve latched bank (bit 2) & noise (bit 3)
            c.voices[voice].ctrl = static_cast<uint16_t>((c.voices[voice].ctrl & 0xFFFCu) | (val & 0x0003u));
        }
    } else {
        c.voices[voice].freqInc = val;
    }
}

void ProphetVsBoard::handleI625WaveData(int chip, uint8_t val) {
    auto& c = i625_[chip & 3];
    uint16_t reg = c.writeAddrReg;
    int bank = (reg & 0x0400u) ? 1 : 0;
    bool isHi = (reg & 0x0200u) != 0;
    int idx = (bank << 9) | (reg & 0x01FFu);

    if (isHi) c.ramHi[idx] = val;
    else      c.ramLo[idx] = val;

    // Reconstruct 12-bit signed sample immediately (hi byte << 4 | lo high nibble >> 4)
    uint16_t u12 = static_cast<uint16_t>((static_cast<uint16_t>(c.ramHi[idx]) << 4) | (c.ramLo[idx] >> 4));
    c.wave12[idx] = static_cast<int16_t>((u12 & 0x0800u) ? (u12 | 0xF000u) : u12);
}

uint8_t ProphetVsBoard::read8(uint32_t addr) {
    addr &= 0x00FFFFFFu;

    // 64 KB Firmware ROM ($000000..$00FFFF)
    if (addr < kRomSize) {
        return rom_[addr];
    }

    // 16 KB Virtual RAM Cartridge ($010000..$013FFF)
    if (addr >= 0x010000u && addr < 0x014000u) {
        return cartRam_[addr - 0x010000u];
    }

    // Boot cartridge signature check ($014000..$015FFF -> no boot ROM)
    if (addr >= 0x014000u && addr < 0x016000u) {
        return 0xFFu;
    }

    // 16 KB Battery-Backed NVRAM ($FF8000..$FFBFFF)
    if (addr >= 0xFF8000u && addr < 0xFFC000u) {
        return nvram_[addr - 0xFF8000u];
    }

    // 4 KB Work RAM ($FFC000..$FFCFFF)
    if (addr >= 0xFFC000u && addr < 0xFFD000u) {
        return workRam_[addr - 0xFFC000u];
    }

    // Hardware I/O ($FFE000..$FFEFFF)
    if (addr >= 0xFFE000u && addr < 0xFFF000u) {
        uint32_t page = (addr >> 8) & 0x0Fu;
        switch (page) {
            case 0x0: // MC6850 MIDI ACIA ($E001 Status, $E003 Data)
                if ((addr & 3u) == 1u) return acia_.readStatus();
                if ((addr & 3u) == 3u) return acia_.readData();
                return 0xFFu;

            case 0x1: // HD44780 16x2 LCD ($E101 Status, $E103 Data)
                if ((addr & 3u) == 1u) return lcd_.readStatus();
                if ((addr & 3u) == 3u) return lcd_.readData();
                return 0x00u;

            case 0x2: { // MC68B01 Keyboard Scanner FIFO ($E201)
                if (!keyFifo_.empty()) {
                    uint8_t b = keyFifo_.front();
                    keyFifo_.pop_front();
                    if (keyFifo_.empty()) irq2Pending_ = false;
                    return b;
                }
                irq2Pending_ = false;
                return 0x00u; // Empty terminator checked by IRQ2 ($1048 bne $1030)
            }

            case 0x3: { // 7x8 Front-Panel Switch Matrix + Pedals ($E302..$E30F)
                if ((addr & 1u) == 0u) {
                    // Even address: b0=!arpFootswitch, b1=!sustainPedal, b2=cartWriteProtect
                    uint8_t st = 0;
                    if (!arpFootswitchDown_) st |= 0x01u;
                    if (!sustainDown_)       st |= 0x02u;
                    if (cartWriteProtect_)   st |= 0x04u;
                    return st;
                } else {
                    int row = static_cast<int>(((addr - 0xFFE302u) >> 1));
                    if (row >= 0 && row < 7) return switchRows_[row];
                    return 0x00u;
                }
            }

            case 0x6: { // ADC Start Conversion ($E600..$E60E)
                int ch = static_cast<int>((addr & 0x0Eu) >> 1);
                adcLatchedResult_ = adcValues_[ch & 7];
                return 0x00u;
            }

            case 0xC: // IRQ1 Acknowledge ($EC00)
                irq1Pending_ = false;
                return 0x00u;

            case 0xD: // I-625 Reset / Sync strobe ($ED00)
            case 0xE: // Watchdog / Reset strobe ($EE00)
                return 0x00u;

            case 0xF: // ADC Data Register ($EF01)
                return adcLatchedResult_;

            default:
                return 0xFFu;
        }
    }

    return 0xFFu;
}

uint16_t ProphetVsBoard::read16(uint32_t addr) {
    addr &= 0x00FFFFFFu;

    if (addr + 1 < kRomSize) {
        return static_cast<uint16_t>((rom_[addr] << 8) | rom_[addr + 1]);
    }
    if (addr >= 0xFF8000u && addr + 1 < 0xFFC000u) {
        size_t o = addr - 0xFF8000u;
        return static_cast<uint16_t>((nvram_[o] << 8) | nvram_[o + 1]);
    }
    if (addr >= 0xFFC000u && addr + 1 < 0xFFD000u) {
        size_t o = addr - 0xFFC000u;
        return static_cast<uint16_t>((workRam_[o] << 8) | workRam_[o + 1]);
    }
    if (addr >= 0x010000u && addr + 1 < 0x014000u) {
        size_t o = addr - 0x010000u;
        return static_cast<uint16_t>((cartRam_[o] << 8) | cartRam_[o + 1]);
    }

    // I/O word reads: handle $E600/$EC00/$ED00/$EE00 cleanly without double side-effects
    if (addr >= 0xFFE600u && addr < 0xFFE610u) {
        int ch = static_cast<int>((addr & 0x0Eu) >> 1);
        adcLatchedResult_ = adcValues_[ch & 7];
        return 0;
    }
    if (addr == 0xFFEC00u) {
        irq1Pending_ = false;
        return 0;
    }
    if (addr == 0xFFED00u || addr == 0xFFEE00u) {
        return 0;
    }

    uint16_t hi = read8(addr);
    uint16_t lo = read8(addr + 1);
    return static_cast<uint16_t>((hi << 8) | lo);
}

void ProphetVsBoard::write8(uint32_t addr, uint8_t val) {
    addr &= 0x00FFFFFFu;

    if (addr >= 0x010000u && addr < 0x014000u) {
        if (!cartWriteProtect_) cartRam_[addr - 0x010000u] = val;
        return;
    }
    if (addr >= 0xFF8000u && addr < 0xFFC000u) {
        nvram_[addr - 0xFF8000u] = val;
        return;
    }
    if (addr >= 0xFFC000u && addr < 0xFFD000u) {
        workRam_[addr - 0xFFC000u] = val;
        return;
    }
    if (addr >= 0xFFE000u && addr < 0xFFF000u) {
        uint32_t page = (addr >> 8) & 0x0Fu;
        switch (page) {
            case 0x0:
                if ((addr & 3u) == 1u) acia_.writeControl(val);
                else if ((addr & 3u) == 3u) acia_.writeData(val);
                break;
            case 0x1:
                if ((addr & 3u) == 1u) lcd_.writeCommand(val);
                else if ((addr & 3u) == 3u) lcd_.writeData(val);
                break;
            case 0x4:
                if ((addr & 1u) == 0u) latchE400_ = static_cast<uint16_t>((val << 8) | (latchE400_ & 0xFFu));
                else                   latchE400_ = static_cast<uint16_t>((latchE400_ & 0xFF00u) | val);
                break;
            case 0x5:
                if ((addr & 1u) == 0u) latchE500_ = static_cast<uint16_t>((val << 8) | (latchE500_ & 0xFFu));
                else                   latchE500_ = static_cast<uint16_t>((latchE500_ & 0xFF00u) | val);
                break;
            case 0x8: case 0x9: case 0xA: case 0xB:
                // I-625 Wave RAM Data Write ($E801, $E901, $EA01, $EB01)
                handleI625WaveData(static_cast<int>(page - 0x8u), val);
                break;
            case 0xC:
                irq1Pending_ = false;
                break;
            default:
                break;
        }
    }
}

void ProphetVsBoard::write16(uint32_t addr, uint16_t val) {
    addr &= 0x00FFFFFFu;

    if (addr >= 0x010000u && addr + 1 < 0x014000u) {
        if (!cartWriteProtect_) {
            size_t o = addr - 0x010000u;
            cartRam_[o]     = static_cast<uint8_t>(val >> 8);
            cartRam_[o + 1] = static_cast<uint8_t>(val & 0xFFu);
        }
        return;
    }
    if (addr >= 0x016000u && addr < 0x016080u) {
        handleI625WriteWord(addr - 0x016000u, val);
        return;
    }
    if (addr >= 0xFF8000u && addr + 1 < 0xFFC000u) {
        size_t o = addr - 0xFF8000u;
        nvram_[o]     = static_cast<uint8_t>(val >> 8);
        nvram_[o + 1] = static_cast<uint8_t>(val & 0xFFu);
        return;
    }
    if (addr >= 0xFFC000u && addr + 1 < 0xFFD000u) {
        size_t o = addr - 0xFFC000u;
        workRam_[o]     = static_cast<uint8_t>(val >> 8);
        workRam_[o + 1] = static_cast<uint8_t>(val & 0xFFu);
        return;
    }
    if (addr >= 0xFFE000u && addr < 0xFFF000u) {
        uint32_t page = (addr >> 8) & 0x0Fu;
        switch (page) {
            case 0x4:
                latchE400_ = val;
                return;
            case 0x5:
                latchE500_ = val;
                return;
            case 0x7:
                handleDacWrite(addr & 0xFFu, val);
                return;
            case 0xC:
                irq1Pending_ = false;
                return;
            default:
                break;
        }
    }

    write8(addr, static_cast<uint8_t>(val >> 8));
    write8(addr + 1, static_cast<uint8_t>(val & 0xFFu));
}

} // namespace pvs
