#pragma once
#include <cstddef>
#include "Acia6850.h"
#include "Cpu68k.h"
#include "Hd44780Lcd.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace pvs {

// Every physical front-panel switch on the Prophet VS,
// encoded as (row * 8 + bit) matching the 7x8 matrix at $E303..$E30F.
enum class ButtonId : int {
    // Row 0 ($E303)
    FilterCutoff   = 0 * 8 + 0,
    FilterEnvAmt   = 0 * 8 + 1,
    FilterRes      = 0 * 8 + 2,
    OscFine        = 0 * 8 + 3,
    OscCoarse      = 0 * 8 + 4,
    OscWave        = 0 * 8 + 5,
    Enter          = 0 * 8 + 6,
    SelectOsc      = 0 * 8 + 7,

    // Row 1 ($E305)
    Split          = 1 * 8 + 0,
    Double         = 1 * 8 + 1,
    Link           = 1 * 8 + 2,
    Store          = 1 * 8 + 3,
    CompareMix     = 1 * 8 + 4,
    Name           = 1 * 8 + 5,
    EditWaveform   = 1 * 8 + 6,

    // Row 2 ($E307)
    SelectEnv      = 2 * 8 + 0,
    SelectLfo      = 2 * 8 + 1,
    ModSource      = 2 * 8 + 2,
    ModDest        = 2 * 8 + 3,

    // Row 3 ($E309)
    PitchWheelRng  = 3 * 8 + 0,
    MasterTune     = 3 * 8 + 1,
    ChorusRateDep  = 3 * 8 + 2,
    ChorusLeft     = 3 * 8 + 3,
    ChorusRight    = 3 * 8 + 4,
    ProgramVol     = 3 * 8 + 5,
    Glide          = 3 * 8 + 6,
    VoicePan       = 3 * 8 + 7,

    // Row 4 ($E30B)
    EnvPoint       = 4 * 8 + 0,
    EnvRate        = 4 * 8 + 1,
    EnvLevel       = 4 * 8 + 2,
    EnvLoop        = 4 * 8 + 3,
    EnvRepeat      = 4 * 8 + 4,
    LfoShape       = 4 * 8 + 5,
    LfoRate        = 4 * 8 + 6,
    Unison         = 4 * 8 + 7,

    // Row 5 ($E30D)
    MidiOptions    = 5 * 8 + 0,
    MidiChannels   = 5 * 8 + 1,
    ArpOptions     = 5 * 8 + 2,
    ArpHold        = 5 * 8 + 3,
    ArpOn          = 5 * 8 + 4,
    CartInt        = 5 * 8 + 5,
    Key8           = 5 * 8 + 6,
    Key9           = 5 * 8 + 7,

    // Row 6 ($E30F)
    Key0           = 6 * 8 + 0,
    Key1           = 6 * 8 + 1,
    Key2           = 6 * 8 + 2,
    Key3           = 6 * 8 + 3,
    Key4           = 6 * 8 + 4,
    Key5           = 6 * 8 + 5,
    Key6           = 6 * 8 + 6,
    Key7           = 6 * 8 + 7,
};

// State of one custom I-625 Digital Oscillator Chip (one per Osc A/B/C/D,
// time-division multiplexed across all 8 voices).
struct I625ChipState {
    // 2 banks (Voices 0..3 vs 4..7) x 4 octave tables (step 1,2,4,8) x 128 samples (12-bit signed)
    // Stored as raw 8-bit hi + 4-bit lo nibble bytes just like the real hardware SRAM!
    std::array<uint8_t, 1024> ramHi{}; // bank(0..1)*512 + table(0..3)*128 + idx(0..127)
    std::array<uint8_t, 1024> ramLo{}; // high nibble holds lower 4 bits of 12-bit sample
    std::array<int16_t, 1024> wave12{}; // reconstructed 12-bit signed (-2048..+2047)

    // Latched write address register (from voice 0's control word when bit 15 = 1)
    uint16_t writeAddrReg = 0;

    // Live per-voice registers written by 68000 to $016000 + voice*16 + chip*4
    struct VoiceReg {
        uint16_t ctrl = 0;       // bits 1..0: octave table (0..3), bit 2: bank (0..1), bit 3: noise
        uint16_t freqInc = 0;    // 16-bit phase increment (at 31,250 Hz voice clock, 19-bit accum)
    };
    std::array<VoiceReg, 8> voices{};
};

