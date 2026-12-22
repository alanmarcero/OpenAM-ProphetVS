#pragma once
#include <cstddef>
#include <array>
#include <cstdint>
#include <deque>
#include <vector>

namespace pvs {

// Authentic Motorola MC6850 ACIA (Asynchronous Communications Interface Adapter)
// mapped at $E001 (Control/Status) and $E003 (TX/RX Data) for MIDI @ 31,250 bps.
// Connected to 68000 Autovector Level 3 IRQ ($006C -> $49E0).
class Acia6850 {
public:
    // 8 MHz / 31250 bps * 10 bits/byte = 2560 CPU cycles per MIDI byte
    static constexpr int kCyclesPerMidiByte = 2560;

    Acia6850() { reset(); }

    void reset() {
        ctrl_ = 0x03; // Master reset
        rxData_ = 0;
        rxFull_ = false;
        txEmpty_ = true;
        overrun_ = false;
        rxQueue_.clear();
        txHead_ = 0;
        txTail_ = 0;
        rxCooldown_ = 0;
        txCooldown_ = 0;
    }

    void setTurboMidi(bool turbo) noexcept { turboMidi_ = turbo; }
    bool turboMidi() const noexcept { return turboMidi_; }

    void pushMidiInByte(uint8_t b) {
        if (rxQueue_.size() < 65536) {
            rxQueue_.push_back(b);
        }
    }

    void pushMidiIn(const uint8_t* data, size_t len) {
        for (size_t i = 0; i < len; ++i) pushMidiInByte(data[i]);
    }

    bool popMidiOutByte(uint8_t& out) noexcept {
        if (txHead_ == txTail_)
            return false;
        out = txRing_[txTail_];
        txTail_ = (txTail_ + 1u) & kTxMask;
        return true;
    }

    std::vector<uint8_t> drainMidiOut() {
        std::vector<uint8_t> out;
        uint8_t b = 0;
        while (popMidiOutByte(b))
            out.push_back(b);
        return out;
    }

    void stepCycles(int cycles, bool holdRx = false) {
        if ((ctrl_ & 0x03) == 0x03) return; // held in master reset

        if (rxCooldown_ > 0) {
            rxCooldown_ -= cycles;
        }
        if (rxCooldown_ <= 0 && !rxQueue_.empty() && !rxFull_ && !holdRx) {
            rxData_ = rxQueue_.front();
            rxQueue_.pop_front();
            rxFull_ = true;
            rxCooldown_ = turboMidi_ ? (kCyclesPerMidiByte / 8) : kCyclesPerMidiByte;
        }

        if (!txEmpty_) {
            txCooldown_ -= cycles;
            if (txCooldown_ <= 0) {
                txEmpty_ = true;
                txCooldown_ = 0;
            }
        }
    }

    uint8_t readStatus() const {
        if ((ctrl_ & 0x03) == 0x03) return 0x02; // TDRE=1 during reset
        uint8_t st = 0;
        if (rxFull_) st |= 0x01;       // Bit 0: RDRF
        if (txEmpty_) st |= 0x02;      // Bit 1: TDRE
        if (overrun_) st |= 0x20;      // Bit 5: OVRN
        if (irqActive()) st |= 0x80;   // Bit 7: IRQ
        return st;
    }

    uint8_t readData() {
        rxFull_ = false;
        overrun_ = false;
        return rxData_;
    }

    void writeControl(uint8_t val) {
        ctrl_ = val;
        if ((val & 0x03) == 0x03) {
            // Master reset clears status & shift registers
            rxFull_ = false;
            txEmpty_ = true;
            overrun_ = false;
            rxCooldown_ = 0;
            txCooldown_ = 0;
        }
    }

    void writeData(uint8_t val) {
        if ((ctrl_ & 0x03) == 0x03) return;
        const size_t next = (txHead_ + 1u) & kTxMask;
        if (next != txTail_) {
            txRing_[txHead_] = val;
            txHead_ = next;
        }
        txEmpty_ = false;
        txCooldown_ = turboMidi_ ? (kCyclesPerMidiByte / 8) : kCyclesPerMidiByte;
    }

    bool irqActive() const {
        if ((ctrl_ & 0x03) == 0x03) return false;
        bool rxIrqEn = (ctrl_ & 0x80) != 0;
        bool txIrqEn = ((ctrl_ & 0x60) == 0x20);
        return (rxIrqEn && (rxFull_ || overrun_)) || (txIrqEn && txEmpty_);
    }

    size_t pendingRxCount() const { return rxQueue_.size() + (rxFull_ ? 1 : 0); }

private:
    uint8_t ctrl_ = 0x03;
    uint8_t rxData_ = 0;
    bool rxFull_ = false;
    bool txEmpty_ = true;
    bool overrun_ = false;
    static constexpr size_t kTxCap = 8192;
    static constexpr size_t kTxMask = kTxCap - 1;
    std::deque<uint8_t> rxQueue_;
    std::array<uint8_t, kTxCap> txRing_{};
    size_t txHead_ = 0;
    size_t txTail_ = 0;
    bool turboMidi_ = true;
    int rxCooldown_ = 0;
    int txCooldown_ = 0;
};

} // namespace pvs
