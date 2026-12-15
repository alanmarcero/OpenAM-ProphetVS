#include "Cpu68k.h"
#include <algorithm>

namespace pvs {

static inline uint32_t sizeMask(int sz) {
    return (sz == 1) ? 0xFFu : (sz == 2 ? 0xFFFFu : 0xFFFFFFFFu);
}

static inline uint32_t signBit(int sz) {
    return (sz == 1) ? 0x80u : (sz == 2 ? 0x8000u : 0x80000000u);
}

void Cpu68k::reset() {
    for (int i = 0; i < 8; ++i) {
        d[i] = 0;
        a[i] = 0;
    }
    sr = 0x2700; // Supervisor mode, IPL mask = 7
    usp = 0;
    ssp = memRead32(0);
    a[7] = ssp;
    pc = memRead32(4);
    stopped = false;
    irqLevel_ = 0;
    nmiLatched_ = false;
    totalCycles = 0;
    illegalCount = 0;
    lastIllegalOp = 0;
    lastIllegalPc = 0;
}

void Cpu68k::setSR(uint16_t newSr) {
    newSr &= 0xA71Fu; // Valid 68000 SR bits: T, S, I2..I0, X, N, Z, V, C
    bool oldSup = (sr & kFlagS) != 0;
    bool newSup = (newSr & kFlagS) != 0;
    if (oldSup != newSup) {
        if (oldSup) {
            ssp = a[7];
            a[7] = usp;
        } else {
            usp = a[7];
            a[7] = ssp;
        }
    }
    sr = newSr;
}

void Cpu68k::exception(int vector, int extraCycles) {
    ++exceptionCount;
    lastExceptionVec = vector;
    lastExceptionPc = pc;
    uint16_t oldSr = sr;
    if ((sr & kFlagS) == 0) {
        usp = a[7];
        a[7] = ssp;
    }
    sr = static_cast<uint16_t>((sr | kFlagS) & ~kFlagT);
    push32(pc);
    push16(oldSr);
    pc = memRead32(static_cast<uint32_t>(vector) * 4u);
    stopped = false;
    cycles_ += extraCycles;
}

bool Cpu68k::checkInterrupt() {
    uint8_t mask = static_cast<uint8_t>((sr >> 8) & 7u);
    if (irqLevel_ == 7 || (irqLevel_ > 0 && irqLevel_ > mask)) {
        uint8_t lvl = irqLevel_;
        uint16_t oldSr = sr;
        if ((sr & kFlagS) == 0) {
            usp = a[7];
            a[7] = ssp;
        }
        sr = static_cast<uint16_t>((sr & ~0x0700u) | kFlagS | (static_cast<uint16_t>(lvl) << 8));
        sr &= ~kFlagT;
        push32(pc);
        push16(oldSr);
        pc = memRead32(static_cast<uint32_t>(24 + lvl) * 4u);
        stopped = false;
        cycles_ += 44;
        return true;
    }
    return false;
}

bool Cpu68k::evalCond(int cc) const {
    const bool C = (sr & kFlagC) != 0;
    const bool V = (sr & kFlagV) != 0;
    const bool Z = (sr & kFlagZ) != 0;
    const bool N = (sr & kFlagN) != 0;
    switch (cc & 0xF) {
        case 0x0: return true;                   // T
        case 0x1: return false;                  // F
        case 0x2: return !C && !Z;               // HI
        case 0x3: return C || Z;                 // LS
        case 0x4: return !C;                     // CC / HS
        case 0x5: return C;                      // CS / LO
        case 0x6: return !Z;                     // NE
        case 0x7: return Z;                      // EQ
        case 0x8: return !V;                     // VC
        case 0x9: return V;                      // VS
        case 0xA: return !N;                     // PL
        case 0xB: return N;                      // MI
        case 0xC: return (N == V);               // GE
        case 0xD: return (N != V);               // LT
        case 0xE: return !Z && (N == V);         // GT
        case 0xF: return Z || (N != V);          // LE
        default:  return false;
    }
}

void Cpu68k::setFlagsLogic(uint32_t res, Size sz) {
    const uint32_t m = sizeMask(sz);
    const uint32_t s = signBit(sz);
    res &= m;
    sr &= ~(kFlagN | kFlagZ | kFlagV | kFlagC);
    if (res == 0) sr |= kFlagZ;
    if (res & s)  sr |= kFlagN;
}

uint32_t Cpu68k::doAdd(uint32_t dst, uint32_t src, Size sz, bool withX) {
    const uint32_t m = sizeMask(sz);
    const uint32_t s = signBit(sz);
    const uint64_t a64 = dst & m;
    const uint64_t b64 = src & m;
    const uint64_t x64 = (withX && (sr & kFlagX)) ? 1u : 0u;
    const uint64_t r64 = a64 + b64 + x64;
    const uint32_t r = static_cast<uint32_t>(r64) & m;

    const bool sm = (b64 & s) != 0;
    const bool dm = (a64 & s) != 0;
    const bool rm = (r & s) != 0;
    const bool carry = (r64 > m);
    const bool ovf = (sm == dm) && (rm != dm);

    if (withX) {
        sr &= ~(kFlagX | kFlagN | kFlagV | kFlagC);
        if (r != 0) sr &= ~kFlagZ;
    } else {
        sr &= ~(kFlagX | kFlagN | kFlagZ | kFlagV | kFlagC);
        if (r == 0) sr |= kFlagZ;
    }
    if (rm)    sr |= kFlagN;
    if (ovf)   sr |= kFlagV;
    if (carry) sr |= (kFlagC | kFlagX);
    return r;
}

uint32_t Cpu68k::doSub(uint32_t dst, uint32_t src, Size sz, bool withX, bool setX) {
    const uint32_t m = sizeMask(sz);
    const uint32_t s = signBit(sz);
    const uint64_t a64 = dst & m;
    const uint64_t b64 = src & m;
    const uint64_t x64 = (withX && (sr & kFlagX)) ? 1u : 0u;
    const uint64_t r64 = a64 - b64 - x64;
    const uint32_t r = static_cast<uint32_t>(r64) & m;

    const bool sm = (b64 & s) != 0;
    const bool dm = (a64 & s) != 0;
    const bool rm = (r & s) != 0;
    const bool borrow = (a64 < (b64 + x64));
    const bool ovf = (sm != dm) && (rm != dm);

    if (withX) {
        sr &= ~(kFlagN | kFlagV | kFlagC);
        if (setX) sr &= ~kFlagX;
        if (r != 0) sr &= ~kFlagZ;
    } else {
        sr &= ~(kFlagN | kFlagZ | kFlagV | kFlagC);
        if (setX) sr &= ~kFlagX;
        if (r == 0) sr |= kFlagZ;
    }
    if (rm)     sr |= kFlagN;
    if (ovf)    sr |= kFlagV;
    if (borrow) {
        sr |= kFlagC;
        if (setX) sr |= kFlagX;
    }
    return r;
}

void Cpu68k::doCmp(uint32_t dst, uint32_t src, Size sz) {
    doSub(dst, src, sz, false, false);
}

uint8_t Cpu68k::doAbcd(uint8_t dst, uint8_t src) {
    uint32_t x = (sr & kFlagX) ? 1u : 0u;
    uint32_t lo = (dst & 0x0Fu) + (src & 0x0Fu) + x;
    uint32_t hi = (dst & 0xF0u) + (src & 0xF0u);
    uint32_t res = hi + lo;
    uint32_t unadjusted = res;
    if (lo > 9u) res += 6u;
    bool carry = false;
    if (res > 0x9Fu) {
        res += 0x60u;
        carry = true;
    }
    uint8_t r8 = static_cast<uint8_t>(res & 0xFFu);
    sr &= ~(kFlagX | kFlagN | kFlagV | kFlagC);
    if (carry) sr |= (kFlagC | kFlagX);
    if (r8 != 0) sr &= ~kFlagZ;
    if (r8 & 0x80u) sr |= kFlagN;
    if ((~unadjusted & res) & 0x80u) sr |= kFlagV;
    return r8;
}

uint8_t Cpu68k::doSbcd(uint8_t dst, uint8_t src) {
    uint32_t x = (sr & kFlagX) ? 1u : 0u;
    int32_t lo = static_cast<int32_t>(dst & 0x0Fu) - static_cast<int32_t>(src & 0x0Fu) - static_cast<int32_t>(x);
    int32_t hi = static_cast<int32_t>(dst & 0xF0u) - static_cast<int32_t>(src & 0xF0u);
    int32_t res = hi + lo;
    int32_t unadjusted = res;
    if (lo < 0) res -= 6;
    bool borrow = false;
    if (res < 0) {
        res -= 0x60;
        borrow = true;
    }
    uint8_t r8 = static_cast<uint8_t>(res & 0xFF);
    sr &= ~(kFlagX | kFlagN | kFlagV | kFlagC);
    if (borrow) sr |= (kFlagC | kFlagX);
    if (r8 != 0) sr &= ~kFlagZ;
    if (r8 & 0x80u) sr |= kFlagN;
    if ((unadjusted & ~res) & 0x80) sr |= kFlagV;
    return r8;
}

uint32_t Cpu68k::calcExtIndex(uint32_t base) {
    uint16_t ext = fetch16();
    int idxReg = (ext >> 12) & 7;
    bool isAddr = (ext & 0x8000u) != 0;
    bool isLong = (ext & 0x0800u) != 0;
    int32_t disp = static_cast<int8_t>(ext & 0xFFu);
    uint32_t idxVal = isAddr ? a[idxReg] : d[idxReg];
    int32_t idxSigned = isLong ? static_cast<int32_t>(idxVal) : static_cast<int16_t>(idxVal & 0xFFFFu);
    cycles_ += 6;
    return base + static_cast<uint32_t>(disp) + static_cast<uint32_t>(idxSigned);
}

Cpu68k::Ea Cpu68k::decodeEa(int mode, int reg, Size sz, bool allowPostDec) {
    Ea ea;
    ea.mode = mode;
    ea.reg = reg;
    uint32_t step = (sz == Byte && reg == 7) ? 2u : static_cast<uint32_t>(sz);
    switch (mode) {
        case 0: // Dn
        case 1: // An
            break;
        case 2: // (An)
            ea.addr = a[reg];
            ea.isAddr = true;
            cycles_ += (sz == Long) ? 8 : 4;
            break;
        case 3: // (An)+
            ea.addr = a[reg];
            if (allowPostDec) a[reg] += step;
            ea.isAddr = true;
            cycles_ += (sz == Long) ? 8 : 4;
            break;
        case 4: // -(An)
            if (allowPostDec) a[reg] -= step;
            ea.addr = a[reg];
            ea.isAddr = true;
            cycles_ += (sz == Long) ? 10 : 6;
            break;
        case 5: { // (d16, An)
            int16_t disp = static_cast<int16_t>(fetch16());
            ea.addr = a[reg] + static_cast<uint32_t>(static_cast<int32_t>(disp));
            ea.isAddr = true;
            cycles_ += (sz == Long) ? 12 : 8;
            break;
        }
        case 6: // (d8, An, Xn)
            ea.addr = calcExtIndex(a[reg]);
            ea.isAddr = true;
            cycles_ += (sz == Long) ? 8 : 4;
            break;
        case 7:
            switch (reg) {
                case 0: { // xxx.W (sign-extended 16-bit address!)
                    int16_t w = static_cast<int16_t>(fetch16());
                    ea.addr = static_cast<uint32_t>(static_cast<int32_t>(w));
                    ea.isAddr = true;
                    cycles_ += (sz == Long) ? 12 : 8;
                    break;
                }
                case 1: // xxx.L
                    ea.addr = fetch32();
                    ea.isAddr = true;
                    cycles_ += (sz == Long) ? 16 : 12;
                    break;
                case 2: { // (d16, PC)
                    uint32_t base = pc;
                    int16_t disp = static_cast<int16_t>(fetch16());
                    ea.addr = base + static_cast<uint32_t>(static_cast<int32_t>(disp));
                    ea.isAddr = true;
                    cycles_ += (sz == Long) ? 12 : 8;
                    break;
                }
                case 3: { // (d8, PC, Xn)
                    uint32_t base = pc;
                    ea.addr = calcExtIndex(base);
                    ea.isAddr = true;
                    cycles_ += (sz == Long) ? 8 : 4;
                    break;
                }
                case 4: // #imm
                    if (sz == Byte)      { ea.imm = fetch16() & 0xFFu; cycles_ += 4; }
                    else if (sz == Word) { ea.imm = fetch16(); cycles_ += 4; }
                    else                 { ea.imm = fetch32(); cycles_ += 8; }
                    break;
                default:
                    break;
            }
            break;
    }
    return ea;
}

uint32_t Cpu68k::readEa(const Ea& ea, Size sz) {
    if (ea.mode == 0) return d[ea.reg] & sizeMask(sz);
    if (ea.mode == 1) return a[ea.reg] & sizeMask(sz);
    if (ea.mode == 7 && ea.reg == 4) return ea.imm & sizeMask(sz);
    if (sz == Byte) return memRead8(ea.addr);
    if (sz == Word) return memRead16(ea.addr);
    return memRead32(ea.addr);
}

void Cpu68k::writeEa(const Ea& ea, Size sz, uint32_t val) {
    if (ea.mode == 0) {
        if (sz == Byte)      d[ea.reg] = (d[ea.reg] & 0xFFFFFF00u) | (val & 0xFFu);
        else if (sz == Word) d[ea.reg] = (d[ea.reg] & 0xFFFF0000u) | (val & 0xFFFFu);
        else                 d[ea.reg] = val;
        return;
    }
    if (ea.mode == 1) {
        if (sz == Word) a[ea.reg] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(val & 0xFFFFu)));
        else            a[ea.reg] = val;
        return;
    }
    if (sz == Byte)      memWrite8(ea.addr, static_cast<uint8_t>(val & 0xFFu));
    else if (sz == Word) memWrite16(ea.addr, static_cast<uint16_t>(val & 0xFFFFu));
    else                 memWrite32(ea.addr, val);
}

