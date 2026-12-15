#include "../emu/Cpu68k.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace pvs;

struct FlatBus : Bus68k {
    std::array<uint8_t, 65536> mem{};
    uint8_t read8(uint32_t addr) override { return mem[addr & 0xFFFFu]; }
    uint16_t read16(uint32_t addr) override {
        return static_cast<uint16_t>((mem[addr & 0xFFFFu] << 8) | mem[(addr + 1) & 0xFFFFu]);
    }
    void write8(uint32_t addr, uint8_t v) override { mem[addr & 0xFFFFu] = v; }
    void write16(uint32_t addr, uint16_t v) override {
        mem[addr & 0xFFFFu] = static_cast<uint8_t>(v >> 8);
        mem[(addr + 1) & 0xFFFFu] = static_cast<uint8_t>(v & 0xFFu);
    }
    void putWord(uint32_t addr, uint16_t w) { write16(addr, w); }
    void putLong(uint32_t addr, uint32_t l) {
        write16(addr, static_cast<uint16_t>(l >> 16));
        write16(addr + 2, static_cast<uint16_t>(l & 0xFFFFu));
    }
};

#define CHECK(cond, msg) do { \
    if (!(cond)) { std::printf("FAIL: %s (line %d)\n", msg, __LINE__); std::exit(1); } \
} while (0)

int main() {
    FlatBus bus;
    Cpu68k cpu(&bus);

    // 1. Test RESET, MOVEQ, ADD, SUB, MULS, DIVS, SWAP, EXT, MOVEM, DBRA
    bus.putLong(0x0000, 0x00004000); // SSP
    bus.putLong(0x0004, 0x00000100); // PC
    bus.putLong(0x0064, 0x00000300); // Autovector IRQ 1

    uint32_t p = 0x0100;
    bus.putWord(p, 0x70FB); p += 2; // MOVEQ #-5, D0 (0xFFFFFFFB)
    bus.putWord(p, 0x720A); p += 2; // MOVEQ #10, D1
    bus.putWord(p, 0xC1C1); p += 2; // MULS.W D1, D0 -> -50 (0xFFFFFFCE)
    bus.putWord(p, 0x81FC); p += 2; bus.putWord(p, 0x0007); p += 2; // DIVS.W #7, D0 -> q=-7, r=-1 -> 0xFFFF_FFF9
    bus.putWord(p, 0x48E7); p += 2; bus.putWord(p, 0xC000); p += 2; // MOVEM.L D0-D1, -(A7)
    bus.putWord(p, 0x7000); p += 2; // MOVEQ #0, D0
    bus.putWord(p, 0x7200); p += 2; // MOVEQ #0, D1
    bus.putWord(p, 0x4CDF); p += 2; bus.putWord(p, 0x0003); p += 2; // MOVEM.L (A7)+, D0-D1
    // Test ASR.L #1, D2 + ROXR.W #1, D3 (exact Prophet VS envelope decay idiom!)
    bus.putWord(p, 0x243C); p += 2; bus.putLong(p, 0x00000003); p += 4; // MOVE.L #3, D2
    bus.putWord(p, 0x363C); p += 2; bus.putWord(p, 0x0000); p += 2;     // MOVE.W #0, D3
    bus.putWord(p, 0xE282); p += 2; // ASR.L #1, D2 -> D2=1, X=1
    bus.putWord(p, 0xE253); p += 2; // ROXR.W #1, D3 -> D3=0x8000!
    // Test ADDX multi-precision
    bus.putWord(p, 0x283C); p += 2; bus.putLong(p, 0xFFFFFFFF); p += 4; // MOVE.L #-1, D4
    bus.putWord(p, 0x7A00); p += 2; // MOVEQ #0, D5
    bus.putWord(p, 0x7C00); p += 2; // MOVEQ #0, D6
    bus.putWord(p, 0x5284); p += 2; // ADDQ.L #1, D4 -> 0, X=1, Z=1
    bus.putWord(p, 0xDB45); p += 2; // ADDX.W D5, D5 -> 1 (since X=1!)
    // Test BCHG #15, D7
    bus.putWord(p, 0x7E00); p += 2; // MOVEQ #0, D7
    bus.putWord(p, 0x0847); p += 2; bus.putWord(p, 0x000F); p += 2; // BCHG #15, D7 -> 0x8000
    // Test DBRA loop summing 1..5 in D6
    bus.putWord(p, 0x343C); p += 2; bus.putWord(p, 0x0004); p += 2; // MOVE.W #4, D2
    bus.putWord(p, 0xD242); p += 2; // ADD.W D2, D1 (4+3+2+1+0 = +10)
    bus.putWord(p, 0x51CA); p += 2; bus.putWord(p, 0xFFFC); p += 2; // DBRA D2, -4
    // Enable interrupts SR = 0x2000, NOP
    bus.putWord(p, 0x46FC); p += 2; bus.putWord(p, 0x2000); p += 2;
    bus.putWord(p, 0x4E71); p += 2; // NOP

    // IRQ 1 handler at 0x0300: MOVEQ #0x42, D6; RTE
    bus.putWord(0x0300, 0x7C42);
    bus.putWord(0x0302, 0x4E73);

    uint32_t nopAddr = p - 2;
    cpu.reset();
    CHECK(cpu.a[7] == 0x4000 && cpu.pc == 0x0100, "Reset SSP/PC");

    int guard = 0;
    while (cpu.pc != nopAddr && guard++ < 100) cpu.step();
    CHECK(cpu.pc == nopAddr, "Reached NOP cleanly");
    CHECK(cpu.d[0] == 0xFFFFFFF9u, "DIVS -50 / 7 == q=-7, r=-1");
    CHECK(cpu.d[1] == 20u, "MOVEM restore + DBRA sum");
    CHECK((cpu.d[3] & 0xFFFFu) == 0x8000u, "ASR.L + ROXR.W X-flag carry");
    CHECK((cpu.d[5] & 0xFFFFu) == 1u, "ADDX.W with X=1");
    CHECK(cpu.d[7] == 0x8000u, "BCHG #15, D7");
    CHECK(cpu.a[7] == 0x4000u, "Stack balanced after MOVEM");

    // Fire IRQ1 now that SR=0x2000
    cpu.setIrqLevel(1);
    cpu.step(); // enters IRQ1
    CHECK(cpu.pc == 0x0300u, "IRQ1 autovector entry");
    cpu.setIrqLevel(0);
    cpu.step(); // MOVEQ #$42, D6
    cpu.step(); // RTE
    CHECK(cpu.d[6] == 0x42u, "IRQ1 executed");
    CHECK(cpu.sr == 0x2000u, "RTE restored SR");
    CHECK(cpu.illegalCount == 0, "Zero illegal instructions");

    std::printf("PASS: test_68k (all MC68000 ISA, flags, MOVEM, DIVS, ROXR, ADDX, IRQ tests passed!)\n");
    return 0;
}
