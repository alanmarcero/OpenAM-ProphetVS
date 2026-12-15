#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <string>

namespace pvs {

// Authentic Hitachi HD44780 16x2 dot-matrix LCD/VFD controller as mapped at
// $E101 (Control/Status) and $E103 (Data) on the Prophet VS mainboard.
class Hd44780Lcd {
public:
    Hd44780Lcd() { reset(); }

    void reset() {
        ddram_.fill(' ');
        cgram_.fill(0);
        addr_ = 0;
        inCgram_ = false;
        increment_ = true;
        displayOn_ = false;
        cursorOn_ = false;
        blinkOn_ = false;
        displayShift_ = 0;
    }

    uint8_t readStatus() const {
        // Bit 7 = busy flag (always ready = 0); bits 6..0 = address counter
        return static_cast<uint8_t>(addr_ & 0x7F);
    }

    uint8_t readData() {
        uint8_t v = 0;
        if (inCgram_) {
            v = cgram_[addr_ & 0x3F];
            addr_ = static_cast<uint8_t>((addr_ + (increment_ ? 1 : -1)) & 0x3F);
        } else {
            v = ddram_[addr_ & 0x7F];
            addr_ = static_cast<uint8_t>((addr_ + (increment_ ? 1 : -1)) & 0x7F);
        }
        return v;
    }

    void writeCommand(uint8_t cmd) {
        if (cmd == 0x01) {
            // Clear display
            ddram_.fill(' ');
            addr_ = 0;
            inCgram_ = false;
            displayShift_ = 0;
        } else if ((cmd & 0xFE) == 0x02) {
            // Return home
            addr_ = 0;
            inCgram_ = false;
            displayShift_ = 0;
        } else if ((cmd & 0xFC) == 0x04) {
            // Entry mode set
            increment_ = (cmd & 0x02) != 0;
        } else if ((cmd & 0xF8) == 0x08) {
            // Display ON/OFF control
            displayOn_ = (cmd & 0x04) != 0;
            cursorOn_  = (cmd & 0x02) != 0;
            blinkOn_   = (cmd & 0x01) != 0;
        } else if ((cmd & 0xF0) == 0x10) {
            // Cursor / display shift
            bool sc = (cmd & 0x08) != 0;
            bool rl = (cmd & 0x04) != 0;
            if (sc) {
                displayShift_ = (displayShift_ + (rl ? -1 : 1)) & 0x3F;
            } else {
                addr_ = static_cast<uint8_t>((addr_ + (rl ? 1 : -1)) & 0x7F);
            }
        } else if ((cmd & 0xE0) == 0x20) {
            // Function set (8-bit, 2-line, 5x8)
        } else if ((cmd & 0xC0) == 0x40) {
            // Set CGRAM address (6-bit)
            inCgram_ = true;
            addr_ = static_cast<uint8_t>(cmd & 0x3F);
        } else if ((cmd & 0x80) != 0) {
            // Set DDRAM address (7-bit)
            inCgram_ = false;
            addr_ = static_cast<uint8_t>(cmd & 0x7F);
        }
    }

    void writeData(uint8_t data) {
        if (inCgram_) {
            cgram_[addr_ & 0x3F] = data;
            addr_ = static_cast<uint8_t>((addr_ + (increment_ ? 1 : -1)) & 0x3F);
        } else {
            ddram_[addr_ & 0x7F] = data;
            addr_ = static_cast<uint8_t>((addr_ + (increment_ ? 1 : -1)) & 0x7F);
        }
    }

    // Raw 16x2 bytes (preserving custom CGRAM indices 0..7)
    void getRawLines(std::array<uint8_t, 16>& line0, std::array<uint8_t, 16>& line1) const {
        for (int i = 0; i < 16; ++i) {
            line0[i] = ddram_[(0x00 + i) & 0x7F];
            line1[i] = ddram_[(0x40 + i) & 0x7F];
        }
    }

    // Printable ASCII lines for diagnostics/testing
    std::string getLineAscii(int row) const {
        std::string s(16, ' ');
        int base = (row == 0) ? 0x00 : 0x40;
        for (int i = 0; i < 16; ++i) {
            uint8_t c = ddram_[(base + i) & 0x7F];
            if (c >= 0x20 && c < 0x7F) {
                s[i] = static_cast<char>(c);
            } else if (c < 8) {
                // Prophet VS custom voice-panning/X glyphs
                static constexpr char kCgramFallback[8] = { '[', '|', ']', '-', 'X', '#', '#', '#' };
                s[i] = kCgramFallback[c];
            } else {
                s[i] = ' ';
            }
        }
        return s;
    }

    const std::array<uint8_t, 64>& cgram() const { return cgram_; }
    bool displayOn() const { return displayOn_; }
    bool cursorOn() const { return cursorOn_; }
    bool blinkOn() const { return blinkOn_; }
    int cursorRow() const { return (!inCgram_ && (addr_ & 0x40)) ? 1 : 0; }
    int cursorCol() const { return (!inCgram_) ? (addr_ & 0x3F) : -1; }

private:
    std::array<uint8_t, 128> ddram_{};
    std::array<uint8_t, 64> cgram_{};
    uint8_t addr_ = 0;
    bool inCgram_ = false;
    bool increment_ = true;
    bool displayOn_ = false;
    bool cursorOn_ = false;
    bool blinkOn_ = false;
    int displayShift_ = 0;
};

} // namespace pvs