uint32_t Cpu68k::getEaAddr(int mode, int reg) {
    switch (mode) {
        case 2: return a[reg];
        case 5: {
            int16_t disp = static_cast<int16_t>(fetch16());
            cycles_ += 4;
            return a[reg] + static_cast<uint32_t>(static_cast<int32_t>(disp));
        }
        case 6: return calcExtIndex(a[reg]);
        case 7:
            switch (reg) {
                case 0: {
                    int16_t w = static_cast<int16_t>(fetch16());
                    cycles_ += 4;
                    return static_cast<uint32_t>(static_cast<int32_t>(w));
                }
                case 1:
                    cycles_ += 8;
                    return fetch32();
                case 2: {
                    uint32_t base = pc;
                    int16_t disp = static_cast<int16_t>(fetch16());
                    cycles_ += 4;
                    return base + static_cast<uint32_t>(static_cast<int32_t>(disp));
                }
                case 3: {
                    uint32_t base = pc;
                    return calcExtIndex(base);
                }
                default: break;
            }
            break;
        default: break;
    }
    return 0;
}

// Group 0: Immediate ALU, Bit ops, MOVEP
void Cpu68k::execGroup0(uint16_t op) {
    const int mode = (op >> 3) & 7;
    const int reg  = op & 7;

    // MOVEP: 0000 rrr 1 mm 001 aaa
    if ((op & 0x0138u) == 0x0108u) {
        int dReg = (op >> 9) & 7;
        int opMode = (op >> 6) & 7;
        int16_t disp = static_cast<int16_t>(fetch16());
        uint32_t addr = a[reg] + static_cast<uint32_t>(static_cast<int32_t>(disp));
        switch (opMode) {
            case 4: { // MOVEP.W (d,An), Dn
                uint16_t v = static_cast<uint16_t>((memRead8(addr) << 8) | memRead8(addr + 2));
                d[dReg] = (d[dReg] & 0xFFFF0000u) | v;
                cycles_ += 16;
                break;
            }
            case 5: { // MOVEP.L (d,An), Dn
                uint32_t v = (static_cast<uint32_t>(memRead8(addr)) << 24)
                           | (static_cast<uint32_t>(memRead8(addr + 2)) << 16)
                           | (static_cast<uint32_t>(memRead8(addr + 4)) << 8)
                           | static_cast<uint32_t>(memRead8(addr + 6));
                d[dReg] = v;
                cycles_ += 24;
                break;
            }
            case 6: // MOVEP.W Dn, (d,An)
                memWrite8(addr, static_cast<uint8_t>((d[dReg] >> 8) & 0xFFu));
                memWrite8(addr + 2, static_cast<uint8_t>(d[dReg] & 0xFFu));
                cycles_ += 16;
                break;
            case 7: // MOVEP.L Dn, (d,An)
                memWrite8(addr, static_cast<uint8_t>((d[dReg] >> 24) & 0xFFu));
                memWrite8(addr + 2, static_cast<uint8_t>((d[dReg] >> 16) & 0xFFu));
                memWrite8(addr + 4, static_cast<uint8_t>((d[dReg] >> 8) & 0xFFu));
                memWrite8(addr + 6, static_cast<uint8_t>(d[dReg] & 0xFFu));
                cycles_ += 24;
                break;
            default: break;
        }
        return;
    }

    // Dynamic bit ops (0000 rrr 1 tt ea) or Static bit ops (0000 100 0 tt ea)
    if ((op & 0x0100u) != 0 || ((op & 0xFF00u) == 0x0800u)) {
        const bool isStatic = ((op & 0x0100u) == 0);
        uint32_t bitNum = isStatic ? (fetch16() & 0xFFu) : d[(op >> 9) & 7];
        const int bitOp = (op >> 6) & 3; // 0=BTST, 1=BCHG, 2=BCLR, 3=BSET
        const Size sz = (mode == 0) ? Long : Byte;
        Ea ea = decodeEa(mode, reg, sz);
        uint32_t val = readEa(ea, sz);
        uint32_t bit = bitNum & ((mode == 0) ? 31u : 7u);
        uint32_t mask = 1u << bit;
        if ((val & mask) == 0) sr |= kFlagZ;
        else                   sr &= ~kFlagZ;
        if (bitOp == 1)      writeEa(ea, sz, val ^ mask);
        else if (bitOp == 2) writeEa(ea, sz, val & ~mask);
        else if (bitOp == 3) writeEa(ea, sz, val | mask);
        cycles_ += (mode == 0) ? (isStatic ? 10 : 8) : (isStatic ? 12 : 8);
        return;
    }

    // Immediate to CCR / SR (ORI, ANDI, EORI)
    if (mode == 7 && reg == 4) {
        const int immOp = (op >> 9) & 7;
        const int szBits = (op >> 6) & 3;
        uint16_t imm = fetch16();
        if (szBits == 0) { // CCR
            uint8_t ccr = static_cast<uint8_t>(sr & 0x1Fu);
            if (immOp == 0)      ccr |= static_cast<uint8_t>(imm & 0x1Fu);
            else if (immOp == 1) ccr &= static_cast<uint8_t>(imm & 0x1Fu);
            else if (immOp == 5) ccr ^= static_cast<uint8_t>(imm & 0x1Fu);
            sr = static_cast<uint16_t>((sr & 0xFFE0u) | ccr);
            cycles_ += 20;
            return;
        } else if (szBits == 1) { // SR (privileged)
            if ((sr & kFlagS) == 0) { exception(8); return; }
            uint16_t nsr = sr;
            if (immOp == 0)      nsr |= imm;
            else if (immOp == 1) nsr &= imm;
            else if (immOp == 5) nsr ^= imm;
            setSR(nsr);
            cycles_ += 20;
            return;
        }
    }

    // ORI(0), ANDI(1), SUBI(2), ADDI(3), EORI(5), CMPI(6)
    const int immOp = (op >> 9) & 7;
    const int szBits = (op >> 6) & 3;
    if (szBits == 3) {
        ++illegalCount; lastIllegalOp = op; lastIllegalPc = pc - 2;
        exception(4);
        return;
    }
    const Size sz = (szBits == 0) ? Byte : (szBits == 1 ? Word : Long);
    uint32_t imm = (sz == Long) ? fetch32() : (fetch16() & sizeMask(sz));
    Ea ea = decodeEa(mode, reg, sz);
    uint32_t dst = readEa(ea, sz);
    uint32_t res = dst;
    switch (immOp) {
        case 0: res = dst | imm; setFlagsLogic(res, sz); writeEa(ea, sz, res); break;
        case 1: res = dst & imm; setFlagsLogic(res, sz); writeEa(ea, sz, res); break;
        case 2: res = doSub(dst, imm, sz); writeEa(ea, sz, res); break;
        case 3: res = doAdd(dst, imm, sz); writeEa(ea, sz, res); break;
        case 5: res = dst ^ imm; setFlagsLogic(res, sz); writeEa(ea, sz, res); break;
        case 6: doCmp(dst, imm, sz); break;
        default:
            ++illegalCount; lastIllegalOp = op; lastIllegalPc = pc - 2;
            exception(4);
            return;
    }
    cycles_ += (sz == Long) ? 16 : 8;
}