// Live analog control voltages latched into the 4x CEM5510 + 2x CEM5530 S&H banks ($E700..$E77A).
struct DacBankState {
    std::array<std::array<uint16_t, 4>, 8> mixGain{}; // $E700..$E73E: [voice][osc A..D]
    std::array<uint16_t, 8> vcaCv{};                  // $E740..$E74E: CEM3379 VCA CV
    std::array<uint16_t, 8> vcfCv{};                  // $E750..$E75E: CEM3379 Cutoff CV
    std::array<uint16_t, 8> panCv{};                  // $E760..$E76E: CEM3379 Pan CV (0x8000=center)
    uint16_t resLeft = 0;                             // $E770: VCF Resonance Voices 0..3
    uint16_t resRight = 0;                            // $E772: VCF Resonance Voices 4..7
    uint16_t chorusLfoL = 0x8000;                     // $E774: BBD Chorus LFO Left
    uint16_t chorusLfoR = 0x8000;                     // $E776: BBD Chorus LFO Right
    uint16_t masterVolL = 0;                          // $E778: Master Output Left
    uint16_t masterVolR = 0;                          // $E77A: Master Output Right
};

// Complete Prophet VS hardware mainboard emulator.
class ProphetVsBoard : public Bus68k {
public:
    static constexpr double kCpuClockHz    = 8000000.0;              // 8.000 MHz MC68000
    static constexpr int    kIrq1Divisor   = 8192;                   // 8 MHz / 8192 = 976.5625 Hz IRQ1 (F_eng = 244.14 Hz)
    static constexpr double kIrq1Hz        = kCpuClockHz / kIrq1Divisor;
    static constexpr double kVoiceClockHz  = 31250.0;                // 8 MHz / 256 = 31.25 kHz / voice
    static constexpr size_t kRomSize       = 65536;
    static constexpr size_t kNvramSize     = 16384;
    static constexpr size_t kWorkRamSize   = 4096;
    static constexpr size_t kCartRamSize   = 16384;

    ProphetVsBoard();
    ProphetVsBoard(const ProphetVsBoard&) = delete;
    ProphetVsBoard& operator=(const ProphetVsBoard&) = delete;

    // ROM loading (never bundled; user supplies v1.2 High/Low EPROMs or interleaved 64KB image)
    bool loadRomSplit(const uint8_t* msb32k, size_t msbLen, const uint8_t* lsb32k, size_t lsbLen);
    bool loadRomInterleaved(const uint8_t* rom64k, size_t len);
    bool romLoaded() const { return romLoaded_; }

    // Cold/warm boot (if initFactoryIfInvalid is true and NVRAM checksum fails, populates
    // a rich curated bank of native Prophet VS vector patches + user waveforms!)
    void reset(bool initFactoryIfInvalid = true);
    void bootToReady(int maxCycles = 12000000);

    // Advance the 8 MHz 68000 + timers + ACIA + button holds by at least `cpuCycles` cycles; returns actual executed.
    int stepCycles(int cpuCycles);

    // Front-panel & performance controls
    void setButtonHeld(ButtonId btn, bool held);
    void tapButton(ButtonId btn, int holdMs = 35);
    void pressButtonCombo(ButtonId modifier, ButtonId key, int holdMs = 45);
    void setSustainPedal(bool down);
    void setArpFootswitch(bool down);

    // Direct 8-channel ADC inputs (0.0..1.0 normalized, or -1.0..+1.0 for bipolar)
    void setPitchWheel(float bipolar);     // -1..+1 (0 = center)
    void setModWheel(float unipolar);      //  0..1
    void setJoystick(float x, float y);    // -1..+1, -1..+1 (0,0 = center; X=A..C, Y=B..D)
    void setDataSlider(float unipolar);    //  0..1
    void setMasterVolume(float unipolar);  //  0..1
    void setStereoBalance(float bipolar);  // -1..+1 (0 = center)
    void setPressure(float unipolar);      //  0..1

    // Local 61-key MC68B01 keyboard scanner ($E201 / IRQ2)
    void keyboardNoteOn(int midiNote, int velocity);
    void keyboardNoteOff(int midiNote);

