#pragma once
#include <array>
#include <cstdint>

namespace pvs {

// Bus interface for the Motorola MC68000 (24-bit address bus, big-endian).
struct Bus68k {
    virtual ~Bus68k() = default;
    virtual uint8_t  read8(uint32_t addr) = 0;
    virtual uint16_t read16(uint32_t addr) = 0;
    virtual void     write8(uint32_t addr, uint8_t val) = 0;
    virtual void     write16(uint32_t addr, uint16_t val) = 0;
};

// Complete Motorola MC68000 CPU core (8 MHz on Prophet VS).
// Implements the full MC68000 instruction set, accurate CCR flags (X,N,Z,V,C),
// supervisor/user stacks (SSP/USP), exception processing, and autovectored IRQs 1..7.
class Cpu68k {
public:
    static constexpr uint16_t kFlagC = 0x0001;
    static constexpr uint16_t kFlagV = 0x0002;
    static constexpr uint16_t kFlagZ = 0x0004;
    static constexpr uint16_t kFlagN = 0x0008;
    static constexpr uint16_t kFlagX = 0x0010;
    static constexpr uint16_t kFlagS = 0x2000;
    static constexpr uint16_t kFlagT = 0x8000;

    explicit Cpu68k(Bus68k* bus = nullptr) : bus_(bus) {}

    void setBus(Bus68k* bus) { bus_ = bus; }
    void reset();

    // Execute one instruction and return elapsed MC68000 clock cycles.
    int step();

    // Run until at least `targetCycles` have elapsed; returns actual cycles executed.
    int runCycles(int targetCycles);

    // Set external IPL2..IPL0 interrupt level (0 = none, 1..7 = autovector level).
    void setIrqLevel(uint8_t level) { irqLevel_ = level & 7; }
    uint8_t irqLevel() const { return irqLevel_; }

    // Register inspection (for tests & diagnostics)
    uint32_t d[8]{};
    uint32_t a[8]{};
    uint32_t pc = 0;
    uint16_t sr = 0x2700;
    uint32_t usp = 0;
    uint32_t ssp = 0;
    bool stopped = false;
    uint64_t totalCycles = 0;
    uint64_t illegalCount = 0;
    uint16_t lastIllegalOp = 0;
    uint32_t lastIllegalPc = 0;
    uint64_t exceptionCount = 0;
    int lastExceptionVec = 0;
    uint32_t lastExceptionPc = 0;
    std::array<uint32_t, 16> pcTrace{};
    int pcTraceIdx = 0;

private:
    enum Size { Byte = 1, Word = 2, Long = 4 };

    struct Ea {
        int mode = 0;
        int reg = 0;
        uint32_t addr = 0;
        uint32_t imm = 0;
        bool isAddr = false;
    };

    Bus68k* bus_ = nullptr;
    uint8_t irqLevel_ = 0;
    bool nmiLatched_ = false;
    int cycles_ = 0;

    // Memory helpers (24-bit masked, big-endian)
    inline uint8_t  memRead8(uint32_t addr)  { return bus_->read8(addr & 0x00FFFFFFu); }
    inline uint16_t memRead16(uint32_t addr) { return bus_->read16(addr & 0x00FFFFFFu); }
    inline uint32_t memRead32(uint32_t addr) {
        uint32_t hi = memRead16(addr);
        uint32_t lo = memRead16(addr + 2);
        return (hi << 16) | lo;
    }
    inline void memWrite8(uint32_t addr, uint8_t v)   { bus_->write8(addr & 0x00FFFFFFu, v); }
    inline void memWrite16(uint32_t addr, uint16_t v) { bus_->write16(addr & 0x00FFFFFFu, v); }
    inline void memWrite32(uint32_t addr, uint32_t v) {
        memWrite16(addr, static_cast<uint16_t>(v >> 16));
        memWrite16(addr + 2, static_cast<uint16_t>(v & 0xFFFF));
    }

    inline uint16_t fetch16() { uint16_t v = memRead16(pc); pc += 2; return v; }
    inline uint32_t fetch32() { uint32_t v = memRead32(pc); pc += 4; return v; }

    inline void push16(uint16_t v) { a[7] -= 2; memWrite16(a[7], v); }
    inline void push32(uint32_t v) { a[7] -= 4; memWrite32(a[7], v); }
    inline uint16_t pop16() { uint16_t v = memRead16(a[7]); a[7] += 2; return v; }
    inline uint32_t pop32() { uint32_t v = memRead32(a[7]); a[7] += 4; return v; }

    void setSR(uint16_t newSr);
    void exception(int vector, int extraCycles = 34);
    bool checkInterrupt();

    // Condition code helpers
    bool evalCond(int cc) const;
    void setFlagsLogic(uint32_t res, Size sz);
    uint32_t doAdd(uint32_t dst, uint32_t src, Size sz, bool withX = false);
    uint32_t doSub(uint32_t dst, uint32_t src, Size sz, bool withX = false, bool setX = true);
    void doCmp(uint32_t dst, uint32_t src, Size sz);
    uint8_t doAbcd(uint8_t dst, uint8_t src);
    uint8_t doSbcd(uint8_t dst, uint8_t src);

    // Effective Address calculation & read/write
    uint32_t calcExtIndex(uint32_t base);
    Ea decodeEa(int mode, int reg, Size sz, bool allowPostDec = true);
    uint32_t readEa(const Ea& ea, Size sz);
    void writeEa(const Ea& ea, Size sz, uint32_t val);
    uint32_t getEaAddr(int mode, int reg);

    // Opcode group handlers (top 4 bits)
    void execGroup0(uint16_t op); // Bit / MOVEP / Immediate
    void execMove(uint16_t op, Size sz); // Groups 1, 2, 3
    void execGroup4(uint16_t op); // Misc
    void execGroup5(uint16_t op); // ADDQ / SUBQ / Scc / DBcc
    void execGroup6(uint16_t op); // Bcc / BSR / BRA
    void execGroup7(uint16_t op); // MOVEQ
    void execGroup8(uint16_t op); // OR / DIV / SBCD
    void execGroup9(uint16_t op); // SUB / SUBX / SUBA
    void execGroupB(uint16_t op); // CMP / EOR
    void execGroupC(uint16_t op); // AND / MUL / ABCD / EXG
    void execGroupD(uint16_t op); // ADD / ADDX / ADDA
    void execGroupE(uint16_t op); // Shift / Rotate
};

} // namespace pvs