// Groups 1 (Byte), 2 (Long), 3 (Word): MOVE and MOVEA
void Cpu68k::execMove(uint16_t op, Size sz) {
    const int srcMode = (op >> 3) & 7;
    const int srcReg  = op & 7;
    const int dstReg  = (op >> 9) & 7;
    const int dstMode = (op >> 6) & 7;

    Ea srcEa = decodeEa(srcMode, srcReg, sz);
    uint32_t val = readEa(srcEa, sz);

    if (dstMode == 1) { // MOVEA (Word sign-extended, CCR unchanged!)
        if (sz == Word) a[dstReg] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(val & 0xFFFFu)));
        else            a[dstReg] = val;
        cycles_ += 4;
        return;
    }

    Ea dstEa = decodeEa(dstMode, dstReg, sz);
    writeEa(dstEa, sz, val);
    setFlagsLogic(val, sz);
    cycles_ += 4;
}

// Group 4: Misc (CLR, NEG, NEGX, NOT, TST, NBCD, SWAP, PEA, EXT, MOVEM, LEA, CHK, JMP, JSR, TRAP, LINK, UNLK, RTS, RTE, NOP, STOP, etc.)
void Cpu68k::execGroup4(uint16_t op) {
    const int mode = (op >> 3) & 7;
    const int reg  = op & 7;

    // LEA: 0100 rrr 111 ea
    if ((op & 0xF1C0u) == 0x41C0u) {
        int aReg = (op >> 9) & 7;
        a[aReg] = getEaAddr(mode, reg);
        cycles_ += 4;
        return;
    }

    // CHK.W: 0100 rrr 110 ea
    if ((op & 0xF1C0u) == 0x4180u) {
        int dReg = (op >> 9) & 7;
        Ea ea = decodeEa(mode, reg, Word);
        int16_t bound = static_cast<int16_t>(readEa(ea, Word));
        int16_t val = static_cast<int16_t>(d[dReg] & 0xFFFFu);
        cycles_ += 10;
        if (val < 0) {
            sr |= kFlagN;
            exception(6);
        } else if (val > bound) {
            sr &= ~kFlagN;
            exception(6);
        }
        return;
    }

    // 4E40..4EFF special control instructions
    if ((op & 0xFF00u) == 0x4E00u) {
        if ((op & 0xFFF0u) == 0x4E40u) { // TRAP #v
            exception(32 + (op & 0xF), 34);
            return;
        }
        if ((op & 0xFFF8u) == 0x4E50u) { // LINK An, #disp
            int16_t disp = static_cast<int16_t>(fetch16());
            push32(a[reg]);
            a[reg] = a[7];
            a[7] += static_cast<uint32_t>(static_cast<int32_t>(disp));
            cycles_ += 16;
            return;
        }
        if ((op & 0xFFF8u) == 0x4E58u) { // UNLK An
            a[7] = a[reg];
            a[reg] = pop32();
            cycles_ += 12;
            return;
        }
        if ((op & 0xFFF8u) == 0x4E60u) { // MOVE An, USP
            if ((sr & kFlagS) == 0) { exception(8); return; }
            usp = a[reg];
            cycles_ += 4;
            return;
        }
        if ((op & 0xFFF8u) == 0x4E68u) { // MOVE USP, An
            if ((sr & kFlagS) == 0) { exception(8); return; }
            a[reg] = usp;
            cycles_ += 4;
            return;
        }
        if (op == 0x4E70u) { cycles_ += 132; return; } // RESET
        if (op == 0x4E71u) { cycles_ += 4; return; }   // NOP
        if (op == 0x4E72u) { // STOP #imm
            if ((sr & kFlagS) == 0) { exception(8); return; }
            uint16_t imm = fetch16();
            setSR(imm);
            stopped = true;
            cycles_ += 4;
            return;
        }
        if (op == 0x4E73u) { // RTE
            if ((sr & kFlagS) == 0) { exception(8); return; }
            uint16_t newSr = pop16();
            uint32_t newPc = pop32();
            setSR(newSr);
            pc = newPc;
            cycles_ += 20;
            return;
        }
        if (op == 0x4E75u) { // RTS
            pc = pop32();
            cycles_ += 16;
            return;
        }
        if (op == 0x4E76u) { // TRAPV
            cycles_ += 4;
            if (sr & kFlagV) exception(7);
            return;
        }
        if (op == 0x4E77u) { // RTR
            uint16_t ccr = pop16() & 0x1Fu;
            pc = pop32();
            sr = static_cast<uint16_t>((sr & 0xFFE0u) | ccr);
            cycles_ += 20;
            return;
        }
        if ((op & 0xFFC0u) == 0x4E80u) { // JSR
            uint32_t target = getEaAddr(mode, reg);
            push32(pc);
            pc = target;
            cycles_ += 16;
            return;
        }
        if ((op & 0xFFC0u) == 0x4EC0u) { // JMP
            pc = getEaAddr(mode, reg);
            cycles_ += 8;
            return;
        }
    }

    // MOVEM: 0100 1 d 001 s ea (0x4880..0x48FF, 0x4C80..0x4CFF)
    if ((op & 0xFB80u) == 0x4880u && mode >= 2) {
        const bool memToReg = (op & 0x0400u) != 0;
        const Size sz = (op & 0x0040u) ? Long : Word;
        const uint16_t mask = fetch16();
        cycles_ += 8;
        if (!memToReg) {
            // Register to memory
            if (mode == 4) { // -(An) reversed mask order: bit 0 = A7 .. bit 15 = D0
                uint32_t addr = a[reg];
                for (int i = 0; i < 16; ++i) {
                    if (mask & (1u << i)) {
                        int r = 15 - i;
                        uint32_t val = (r < 8) ? d[r] : a[r - 8];
                        addr -= static_cast<uint32_t>(sz);
                        if (sz == Word) memWrite16(addr, static_cast<uint16_t>(val & 0xFFFFu));
                        else            memWrite32(addr, val);
                        cycles_ += (sz == Long) ? 8 : 4;
                    }
                }
                a[reg] = addr;
            } else {
                uint32_t addr = getEaAddr(mode, reg);
                for (int i = 0; i < 16; ++i) {
                    if (mask & (1u << i)) {
                        uint32_t val = (i < 8) ? d[i] : a[i - 8];
                        if (sz == Word) memWrite16(addr, static_cast<uint16_t>(val & 0xFFFFu));
                        else            memWrite32(addr, val);
                        addr += static_cast<uint32_t>(sz);
                        cycles_ += (sz == Long) ? 8 : 4;
                    }
                }
            }
        } else {
            // Memory to register (Word sign-extended to 32-bit!)
            uint32_t addr = (mode == 3) ? a[reg] : getEaAddr(mode, reg);
            for (int i = 0; i < 16; ++i) {
                if (mask & (1u << i)) {
                    uint32_t val = (sz == Word)
                        ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(memRead16(addr))))
                        : memRead32(addr);
                    addr += static_cast<uint32_t>(sz);
                    if (i < 8) d[i] = val;
                    else       a[i - 8] = val;
                    cycles_ += (sz == Long) ? 8 : 4;
                }
            }
            if (mode == 3) a[reg] = addr;
        }
        return;
    }

    // EXT.W (0x4880..4887) & EXT.L (0x48C0..48C7)
    if ((op & 0xFFB8u) == 0x4880u && mode == 0) {
        if ((op & 0x0040u) == 0) {
            uint16_t v = static_cast<uint16_t>(static_cast<int16_t>(static_cast<int8_t>(d[reg] & 0xFFu)));
            d[reg] = (d[reg] & 0xFFFF0000u) | v;
            setFlagsLogic(v, Word);
        } else {
            uint32_t v = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(d[reg] & 0xFFFFu)));
            d[reg] = v;
            setFlagsLogic(v, Long);
        }
        cycles_ += 4;
        return;
    }

    // SWAP (0x4840..4847)
    if ((op & 0xFFF8u) == 0x4840u) {
        d[reg] = (d[reg] >> 16) | (d[reg] << 16);
        setFlagsLogic(d[reg], Long);
        cycles_ += 4;
        return;
    }

    // PEA (0x4840..487F with mode != 0)
    if ((op & 0xFFC0u) == 0x4840u && mode != 0) {
        uint32_t addr = getEaAddr(mode, reg);
        push32(addr);
        cycles_ += 12;
        return;
    }

    // NBCD (0x4800..483F)
    if ((op & 0xFFC0u) == 0x4800u) {
        Ea ea = decodeEa(mode, reg, Byte);
        uint8_t val = static_cast<uint8_t>(readEa(ea, Byte));
        uint8_t res = doSbcd(0, val);
        writeEa(ea, Byte, res);
        cycles_ += (mode == 0) ? 6 : 8;
        return;
    }

    // ILLEGAL (0x4AFC)
    if (op == 0x4AFCu) {
        ++illegalCount; lastIllegalOp = op; lastIllegalPc = pc - 2;
        exception(4);
        return;
    }

    // TAS (0x4AC0..4AFF)
    if ((op & 0xFFC0u) == 0x4AC0u) {
        Ea ea = decodeEa(mode, reg, Byte);
        uint8_t val = static_cast<uint8_t>(readEa(ea, Byte));
        setFlagsLogic(val, Byte);
        writeEa(ea, Byte, val | 0x80u);
        cycles_ += (mode == 0) ? 4 : 14;
        return;
    }

    // MOVE from SR (0x40C0..40FF)
    if ((op & 0xFFC0u) == 0x40C0u) {
        Ea ea = decodeEa(mode, reg, Word);
        writeEa(ea, Word, sr);
        cycles_ += (mode == 0) ? 6 : 8;
        return;
    }
    // MOVE to CCR (0x44C0..44FF)
    if ((op & 0xFFC0u) == 0x44C0u) {
        Ea ea = decodeEa(mode, reg, Word);
        uint16_t v = static_cast<uint16_t>(readEa(ea, Word));
        sr = static_cast<uint16_t>((sr & 0xFFE0u) | (v & 0x1Fu));
        cycles_ += 12;
        return;
    }
    // MOVE to SR (0x46C0..46FF)
    if ((op & 0xFFC0u) == 0x46C0u) {
        if ((sr & kFlagS) == 0) { exception(8); return; }
        Ea ea = decodeEa(mode, reg, Word);
        uint16_t v = static_cast<uint16_t>(readEa(ea, Word));
        setSR(v);
        cycles_ += 12;
        return;
    }

    // NEGX (4000), CLR (4200), NEG (4400), NOT (4600), TST (4A00)
    const int subOp = (op >> 8) & 0xF;
    const int szBits = (op >> 6) & 3;
    if (szBits < 3) {
        const Size sz = (szBits == 0) ? Byte : (szBits == 1 ? Word : Long);
        Ea ea = decodeEa(mode, reg, sz);
        switch (subOp) {
            case 0x0: { // NEGX
                uint32_t v = readEa(ea, sz);
                writeEa(ea, sz, doSub(0, v, sz, true, true));
                cycles_ += (sz == Long) ? 6 : 4;
                return;
            }
            case 0x2: { // CLR
                (void)readEa(ea, sz); // 68000 reads before writing 0
                writeEa(ea, sz, 0);
                sr &= ~(kFlagN | kFlagV | kFlagC);
                sr |= kFlagZ;
                cycles_ += (sz == Long) ? 6 : 4;
                return;
            }
            case 0x4: { // NEG
                uint32_t v = readEa(ea, sz);
                writeEa(ea, sz, doSub(0, v, sz, false, true));
                cycles_ += (sz == Long) ? 6 : 4;
                return;
            }
            case 0x6: { // NOT
                uint32_t v = ~readEa(ea, sz);
                writeEa(ea, sz, v);
                setFlagsLogic(v, sz);
                cycles_ += (sz == Long) ? 6 : 4;
                return;
            }
            case 0xA: { // TST
                uint32_t v = readEa(ea, sz);
                setFlagsLogic(v, sz);
                cycles_ += 4;
                return;
            }
            default: break;
        }
    }

    ++illegalCount; lastIllegalOp = op; lastIllegalPc = pc - 2;
    exception(4);
}