    // MIDI In / Out via MC6850 ACIA ($E001/$E003 / IRQ3)
    void sendMidiIn(const uint8_t* bytes, size_t len);
    size_t pendingMidiRxCount() const noexcept { return acia_.pendingRxCount(); }
    bool midiInIdle() const noexcept { return acia_.pendingRxCount() == 0 && midiInRingFill() == 0; }
    bool hasPendingButton() const noexcept {
        return std::any_of(buttonReleaseCountdown_.begin(), buttonReleaseCountdown_.end(),
                           [](int c) { return c > 0; });
    }
    bool isButtonHeld(ButtonId btn) const noexcept {
        const int idx = static_cast<int>(btn);
        if (idx < 0 || idx >= 56)
            return false;
        return (switchRows_[static_cast<size_t>(idx >> 3)] & static_cast<uint8_t>(1u << (idx & 7))) != 0u;
    }
    bool popMidiOutByte(uint8_t& out) noexcept { return acia_.popMidiOutByte(out); }
    std::vector<uint8_t> drainMidiOut() { return acia_.drainMidiOut(); }
    void setTurboMidi(bool turbo) noexcept { acia_.setTurboMidi(turbo); }

    // Program selection & NVRAM / Cartridge / SysEx helpers
    void selectProgram(int prog0to99);
    void selectProgramNoRom(int prog0to99, bool fromCart);
    void setCartModeNoRom(bool cart);
    int  currentProgram() const;
    std::string getProgramName(int prog0to99) const;
    std::string getProgramNameInBank(int prog0to99, bool fromCart) const;
    std::string getCurrentProgramName() const;
    void populateCuratedVectorBank();
    void loadProgramBank(const uint8_t* bank8200, bool toCartridge);
    void loadWaveBank(const uint8_t* waves6144, bool toCartridge);
    void loadSingleProgram(int prog0to99, const uint8_t* packed82, bool toCartridge);
    std::array<uint8_t, 82> exportPackedProgram(int prog0to99, bool fromCartridge) const;
    void updateNvramChecksum();
    bool verifyNvramChecksum() const;
    void keepLcdBacklightAwake() noexcept;

    // NVRAM, ROM, Edit Buffer & Cartridge serialization
    const std::array<uint8_t, kRomSize>& rom() const noexcept { return rom_; }
    const std::array<uint8_t, kNvramSize>& nvram() const { return nvram_; }
    void loadNvram(const uint8_t* data, size_t len);
    const std::array<uint8_t, kCartRamSize>& cartRam() const noexcept { return cartRam_; }
    void loadCartRam(const uint8_t* data, size_t len) noexcept {
        if (!data || len == 0) return;
        const size_t n = std::min(len, kCartRamSize);
        for (size_t i = 0; i < n; ++i) cartRam_[i] = data[i];
        cartRam_[0x3FF8] = 'V';
        cartRam_[0x3FFA] = 'S';
        cartRam_[0x3FFC] = 0x03;
    }
    std::array<uint8_t, 116> captureEditBuffer() const noexcept {
        std::array<uint8_t, 116> out{};
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = deferredEdit_[i].pending ? deferredEdit_[i].value : workRam_[i];
        return out;
    }
    void restoreEditBuffer(const std::array<uint8_t, 116>& buf) noexcept { writeEditBuffer(buf, false); }
    // OS r1.2 ignores an NRPN value that is already in RAM.
    void deferEditBuffer(const std::array<uint8_t, 116>& buf) noexcept { writeEditBuffer(buf, true); }
    void syncNoRomLeds() noexcept;
    void setWorkRamByte(uint16_t addr, uint8_t val) noexcept { workRam_[addr & 0x0FFFu] = val; }

    // Live hardware state inspection (for DSP & UI)
    const std::array<I625ChipState, 4>& i625() const { return i625_; }
    const DacBankState& dac() const { return dac_; }
    const Hd44780Lcd& lcd() const { return lcd_; }
    const Cpu68k& cpu() const { return cpu_; }

    uint16_t latchE400() const { return latchE400_; }
    uint16_t latchE500() const { return latchE500_; }
    bool audioUnmuted() const { return (latchE400_ & 0x0400u) != 0; }
    bool chorusLeftOn() const { return (latchE400_ & 0x0100u) != 0; }
    bool chorusRightOn() const { return (latchE400_ & 0x0200u) != 0; }
    // Schematic SD2400-3 U320 D11 -> BKLT EN (active-high EL LCD backlight enable).
    bool lcdBacklightOn() const { return (latchE400_ & 0x0800u) != 0; }
    int  sevenSegLeftDigit() const { return latchE400_ & 0x0Fu; }         // 0..9, 0xA/0xF = blank
    int  sevenSegRightDigit() const { return (latchE400_ >> 4) & 0x0Fu; } // 0..9, 0xA/0xF = blank
    bool ledSplit() const     { return (latchE500_ & 0x0001u) == 0; }
    bool ledDouble() const    { return (latchE500_ & 0x0002u) == 0; }
    bool ledWrite() const     { return (latchE500_ & 0x0004u) == 0; }
    bool ledChorusL() const   { return (latchE500_ & 0x0008u) == 0; }
    bool ledChorusR() const   { return (latchE500_ & 0x0010u) == 0; }
    bool ledCart() const      { return (latchE500_ & 0x0020u) == 0; }
    bool ledArpHold() const   { return (latchE500_ & 0x0040u) == 0; }
    bool ledArpOn() const     { return (latchE500_ & 0x0080u) == 0; }
    bool ledCompare() const   { return (latchE500_ & 0x0100u) == 0; }
    bool ledWaveform() const  { return (latchE500_ & 0x0200u) == 0; }