// Group 5: ADDQ, SUBQ, Scc, DBcc
void Cpu68k::execGroup5(uint16_t op) {
    const int mode = (op >> 3) & 7;
    const int reg  = op & 7;
    const int szBits = (op >> 6) & 3;

    if (szBits == 3) {
        const int cc = (op >> 8) & 0xF;
        if (mode == 1) { // DBcc Dn, disp16
            uint32_t base = pc;
            int16_t disp = static_cast<int16_t>(fetch16());
            if (!evalCond(cc)) {
                uint16_t cnt = static_cast<uint16_t>((d[reg] & 0xFFFFu) - 1u);
                d[reg] = (d[reg] & 0xFFFF0000u) | cnt;
                if (cnt != 0xFFFFu) {
                    pc = base + static_cast<uint32_t>(static_cast<int32_t>(disp));
                    cycles_ += 10;
                    return;
                }
                cycles_ += 14;
                return;
            }
            cycles_ += 12;
            return;
        } else { // Scc ea
            Ea ea = decodeEa(mode, reg, Byte);
            bool cond = evalCond(cc);
            writeEa(ea, Byte, cond ? 0xFFu : 0x00u);
            cycles_ += (mode == 0) ? (cond ? 6 : 4) : 8;
            return;
        }
    }

    // ADDQ / SUBQ
    const bool isSub = (op & 0x0100u) != 0;
    uint32_t data = (op >> 9) & 7;
    if (data == 0) data = 8;
    const Size sz = (szBits == 0) ? Byte : (szBits == 1 ? Word : Long);

    if (mode == 1) { // ADDQ/SUBQ to An: always 32-bit, CCR untouched!
        if (isSub) a[reg] -= data;
        else       a[reg] += data;
        cycles_ += 8;
        return;
    }

    Ea ea = decodeEa(mode, reg, sz);
    uint32_t dst = readEa(ea, sz);
    uint32_t res = isSub ? doSub(dst, data, sz) : doAdd(dst, data, sz);
    writeEa(ea, sz, res);
    cycles_ += (sz == Long) ? 8 : 4;
}

// Group 6: BRA, BSR, Bcc
void Cpu68k::execGroup6(uint16_t op) {
    const int cc = (op >> 8) & 0xF;
    uint32_t base = pc;
    int32_t disp = static_cast<int8_t>(op & 0xFFu);
    if (disp == 0) {
        disp = static_cast<int16_t>(fetch16());
    }
    if (cc == 0) { // BRA
        pc = base + static_cast<uint32_t>(disp);
        cycles_ += 10;
    } else if (cc == 1) { // BSR
        push32(pc);
        pc = base + static_cast<uint32_t>(disp);
        cycles_ += 18;
    } else if (evalCond(cc)) { // Bcc taken
        pc = base + static_cast<uint32_t>(disp);
        cycles_ += 10;
    } else {
        cycles_ += ((op & 0xFFu) == 0) ? 12 : 8;
    }
}

// Group 7: MOVEQ
void Cpu68k::execGroup7(uint16_t op) {
    int reg = (op >> 9) & 7;
    uint32_t val = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(op & 0xFFu)));
    d[reg] = val;
    setFlagsLogic(val, Long);
    cycles_ += 4;
}

// Group 8: OR, DIVU, DIVS, SBCD
void Cpu68k::execGroup8(uint16_t op) {
    const int dReg   = (op >> 9) & 7;
    const int opMode = (op >> 6) & 7;
    const int mode   = (op >> 3) & 7;
    const int reg    = op & 7;

    // SBCD: 1000 rrr 10000 m rrr
    if ((op & 0xF1F0u) == 0x8100u) {
        if ((op & 0x0008u) == 0) {
            uint8_t r = doSbcd(static_cast<uint8_t>(d[dReg] & 0xFFu), static_cast<uint8_t>(d[reg] & 0xFFu));
            d[dReg] = (d[dReg] & 0xFFFFFF00u) | r;
            cycles_ += 6;
        } else {
            uint32_t stepSrc = (reg == 7) ? 2u : 1u;
            uint32_t stepDst = (dReg == 7) ? 2u : 1u;
            a[reg] -= stepSrc;
            uint8_t s = memRead8(a[reg]);
            a[dReg] -= stepDst;
            uint8_t dst = memRead8(a[dReg]);
            memWrite8(a[dReg], doSbcd(dst, s));
            cycles_ += 18;
        }
        return;
    }

    // DIVU (opMode == 3)
    if (opMode == 3) {
        Ea ea = decodeEa(mode, reg, Word);
        uint16_t div = static_cast<uint16_t>(readEa(ea, Word));
        if (div == 0) { exception(5, 38); return; }
        uint32_t num = d[dReg];
        uint32_t q = num / div;
        uint32_t r = num % div;
        sr &= ~(kFlagV | kFlagC);
        if (q > 0xFFFFu) {
            sr |= kFlagV;
        } else {
            d[dReg] = (r << 16) | (q & 0xFFFFu);
            setFlagsLogic(q, Word);
        }
        cycles_ += 140;
        return;
    }

    // DIVS (opMode == 7)
    if (opMode == 7) {
        Ea ea = decodeEa(mode, reg, Word);
        int16_t div = static_cast<int16_t>(readEa(ea, Word));
        if (div == 0) { exception(5, 38); return; }
        int32_t num = static_cast<int32_t>(d[dReg]);
        // Guard against INT32_MIN / -1 UB
        if (num == static_cast<int32_t>(0x80000000u) && div == -1) {
            sr &= ~kFlagC;
            sr |= kFlagV;
            cycles_ += 158;
            return;
        }
        int32_t q = num / div;
        int32_t r = num % div;
        sr &= ~(kFlagV | kFlagC);
        if (q < -32768 || q > 32767) {
            sr |= kFlagV;
        } else {
            d[dReg] = (static_cast<uint32_t>(static_cast<uint16_t>(r)) << 16)
                    | static_cast<uint32_t>(static_cast<uint16_t>(q));
            setFlagsLogic(static_cast<uint32_t>(q), Word);
        }
        cycles_ += 158;
        return;
    }

    // OR
    const Size sz = ((opMode & 3) == 0) ? Byte : ((opMode & 3) == 1 ? Word : Long);
    Ea ea = decodeEa(mode, reg, sz);
    uint32_t eaVal = readEa(ea, sz);
    uint32_t res = (d[dReg] | eaVal) & sizeMask(sz);
    setFlagsLogic(res, sz);
    if (opMode < 3) {
        if (sz == Byte)      d[dReg] = (d[dReg] & 0xFFFFFF00u) | res;
        else if (sz == Word) d[dReg] = (d[dReg] & 0xFFFF0000u) | res;
        else                 d[dReg] = res;
        cycles_ += (sz == Long) ? 6 : 4;
    } else {
        writeEa(ea, sz, res);
        cycles_ += (sz == Long) ? 12 : 8;
    }
}