    // Live edit buffer & telemetry read straight from 68000 Work RAM ($C000..$CFFF)
    uint8_t workRamByte(uint16_t addr) const { return workRam_[addr & 0x0FFFu]; }
    uint16_t workRamWord(uint16_t addr) const {
        uint16_t off = addr & 0x0FFFu;
        return static_cast<uint16_t>((workRam_[off] << 8) | workRam_[(off + 1) & 0x0FFFu]);
    }
    void unpackProgram(int prog0to99, std::array<uint8_t, 116>& outFields) const;
    void unpackProgramFromBank(int prog0to99, bool fromCartridge, std::array<uint8_t, 116>& outFields) const;
    void packProgram(int prog0to99, const std::array<uint8_t, 116>& fields);
    void packProgramToBank(int prog0to99, bool toCartridge, const std::array<uint8_t, 116>& fields);

    // Extract any of the 128 waveforms (0..31 active bank User RAM, 32..126 ROM/preview, 127 Noise).
    void getWaveformSamples(int waveNum, std::array<int16_t, 128>& out12) const;
    void getWaveformSamplesFromBank(int waveNum, bool fromCartridge, std::array<int16_t, 128>& out12) const;

    // Bus68k implementation
    uint8_t  read8(uint32_t addr) override;
    uint16_t read16(uint32_t addr) override;
    void     write8(uint32_t addr, uint8_t val) override;
    void     write16(uint32_t addr, uint16_t val) override;

private:
    void writeEditBuffer(const std::array<uint8_t, 116>& buf, bool defer) noexcept;
    int midiInRingFill() const { return (workRamWord(0xCAB0) - workRamWord(0xCAB2)) & 0xFF; }
    void updateIrqLine();
    void handleDacWrite(uint32_t offset, uint16_t val);
    void handleI625WriteWord(uint32_t offset, uint16_t val);
    void handleI625WaveData(int chip, uint8_t val);
    void initVirtualCartridge();

    Cpu68k cpu_;
    Hd44780Lcd lcd_;
    Acia6850 acia_;

    std::array<uint8_t, kRomSize>     rom_{};
    std::array<uint8_t, kNvramSize>   nvram_{};
    std::array<uint8_t, kWorkRamSize> workRam_{};
    std::array<uint8_t, kCartRamSize> cartRam_{};
    bool romLoaded_ = false;

    struct DeferredEditByte { bool pending = false; uint8_t value = 0; uint8_t before = 0; };
    std::array<DeferredEditByte, 116> deferredEdit_{};
    // OS r1.2 writes an NRPN value up to 18.5k cycles after MIDI In is idle.
    static constexpr int kMidiInSettleCycles = 65536;
    int midiInIdleCycles_ = 0;

    std::array<I625ChipState, 4> i625_{};
    DacBankState dac_{};

    // Hardware latches
    uint16_t latchE400_ = 0x0800;
    uint16_t latchE500_ = 0x03FF;

    // Switch matrix (7 rows x 8 active-high bits) + $E302 special inputs
    std::array<uint8_t, 7> switchRows_{};
    std::array<bool, 56> buttonPhysHeld_{};
    std::array<int, 56> buttonReleaseCountdown_{}; // in CPU cycles
    bool sustainDown_ = false;
    bool arpFootswitchDown_ = false;
    bool cartWriteProtect_ = false;

    // 8-channel ADC ($E600..$E60E -> $EF01)
    std::array<uint8_t, 8> adcValues_{ 0x5C, 0x00, 0x80, 0x80, 0x80, 0xEB, 0x80, 0x00 };
    uint8_t adcLatchedResult_ = 0x5C;

    // MC68B01 Keyboard Scanner FIFO ($E201 -> IRQ2)
    std::deque<uint8_t> keyFifo_;
    bool irq2Pending_ = false;

    // IRQ1 1,953.125 Hz timer ($EC00 ack)
    int irq1Accum_ = 0;
    bool irq1Pending_ = false;
};

} // namespace pvs