// Group 9: SUB, SUBX, SUBA
void Cpu68k::execGroup9(uint16_t op) {
    const int dReg   = (op >> 9) & 7;
    const int opMode = (op >> 6) & 7;
    const int mode   = (op >> 3) & 7;
    const int reg    = op & 7;

    // SUBA (opMode 3 = Word, 7 = Long): CCR untouched!
    if (opMode == 3 || opMode == 7) {
        const Size sz = (opMode == 3) ? Word : Long;
        Ea ea = decodeEa(mode, reg, sz);
        uint32_t v = readEa(ea, sz);
        int32_t s = (sz == Word) ? static_cast<int16_t>(v & 0xFFFFu) : static_cast<int32_t>(v);
        a[dReg] -= static_cast<uint32_t>(s);
        cycles_ += (sz == Long) ? 6 : 8;
        return;
    }

    // SUBX: 1001 rrr 1 ss 00 m rrr
    if ((op & 0xF130u) == 0x9100u && (opMode & 3) < 3) {
        const Size sz = ((opMode & 3) == 0) ? Byte : ((opMode & 3) == 1 ? Word : Long);
        if ((op & 0x0008u) == 0) {
            uint32_t r = doSub(d[dReg], d[reg], sz, true, true);
            if (sz == Byte)      d[dReg] = (d[dReg] & 0xFFFFFF00u) | r;
            else if (sz == Word) d[dReg] = (d[dReg] & 0xFFFF0000u) | r;
            else                 d[dReg] = r;
            cycles_ += (sz == Long) ? 8 : 4;
        } else {
            uint32_t stepS = (sz == Byte && reg == 7) ? 2u : static_cast<uint32_t>(sz);
            uint32_t stepD = (sz == Byte && dReg == 7) ? 2u : static_cast<uint32_t>(sz);
            a[reg] -= stepS;
            uint32_t sv = (sz == Byte) ? memRead8(a[reg]) : (sz == Word ? memRead16(a[reg]) : memRead32(a[reg]));
            a[dReg] -= stepD;
            uint32_t dv = (sz == Byte) ? memRead8(a[dReg]) : (sz == Word ? memRead16(a[dReg]) : memRead32(a[dReg]));
            uint32_t r = doSub(dv, sv, sz, true, true);
            if (sz == Byte)      memWrite8(a[dReg], static_cast<uint8_t>(r));
            else if (sz == Word) memWrite16(a[dReg], static_cast<uint16_t>(r));
            else                 memWrite32(a[dReg], r);
            cycles_ += (sz == Long) ? 30 : 18;
        }
        return;
    }

    // SUB
    const Size sz = ((opMode & 3) == 0) ? Byte : ((opMode & 3) == 1 ? Word : Long);
    Ea ea = decodeEa(mode, reg, sz);
    uint32_t eaVal = readEa(ea, sz);
    if (opMode < 3) {
        uint32_t r = doSub(d[dReg], eaVal, sz);
        if (sz == Byte)      d[dReg] = (d[dReg] & 0xFFFFFF00u) | r;
        else if (sz == Word) d[dReg] = (d[dReg] & 0xFFFF0000u) | r;
        else                 d[dReg] = r;
        cycles_ += (sz == Long) ? 6 : 4;
    } else {
        uint32_t r = doSub(eaVal, d[dReg], sz);
        writeEa(ea, sz, r);
        cycles_ += (sz == Long) ? 12 : 8;
    }
}

// Group B: CMP, CMPA, CMPM, EOR
void Cpu68k::execGroupB(uint16_t op) {
    const int dReg   = (op >> 9) & 7;
    const int opMode = (op >> 6) & 7;
    const int mode   = (op >> 3) & 7;
    const int reg    = op & 7;

    // CMPA (opMode 3 = Word, 7 = Long)
    if (opMode == 3 || opMode == 7) {
        const Size sz = (opMode == 3) ? Word : Long;
        Ea ea = decodeEa(mode, reg, sz);
        uint32_t v = readEa(ea, sz);
        uint32_t s = (sz == Word) ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v & 0xFFFFu))) : v;
        doCmp(a[dReg], s, Long);
        cycles_ += 6;
        return;
    }

    // CMP (opMode 0..2)
    if (opMode < 3) {
        const Size sz = (opMode == 0) ? Byte : (opMode == 1 ? Word : Long);
        Ea ea = decodeEa(mode, reg, sz);
        uint32_t src = readEa(ea, sz);
        doCmp(d[dReg], src, sz);
        cycles_ += (sz == Long) ? 6 : 4;
        return;
    }

    // CMPM: 1011 rrr 1 ss 001 rrr
    if (mode == 1) {
        const Size sz = ((opMode & 3) == 0) ? Byte : ((opMode & 3) == 1 ? Word : Long);
        uint32_t stepS = (sz == Byte && reg == 7) ? 2u : static_cast<uint32_t>(sz);
        uint32_t stepD = (sz == Byte && dReg == 7) ? 2u : static_cast<uint32_t>(sz);
        uint32_t sv = (sz == Byte) ? memRead8(a[reg]) : (sz == Word ? memRead16(a[reg]) : memRead32(a[reg]));
        a[reg] += stepS;
        uint32_t dv = (sz == Byte) ? memRead8(a[dReg]) : (sz == Word ? memRead16(a[dReg]) : memRead32(a[dReg]));
        a[dReg] += stepD;
        doCmp(dv, sv, sz);
        cycles_ += (sz == Long) ? 20 : 12;
        return;
    }

    // EOR (opMode 4..6)
    const Size sz = ((opMode & 3) == 0) ? Byte : ((opMode & 3) == 1 ? Word : Long);
    Ea ea = decodeEa(mode, reg, sz);
    uint32_t dst = readEa(ea, sz);
    uint32_t res = (dst ^ d[dReg]) & sizeMask(sz);
    writeEa(ea, sz, res);
    setFlagsLogic(res, sz);
    cycles_ += (sz == Long) ? 8 : 4;
}

// Group C: AND, MULU, MULS, ABCD, EXG
void Cpu68k::execGroupC(uint16_t op) {
    const int dReg   = (op >> 9) & 7;
    const int opMode = (op >> 6) & 7;
    const int mode   = (op >> 3) & 7;
    const int reg    = op & 7;

    // ABCD: 1100 rrr 10000 m rrr
    if ((op & 0xF1F0u) == 0xC100u) {
        if ((op & 0x0008u) == 0) {
            uint8_t r = doAbcd(static_cast<uint8_t>(d[dReg] & 0xFFu), static_cast<uint8_t>(d[reg] & 0xFFu));
            d[dReg] = (d[dReg] & 0xFFFFFF00u) | r;
            cycles_ += 6;
        } else {
            uint32_t stepS = (reg == 7) ? 2u : 1u;
            uint32_t stepD = (dReg == 7) ? 2u : 1u;
            a[reg] -= stepS;
            uint8_t s = memRead8(a[reg]);
            a[dReg] -= stepD;
            uint8_t dst = memRead8(a[dReg]);
            memWrite8(a[dReg], doAbcd(dst, s));
            cycles_ += 18;
        }
        return;
    }

    // EXG: 1100 rx 1 xxxxx ry
    if ((op & 0xF130u) == 0xC100u && (opMode == 5 || opMode == 6)) {
        if ((op & 0x00F8u) == 0x0040u) { std::swap(d[dReg], d[reg]); cycles_ += 6; return; }
        if ((op & 0x00F8u) == 0x0048u) { std::swap(a[dReg], a[reg]); cycles_ += 6; return; }
        if ((op & 0x00F8u) == 0x0088u) { std::swap(d[dReg], a[reg]); cycles_ += 6; return; }
    }

    // MULU (opMode == 3)
    if (opMode == 3) {
        Ea ea = decodeEa(mode, reg, Word);
        uint32_t src = readEa(ea, Word) & 0xFFFFu;
        uint32_t dst = d[dReg] & 0xFFFFu;
        uint32_t res = dst * src;
        d[dReg] = res;
        setFlagsLogic(res, Long);
        cycles_ += 70;
        return;
    }

    // MULS (opMode == 7)
    if (opMode == 7) {
        Ea ea = decodeEa(mode, reg, Word);
        int32_t src = static_cast<int16_t>(readEa(ea, Word));
        int32_t dst = static_cast<int16_t>(d[dReg] & 0xFFFFu);
        uint32_t res = static_cast<uint32_t>(dst * src);
        d[dReg] = res;
        setFlagsLogic(res, Long);
        cycles_ += 70;
        return;
    }

    // AND
    const Size sz = ((opMode & 3) == 0) ? Byte : ((opMode & 3) == 1 ? Word : Long);
    Ea ea = decodeEa(mode, reg, sz);
    uint32_t eaVal = readEa(ea, sz);
    uint32_t res = (d[dReg] & eaVal) & sizeMask(sz);
    setFlagsLogic(res, sz);
    if (opMode < 3) {
        if (sz == Byte)      d[dReg] = (d[dReg] & 0xFFFFFF00u) | res;
        else if (sz == Word) d[dReg] = (d[dReg] & 0xFFFF0000u) | res;
        else                 d[dReg] = res;
        cycles_ += (sz == Long) ? 6 : 4;
    } else {
        writeEa(ea, sz, res);
        cycles_ += (sz == Long) ? 12 : 8;
    }
}

// Group D: ADD, ADDX, ADDA
void Cpu68k::execGroupD(uint16_t op) {
    const int dReg   = (op >> 9) & 7;
    const int opMode = (op >> 6) & 7;
    const int mode   = (op >> 3) & 7;
    const int reg    = op & 7;

    // ADDA (opMode 3 = Word, 7 = Long): CCR untouched!
    if (opMode == 3 || opMode == 7) {
        const Size sz = (opMode == 3) ? Word : Long;
        Ea ea = decodeEa(mode, reg, sz);
        uint32_t v = readEa(ea, sz);
        int32_t s = (sz == Word) ? static_cast<int16_t>(v & 0xFFFFu) : static_cast<int32_t>(v);
        a[dReg] += static_cast<uint32_t>(s);
        cycles_ += (sz == Long) ? 6 : 8;
        return;
    }

    // ADDX: 1101 rrr 1 ss 00 m rrr
    if ((op & 0xF130u) == 0xD100u && (opMode & 3) < 3) {
        const Size sz = ((opMode & 3) == 0) ? Byte : ((opMode & 3) == 1 ? Word : Long);
        if ((op & 0x0008u) == 0) {
            uint32_t r = doAdd(d[dReg], d[reg], sz, true);
            if (sz == Byte)      d[dReg] = (d[dReg] & 0xFFFFFF00u) | r;
            else if (sz == Word) d[dReg] = (d[dReg] & 0xFFFF0000u) | r;
            else                 d[dReg] = r;
            cycles_ += (sz == Long) ? 8 : 4;
        } else {
            uint32_t stepS = (sz == Byte && reg == 7) ? 2u : static_cast<uint32_t>(sz);
            uint32_t stepD = (sz == Byte && dReg == 7) ? 2u : static_cast<uint32_t>(sz);
            a[reg] -= stepS;
            uint32_t sv = (sz == Byte) ? memRead8(a[reg]) : (sz == Word ? memRead16(a[reg]) : memRead32(a[reg]));
            a[dReg] -= stepD;
            uint32_t dv = (sz == Byte) ? memRead8(a[dReg]) : (sz == Word ? memRead16(a[dReg]) : memRead32(a[dReg]));
            uint32_t r = doAdd(dv, sv, sz, true);
            if (sz == Byte)      memWrite8(a[dReg], static_cast<uint8_t>(r));
            else if (sz == Word) memWrite16(a[dReg], static_cast<uint16_t>(r));
            else                 memWrite32(a[dReg], r);
            cycles_ += (sz == Long) ? 30 : 18;
        }
        return;
    }

    // ADD
    const Size sz = ((opMode & 3) == 0) ? Byte : ((opMode & 3) == 1 ? Word : Long);
    Ea ea = decodeEa(mode, reg, sz);
    uint32_t eaVal = readEa(ea, sz);
    if (opMode < 3) {
        uint32_t r = doAdd(d[dReg], eaVal, sz);
        if (sz == Byte)      d[dReg] = (d[dReg] & 0xFFFFFF00u) | r;
        else if (sz == Word) d[dReg] = (d[dReg] & 0xFFFF0000u) | r;
        else                 d[dReg] = r;
        cycles_ += (sz == Long) ? 6 : 4;
    } else {
        uint32_t r = doAdd(eaVal, d[dReg], sz);
        writeEa(ea, sz, r);
        cycles_ += (sz == Long) ? 12 : 8;
    }
}

// Group E: ASL, ASR, LSL, LSR, ROXL, ROXR, ROL, ROR (register & memory)
void Cpu68k::execGroupE(uint16_t op) {
    const int szBits = (op >> 6) & 3;
    const bool isLeft = (op & 0x0100u) != 0;

    Size sz = Word;
    int type = 0; // 0=AS, 1=LS, 2=ROX, 3=RO
    uint32_t count = 1;
    Ea ea;
    bool isMem = (szBits == 3);

    if (isMem) {
        type = (op >> 9) & 3;
        sz = Word;
        count = 1;
        ea = decodeEa((op >> 3) & 7, op & 7, Word);
        cycles_ += 8;
    } else {
        sz = (szBits == 0) ? Byte : (szBits == 1 ? Word : Long);
        type = (op >> 3) & 3;
        const bool isRegCount = (op & 0x0020u) != 0;
        const int cntField = (op >> 9) & 7;
        count = isRegCount ? (d[cntField] & 63u) : (cntField == 0 ? 8u : static_cast<uint32_t>(cntField));
        ea.mode = 0;
        ea.reg = op & 7;
        cycles_ += (sz == Long ? 8 : 6) + static_cast<int>(count * 2u);
    }

    const uint32_t mask = sizeMask(sz);
    const uint32_t sbit = signBit(sz);
    uint32_t val = readEa(ea, sz) & mask;

    if (count == 0) {
        sr &= ~(kFlagN | kFlagZ | kFlagV | kFlagC);
        if (val == 0) sr |= kFlagZ;
        if (val & sbit) sr |= kFlagN;
        if (type == 2 && (sr & kFlagX)) sr |= kFlagC; // ROXL/ROXR count 0 -> C = X
        return;
    }

    bool lastOut = false;
    bool ovf = false;
    bool xFlag = (sr & kFlagX) != 0;

    for (uint32_t i = 0; i < count; ++i) {
        if (isLeft) {
            bool oldMsb = (val & sbit) != 0;
            lastOut = oldMsb;
            val = (val << 1) & mask;
            if (type == 2) { // ROXL
                if (xFlag) val |= 1u;
                xFlag = lastOut;
            } else if (type == 3) { // ROL
                if (lastOut) val |= 1u;
            } else if (type == 0) { // ASL
                bool newMsb = (val & sbit) != 0;
                if (newMsb != oldMsb) ovf = true;
            }
        } else {
            bool oldMsb = (val & sbit) != 0;
            lastOut = (val & 1u) != 0;
            val >>= 1;
            if (type == 0) { // ASR
                if (oldMsb) val |= sbit;
            } else if (type == 2) { // ROXR
                if (xFlag) val |= sbit;
                xFlag = lastOut;
            } else if (type == 3) { // ROR
                if (lastOut) val |= sbit;
            }
        }
    }

    writeEa(ea, sz, val);
    sr &= ~(kFlagN | kFlagZ | kFlagV | kFlagC);
    if (val == 0) sr |= kFlagZ;
    if (val & sbit) sr |= kFlagN;
    if (ovf) sr |= kFlagV;
    if (lastOut) sr |= kFlagC;
    if (type != 3) { // ASL/ASR/LSL/LSR/ROXL/ROXR update X; ROL/ROR do NOT!
        if (lastOut) sr |= kFlagX;
        else         sr &= ~kFlagX;
    }
}

int Cpu68k::step() {
    cycles_ = 0;
    if (checkInterrupt()) {
        totalCycles += static_cast<uint64_t>(cycles_);
        return cycles_;
    }
    if (stopped) {
        totalCycles += 4;
        return 4;
    }

    if (exceptionCount == 0) {
        pcTrace[pcTraceIdx] = pc;
        pcTraceIdx = (pcTraceIdx + 1) & 15;
    }
    const uint16_t op = fetch16();
    switch (op >> 12) {
        case 0x0: execGroup0(op); break;
        case 0x1: execMove(op, Byte); break;
        case 0x2: execMove(op, Long); break;
        case 0x3: execMove(op, Word); break;
        case 0x4: execGroup4(op); break;
        case 0x5: execGroup5(op); break;
        case 0x6: execGroup6(op); break;
        case 0x7: execGroup7(op); break;
        case 0x8: execGroup8(op); break;
        case 0x9: execGroup9(op); break;
        case 0xA: ++illegalCount; lastIllegalOp = op; lastIllegalPc = pc - 2; exception(10); break;
        case 0xB: execGroupB(op); break;
        case 0xC: execGroupC(op); break;
        case 0xD: execGroupD(op); break;
        case 0xE: execGroupE(op); break;
        case 0xF: ++illegalCount; lastIllegalOp = op; lastIllegalPc = pc - 2; exception(11); break;
    }

    if (cycles_ == 0) cycles_ = 4;
    totalCycles += static_cast<uint64_t>(cycles_);
    return cycles_;
}

int Cpu68k::runCycles(int targetCycles) {
    int ran = 0;
    while (ran < targetCycles) {
        ran += step();
    }
    return ran;
}

} // namespace pvs
