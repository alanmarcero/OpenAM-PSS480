#include "Cpu65C02.h"

namespace pss480 {

Cpu65C02::Cpu65C02(const Cpu65C02& other) noexcept {
    *this = other;
}

Cpu65C02& Cpu65C02::operator=(const Cpu65C02& other) noexcept {
    if (this == &other)
        return *this;
    A = other.A;
    X = other.X;
    Y = other.Y;
    S = other.S;
    P = other.P;
    PC = other.PC;
    nmiPending_ = other.nmiPending_;
    irqLine_ = other.irqLine_;
    waiting_ = other.waiting_;
    stopped_ = other.stopped_;
    totalCycles_ = other.totalCycles_;
    illegalOpCount_ = other.illegalOpCount_;
    lastIllegalPc_ = other.lastIllegalPc_;
    lastIllegalOp_ = other.lastIllegalOp_;
    fastLowRam_ = nullptr;
    fastSram2000_ = nullptr;
    fastBank4000_ = nullptr;
    fastRom8000_ = nullptr;
    return *this;
}

void Cpu65C02::reset(Bus65C02& bus) {
    A = 0;
    X = 0;
    Y = 0;
    S = 0xFD;
    P = FLAG_U | FLAG_I; // 65C02 clears D on reset
    nmiPending_ = false;
    irqLine_ = false;
    waiting_ = false;
    stopped_ = false;
    totalCycles_ = 0;
    illegalOpCount_ = 0;
    lastIllegalPc_ = 0;
    lastIllegalOp_ = 0;
    PC = read16(bus, 0xFFFC);
}

void Cpu65C02::doAdc(uint8_t val) {
    const uint8_t carry = (P & FLAG_C) ? 1 : 0;
    if (P & FLAG_D) {
        // 65C02 BCD addition: Z and N reflect decimal result, V set from binary sum
        uint16_t lo = (A & 0x0F) + (val & 0x0F) + carry;
        uint16_t hi = (A & 0xF0) + (val & 0xF0);
        if (lo > 9) {
            lo += 6;
            hi += 0x10;
        }
        // WDC 65C02 BCD addition: V reflects intermediate (post-low-nibble-adjust) sum, N/Z reflect final result
        const uint8_t mid = static_cast<uint8_t>((hi & 0xF0) | (lo & 0x0F));
        const bool overflow = (~(A ^ val) & (A ^ mid) & 0x80) != 0;
        if (hi > 0x90) {
            hi += 0x60;
        }
        const bool newCarry = hi > 0xFF;
        A = static_cast<uint8_t>((hi & 0xF0) | (lo & 0x0F));
        P = static_cast<uint8_t>((P & ~(FLAG_C | FLAG_V)) | (newCarry ? FLAG_C : 0) | (overflow ? FLAG_V : 0));
        setZN(A);
    } else {
        const uint16_t sum = static_cast<uint16_t>(A) + val + carry;
        const uint8_t res = static_cast<uint8_t>(sum);
        const bool overflow = (~(A ^ val) & (A ^ res) & 0x80) != 0;
        A = res;
        P = static_cast<uint8_t>((P & ~(FLAG_C | FLAG_V)) | (sum > 0xFF ? FLAG_C : 0) | (overflow ? FLAG_V : 0));
        setZN(A);
    }
}

void Cpu65C02::doSbc(uint8_t val) {
    const uint8_t borrow = (P & FLAG_C) ? 0 : 1;
    if (P & FLAG_D) {
        // 65C02 BCD subtraction
        const int16_t binDiff = static_cast<int16_t>(A) - static_cast<int16_t>(val) - borrow;
        const bool overflow = ((A ^ val) & (A ^ static_cast<uint8_t>(binDiff)) & 0x80) != 0;
        int16_t lo = static_cast<int16_t>(A & 0x0F) - static_cast<int16_t>(val & 0x0F) - borrow;
        int16_t hi = static_cast<int16_t>(A >> 4) - static_cast<int16_t>(val >> 4);
        if (lo < 0) {
            lo -= 6;
            --hi;
        }
        bool newCarry = true;
        if (hi < 0) {
            hi -= 6;
            newCarry = false;
        }
        A = static_cast<uint8_t>(((hi & 0x0F) << 4) | (lo & 0x0F));
        P = static_cast<uint8_t>((P & ~(FLAG_C | FLAG_V)) | (newCarry ? FLAG_C : 0) | (overflow ? FLAG_V : 0));
        setZN(A);
    } else {
        const uint8_t inv = static_cast<uint8_t>(~val);
        const uint16_t sum = static_cast<uint16_t>(A) + inv + ((P & FLAG_C) ? 1 : 0);
        const uint8_t res = static_cast<uint8_t>(sum);
        const bool overflow = (~(A ^ inv) & (A ^ res) & 0x80) != 0;
        A = res;
        P = static_cast<uint8_t>((P & ~(FLAG_C | FLAG_V)) | (sum > 0xFF ? FLAG_C : 0) | (overflow ? FLAG_V : 0));
        setZN(A);
    }
}

void Cpu65C02::doCmp(uint8_t reg, uint8_t val) {
    const uint16_t diff = static_cast<uint16_t>(reg) - static_cast<uint16_t>(val);
    P = static_cast<uint8_t>((P & ~FLAG_C) | (reg >= val ? FLAG_C : 0));
    setZN(static_cast<uint8_t>(diff));
}

int Cpu65C02::doBranch(Bus65C02& bus, bool cond) {
    const int8_t offset = static_cast<int8_t>(fetch(bus));
    if (!cond) return 2;
    const uint16_t oldPc = PC;
    PC = static_cast<uint16_t>(PC + offset);
    return ((oldPc ^ PC) & 0xFF00) ? 4 : 3;
}

int Cpu65C02::serviceInterrupt(Bus65C02& bus, uint16_t vector, bool isBrk) {
    push(bus, static_cast<uint8_t>(PC >> 8));
    push(bus, static_cast<uint8_t>(PC & 0xFF));
    const uint8_t pushedP = static_cast<uint8_t>((P | FLAG_U) | (isBrk ? FLAG_B : 0));
    push(bus, isBrk ? pushedP : static_cast<uint8_t>(pushedP & ~FLAG_B));
    P = static_cast<uint8_t>((P | FLAG_I) & ~FLAG_D); // 65C02 clears D on interrupt
    PC = read16(bus, vector);
    waiting_ = false;
    return 7;
}

int Cpu65C02::step(Bus65C02& bus) {
    if (stopped_) {
        totalCycles_ += 2;
        return 2;
    }

    if (nmiPending_) {
        nmiPending_ = false;
        const int cyc = serviceInterrupt(bus, 0xFFFA, false);
        totalCycles_ += cyc;
        return cyc;
    }

    if (irqLine_) {
        if (waiting_) {
            waiting_ = false;
        }
        if (!(P & FLAG_I)) {
            const int cyc = serviceInterrupt(bus, 0xFFFE, false);
            totalCycles_ += cyc;
            return cyc;
        }
    }

    if (waiting_) {
        totalCycles_ += 2;
        return 2;
    }

    const uint16_t opPc = PC;
    const uint8_t op = fetch(bus);
    int cyc = 2;

    // Addressing mode helpers (return effective address; set pageCross where relevant)
    auto addrZp = [&]() -> uint16_t { return fetch(bus); };
    auto addrZpX = [&]() -> uint16_t { return static_cast<uint8_t>(fetch(bus) + X); };
    auto addrZpY = [&]() -> uint16_t { return static_cast<uint8_t>(fetch(bus) + Y); };
    auto addrAbs = [&]() -> uint16_t { return fetch16(bus); };
    auto addrAbsX = [&](bool& cross) -> uint16_t {
        uint16_t base = fetch16(bus);
        uint16_t ea = static_cast<uint16_t>(base + X);
        cross = ((base ^ ea) & 0xFF00) != 0;
        return ea;
    };
    auto addrAbsY = [&](bool& cross) -> uint16_t {
        uint16_t base = fetch16(bus);
        uint16_t ea = static_cast<uint16_t>(base + Y);
        cross = ((base ^ ea) & 0xFF00) != 0;
        return ea;
    };
    auto addrIzX = [&]() -> uint16_t {
        uint8_t zp = static_cast<uint8_t>(fetch(bus) + X);
        return read16Zp(bus, zp);
    };
    auto addrIzY = [&](bool& cross) -> uint16_t {
        uint16_t base = read16Zp(bus, fetch(bus));
        uint16_t ea = static_cast<uint16_t>(base + Y);
        cross = ((base ^ ea) & 0xFF00) != 0;
        return ea;
    };
    auto addrIzp = [&]() -> uint16_t { return read16Zp(bus, fetch(bus)); };

    // Rockwell / WDC 65C02 RMB/SMB/BBR/BBS bit instructions:
    // Low nibble 7 = RMB0..7 (0x07..0x77) / SMB0..7 (0x87..0xF7)
    // Low nibble F = BBR0..7 (0x0F..0x7F) / BBS0..7 (0x8F..0xFF)
    if ((op & 0x0F) == 0x07) {
        const uint8_t bit = static_cast<uint8_t>((op >> 4) & 7);
        const uint8_t zp = fetch(bus);
        uint8_t v = memRead(bus, zp);
        if (op & 0x80) v |= static_cast<uint8_t>(1u << bit);
        else v &= static_cast<uint8_t>(~(1u << bit));
        memWrite(bus, zp, v);
        cyc = 5;
        totalCycles_ += cyc;
        return cyc;
    }
    if ((op & 0x0F) == 0x0F) {
        const uint8_t bit = static_cast<uint8_t>((op >> 4) & 7);
        const uint8_t zp = fetch(bus);
        const int8_t rel = static_cast<int8_t>(fetch(bus));
        const uint8_t v = memRead(bus, zp);
        const bool isSet = (v & (1u << bit)) != 0;
        const bool take = (op & 0x80) ? isSet : !isSet;
        cyc = 5;
        if (take) {
            const uint16_t oldPc = PC;
            PC = static_cast<uint16_t>(PC + rel);
            cyc += (((oldPc ^ PC) & 0xFF00) ? 2 : 1);
        }
        totalCycles_ += cyc;
        return cyc;
    }

    bool cross = false;
    switch (op) {
    // --- BRK / RTI / RTS / JSR / JMP ---
    case 0x00: // BRK
        ++PC; // BRK skips signature byte
        cyc = serviceInterrupt(bus, 0xFFFE, true);
        break;
    case 0x40: // RTI
        P = static_cast<uint8_t>((pull(bus) & ~FLAG_B) | FLAG_U);
        {
            uint8_t lo = pull(bus);
            uint8_t hi = pull(bus);
            PC = static_cast<uint16_t>(lo | (uint16_t(hi) << 8));
        }
        cyc = 6;
        break;
    case 0x60: // RTS
        {
            uint8_t lo = pull(bus);
            uint8_t hi = pull(bus);
            PC = static_cast<uint16_t>((lo | (uint16_t(hi) << 8)) + 1);
        }
        cyc = 6;
        break;
    case 0x20: // JSR abs
        {
            uint16_t target = fetch16(bus);
            uint16_t ret = static_cast<uint16_t>(PC - 1);
            push(bus, static_cast<uint8_t>(ret >> 8));
            push(bus, static_cast<uint8_t>(ret & 0xFF));
            PC = target;
        }
        cyc = 6;
        break;
    case 0x4C: // JMP abs
        PC = fetch16(bus);
        cyc = 3;
        break;
    case 0x6C: // JMP (abs) — 65C02 fixes the NMOS page-wrap bug
        PC = read16(bus, fetch16(bus));
        cyc = 6;
        break;
    case 0x7C: // JMP (abs,X) — 65C02
        PC = read16(bus, static_cast<uint16_t>(fetch16(bus) + X));
        cyc = 6;
        break;

    // --- Branches ---
    case 0x10: cyc = doBranch(bus, (P & FLAG_N) == 0); break; // BPL
    case 0x30: cyc = doBranch(bus, (P & FLAG_N) != 0); break; // BMI
    case 0x50: cyc = doBranch(bus, (P & FLAG_V) == 0); break; // BVC
    case 0x70: cyc = doBranch(bus, (P & FLAG_V) != 0); break; // BVS
    case 0x80: cyc = doBranch(bus, true); break;              // BRA (65C02)
    case 0x90: cyc = doBranch(bus, (P & FLAG_C) == 0); break; // BCC
    case 0xB0: cyc = doBranch(bus, (P & FLAG_C) != 0); break; // BCS
    case 0xD0: cyc = doBranch(bus, (P & FLAG_Z) == 0); break; // BNE
    case 0xF0: cyc = doBranch(bus, (P & FLAG_Z) != 0); break; // BEQ

    // --- Flag Ops ---
    case 0x18: P &= ~FLAG_C; cyc = 2; break; // CLC
    case 0x38: P |=  FLAG_C; cyc = 2; break; // SEC
    case 0x58: P &= ~FLAG_I; cyc = 2; break; // CLI
    case 0x78: P |=  FLAG_I; cyc = 2; break; // SEI
    case 0xB8: P &= ~FLAG_V; cyc = 2; break; // CLV
    case 0xD8: P &= ~FLAG_D; cyc = 2; break; // CLD
    case 0xF8: P |=  FLAG_D; cyc = 2; break; // SED

    // --- Stack & Register Transfers ---
    case 0x08: push(bus, static_cast<uint8_t>(P | FLAG_B | FLAG_U)); cyc = 3; break; // PHP
    case 0x28: P = static_cast<uint8_t>((pull(bus) & ~FLAG_B) | FLAG_U); cyc = 4; break; // PLP
    case 0x48: push(bus, A); cyc = 3; break; // PHA
    case 0x68: A = pull(bus); setZN(A); cyc = 4; break; // PLA
    case 0xDA: push(bus, X); cyc = 3; break; // PHX (65C02)
    case 0xFA: X = pull(bus); setZN(X); cyc = 4; break; // PLX (65C02)
    case 0x5A: push(bus, Y); cyc = 3; break; // PHY (65C02)
    case 0x7A: Y = pull(bus); setZN(Y); cyc = 4; break; // PLY (65C02)
    case 0xAA: X = A; setZN(X); cyc = 2; break; // TAX
    case 0x8A: A = X; setZN(A); cyc = 2; break; // TXA
    case 0xA8: Y = A; setZN(Y); cyc = 2; break; // TAY
    case 0x98: A = Y; setZN(A); cyc = 2; break; // TYA
    case 0xBA: X = S; setZN(X); cyc = 2; break; // TSX
    case 0x9A: S = X; cyc = 2; break;           // TXS
    case 0xE8: ++X; setZN(X); cyc = 2; break;   // INX
    case 0xCA: --X; setZN(X); cyc = 2; break;   // DEX
    case 0xC8: ++Y; setZN(Y); cyc = 2; break;   // INY
    case 0x88: --Y; setZN(Y); cyc = 2; break;   // DEY
    case 0x1A: ++A; setZN(A); cyc = 2; break;   // INC A (65C02)
    case 0x3A: --A; setZN(A); cyc = 2; break;   // DEC A (65C02)
    case 0xEA: cyc = 2; break;                  // NOP
    case 0xCB: waiting_ = true; cyc = 3; break; // WAI (65C02)
    case 0xDB: stopped_ = true; cyc = 3; break; // STP (65C02)

    // --- LDA ---
    case 0xA9: A = fetch(bus); setZN(A); cyc = 2; break;
    case 0xA5: A = memRead(bus, addrZp()); setZN(A); cyc = 3; break;
    case 0xB5: A = memRead(bus, addrZpX()); setZN(A); cyc = 4; break;
    case 0xAD: A = memRead(bus, addrAbs()); setZN(A); cyc = 4; break;
    case 0xBD: A = memRead(bus, addrAbsX(cross)); setZN(A); cyc = 4 + cross; break;
    case 0xB9: A = memRead(bus, addrAbsY(cross)); setZN(A); cyc = 4 + cross; break;
    case 0xA1: A = memRead(bus, addrIzX()); setZN(A); cyc = 6; break;
    case 0xB1: A = memRead(bus, addrIzY(cross)); setZN(A); cyc = 5 + cross; break;
    case 0xB2: A = memRead(bus, addrIzp()); setZN(A); cyc = 5; break; // 65C02

    // --- LDX ---
    case 0xA2: X = fetch(bus); setZN(X); cyc = 2; break;
    case 0xA6: X = memRead(bus, addrZp()); setZN(X); cyc = 3; break;
    case 0xB6: X = memRead(bus, addrZpY()); setZN(X); cyc = 4; break;
    case 0xAE: X = memRead(bus, addrAbs()); setZN(X); cyc = 4; break;
    case 0xBE: X = memRead(bus, addrAbsY(cross)); setZN(X); cyc = 4 + cross; break;

    // --- LDY ---
    case 0xA0: Y = fetch(bus); setZN(Y); cyc = 2; break;
    case 0xA4: Y = memRead(bus, addrZp()); setZN(Y); cyc = 3; break;
    case 0xB4: Y = memRead(bus, addrZpX()); setZN(Y); cyc = 4; break;
    case 0xAC: Y = memRead(bus, addrAbs()); setZN(Y); cyc = 4; break;
    case 0xBC: Y = memRead(bus, addrAbsX(cross)); setZN(Y); cyc = 4 + cross; break;

    // --- STA ---
    case 0x85: memWrite(bus, addrZp(), A); cyc = 3; break;
    case 0x95: memWrite(bus, addrZpX(), A); cyc = 4; break;
    case 0x8D: memWrite(bus, addrAbs(), A); cyc = 4; break;
    case 0x9D: memWrite(bus, addrAbsX(cross), A); cyc = 5; break;
    case 0x99: memWrite(bus, addrAbsY(cross), A); cyc = 5; break;
    case 0x81: memWrite(bus, addrIzX(), A); cyc = 6; break;
    case 0x91: memWrite(bus, addrIzY(cross), A); cyc = 6; break;
    case 0x92: memWrite(bus, addrIzp(), A); cyc = 5; break; // 65C02

    // --- STX / STY / STZ ---
    case 0x86: memWrite(bus, addrZp(), X); cyc = 3; break;
    case 0x96: memWrite(bus, addrZpY(), X); cyc = 4; break;
    case 0x8E: memWrite(bus, addrAbs(), X); cyc = 4; break;
    case 0x84: memWrite(bus, addrZp(), Y); cyc = 3; break;
    case 0x94: memWrite(bus, addrZpX(), Y); cyc = 4; break;
    case 0x8C: memWrite(bus, addrAbs(), Y); cyc = 4; break;
    case 0x64: memWrite(bus, addrZp(), 0); cyc = 3; break;  // STZ zp (65C02)
    case 0x74: memWrite(bus, addrZpX(), 0); cyc = 4; break; // STZ zp,X
    case 0x9C: memWrite(bus, addrAbs(), 0); cyc = 4; break; // STZ abs
    case 0x9E: memWrite(bus, addrAbsX(cross), 0); cyc = 5; break; // STZ abs,X

    // --- ORA ---
    case 0x09: A |= fetch(bus); setZN(A); cyc = 2; break;
    case 0x05: A |= memRead(bus, addrZp()); setZN(A); cyc = 3; break;
    case 0x15: A |= memRead(bus, addrZpX()); setZN(A); cyc = 4; break;
    case 0x0D: A |= memRead(bus, addrAbs()); setZN(A); cyc = 4; break;
    case 0x1D: A |= memRead(bus, addrAbsX(cross)); setZN(A); cyc = 4 + cross; break;
    case 0x19: A |= memRead(bus, addrAbsY(cross)); setZN(A); cyc = 4 + cross; break;
    case 0x01: A |= memRead(bus, addrIzX()); setZN(A); cyc = 6; break;
    case 0x11: A |= memRead(bus, addrIzY(cross)); setZN(A); cyc = 5 + cross; break;
    case 0x12: A |= memRead(bus, addrIzp()); setZN(A); cyc = 5; break;

    // --- AND ---
    case 0x29: A &= fetch(bus); setZN(A); cyc = 2; break;
    case 0x25: A &= memRead(bus, addrZp()); setZN(A); cyc = 3; break;
    case 0x35: A &= memRead(bus, addrZpX()); setZN(A); cyc = 4; break;
    case 0x2D: A &= memRead(bus, addrAbs()); setZN(A); cyc = 4; break;
    case 0x3D: A &= memRead(bus, addrAbsX(cross)); setZN(A); cyc = 4 + cross; break;
    case 0x39: A &= memRead(bus, addrAbsY(cross)); setZN(A); cyc = 4 + cross; break;
    case 0x21: A &= memRead(bus, addrIzX()); setZN(A); cyc = 6; break;
    case 0x31: A &= memRead(bus, addrIzY(cross)); setZN(A); cyc = 5 + cross; break;
    case 0x32: A &= memRead(bus, addrIzp()); setZN(A); cyc = 5; break;

    // --- EOR ---
    case 0x49: A ^= fetch(bus); setZN(A); cyc = 2; break;
    case 0x45: A ^= memRead(bus, addrZp()); setZN(A); cyc = 3; break;
    case 0x55: A ^= memRead(bus, addrZpX()); setZN(A); cyc = 4; break;
    case 0x4D: A ^= memRead(bus, addrAbs()); setZN(A); cyc = 4; break;
    case 0x5D: A ^= memRead(bus, addrAbsX(cross)); setZN(A); cyc = 4 + cross; break;
    case 0x59: A ^= memRead(bus, addrAbsY(cross)); setZN(A); cyc = 4 + cross; break;
    case 0x41: A ^= memRead(bus, addrIzX()); setZN(A); cyc = 6; break;
    case 0x51: A ^= memRead(bus, addrIzY(cross)); setZN(A); cyc = 5 + cross; break;
    case 0x52: A ^= memRead(bus, addrIzp()); setZN(A); cyc = 5; break;

    // --- ADC ---
    case 0x69: doAdc(fetch(bus)); cyc = 2 + ((P & FLAG_D) ? 1 : 0); break;
    case 0x65: doAdc(memRead(bus, addrZp())); cyc = 3 + ((P & FLAG_D) ? 1 : 0); break;
    case 0x75: doAdc(memRead(bus, addrZpX())); cyc = 4 + ((P & FLAG_D) ? 1 : 0); break;
    case 0x6D: doAdc(memRead(bus, addrAbs())); cyc = 4 + ((P & FLAG_D) ? 1 : 0); break;
    case 0x7D: doAdc(memRead(bus, addrAbsX(cross))); cyc = 4 + cross + ((P & FLAG_D) ? 1 : 0); break;
    case 0x79: doAdc(memRead(bus, addrAbsY(cross))); cyc = 4 + cross + ((P & FLAG_D) ? 1 : 0); break;
    case 0x61: doAdc(memRead(bus, addrIzX())); cyc = 6 + ((P & FLAG_D) ? 1 : 0); break;
    case 0x71: doAdc(memRead(bus, addrIzY(cross))); cyc = 5 + cross + ((P & FLAG_D) ? 1 : 0); break;
    case 0x72: doAdc(memRead(bus, addrIzp())); cyc = 5 + ((P & FLAG_D) ? 1 : 0); break;

    // --- SBC ---
    case 0xE9: doSbc(fetch(bus)); cyc = 2 + ((P & FLAG_D) ? 1 : 0); break;
    case 0xE5: doSbc(memRead(bus, addrZp())); cyc = 3 + ((P & FLAG_D) ? 1 : 0); break;
    case 0xF5: doSbc(memRead(bus, addrZpX())); cyc = 4 + ((P & FLAG_D) ? 1 : 0); break;
    case 0xED: doSbc(memRead(bus, addrAbs())); cyc = 4 + ((P & FLAG_D) ? 1 : 0); break;
    case 0xFD: doSbc(memRead(bus, addrAbsX(cross))); cyc = 4 + cross + ((P & FLAG_D) ? 1 : 0); break;
    case 0xF9: doSbc(memRead(bus, addrAbsY(cross))); cyc = 4 + cross + ((P & FLAG_D) ? 1 : 0); break;
    case 0xE1: doSbc(memRead(bus, addrIzX())); cyc = 6 + ((P & FLAG_D) ? 1 : 0); break;
    case 0xF1: doSbc(memRead(bus, addrIzY(cross))); cyc = 5 + cross + ((P & FLAG_D) ? 1 : 0); break;
    case 0xF2: doSbc(memRead(bus, addrIzp())); cyc = 5 + ((P & FLAG_D) ? 1 : 0); break;

    // --- CMP / CPX / CPY ---
    case 0xC9: doCmp(A, fetch(bus)); cyc = 2; break;
    case 0xC5: doCmp(A, memRead(bus, addrZp())); cyc = 3; break;
    case 0xD5: doCmp(A, memRead(bus, addrZpX())); cyc = 4; break;
    case 0xCD: doCmp(A, memRead(bus, addrAbs())); cyc = 4; break;
    case 0xDD: doCmp(A, memRead(bus, addrAbsX(cross))); cyc = 4 + cross; break;
    case 0xD9: doCmp(A, memRead(bus, addrAbsY(cross))); cyc = 4 + cross; break;
    case 0xC1: doCmp(A, memRead(bus, addrIzX())); cyc = 6; break;
    case 0xD1: doCmp(A, memRead(bus, addrIzY(cross))); cyc = 5 + cross; break;
    case 0xD2: doCmp(A, memRead(bus, addrIzp())); cyc = 5; break;
    case 0xE0: doCmp(X, fetch(bus)); cyc = 2; break;
    case 0xE4: doCmp(X, memRead(bus, addrZp())); cyc = 3; break;
    case 0xEC: doCmp(X, memRead(bus, addrAbs())); cyc = 4; break;
    case 0xC0: doCmp(Y, fetch(bus)); cyc = 2; break;
    case 0xC4: doCmp(Y, memRead(bus, addrZp())); cyc = 3; break;
    case 0xCC: doCmp(Y, memRead(bus, addrAbs())); cyc = 4; break;

    // --- BIT / TSB / TRB ---
    case 0x89: { // BIT #imm (65C02: ONLY affects Z flag, NOT N or V!)
        uint8_t v = fetch(bus);
        P = static_cast<uint8_t>((P & ~FLAG_Z) | ((A & v) == 0 ? FLAG_Z : 0));
        cyc = 2;
        break;
    }
    case 0x24:
    case 0x34:
    case 0x2C:
    case 0x3C: {
        uint16_t ea = (op == 0x24) ? addrZp() : (op == 0x34) ? addrZpX() : (op == 0x2C) ? addrAbs() : addrAbsX(cross);
        uint8_t v = memRead(bus, ea);
        P = static_cast<uint8_t>((P & ~(FLAG_Z | FLAG_N | FLAG_V)) | ((A & v) == 0 ? FLAG_Z : 0) | (v & (FLAG_N | FLAG_V)));
        cyc = (op == 0x24) ? 3 : (op == 0x34 || op == 0x2C) ? 4 : (4 + cross);
        break;
    }
    case 0x04:
    case 0x0C: { // TSB (65C02)
        uint16_t ea = (op == 0x04) ? addrZp() : addrAbs();
        uint8_t v = memRead(bus, ea);
        P = static_cast<uint8_t>((P & ~FLAG_Z) | ((A & v) == 0 ? FLAG_Z : 0));
        memWrite(bus, ea, static_cast<uint8_t>(v | A));
        cyc = (op == 0x04) ? 5 : 6;
        break;
    }
    case 0x14:
    case 0x1C: { // TRB (65C02)
        uint16_t ea = (op == 0x14) ? addrZp() : addrAbs();
        uint8_t v = memRead(bus, ea);
        P = static_cast<uint8_t>((P & ~FLAG_Z) | ((A & v) == 0 ? FLAG_Z : 0));
        memWrite(bus, ea, static_cast<uint8_t>(v & ~A));
        cyc = (op == 0x14) ? 5 : 6;
        break;
    }

    // --- ASL ---
    case 0x0A:
        P = static_cast<uint8_t>((P & ~FLAG_C) | ((A & 0x80) ? FLAG_C : 0));
        A = static_cast<uint8_t>(A << 1);
        setZN(A);
        cyc = 2;
        break;
    case 0x06: case 0x16: case 0x0E: case 0x1E: {
        uint16_t ea = (op == 0x06) ? addrZp() : (op == 0x16) ? addrZpX() : (op == 0x0E) ? addrAbs() : addrAbsX(cross);
        uint8_t v = memRead(bus, ea);
        P = static_cast<uint8_t>((P & ~FLAG_C) | ((v & 0x80) ? FLAG_C : 0));
        v = static_cast<uint8_t>(v << 1);
        memWrite(bus, ea, v);
        setZN(v);
        cyc = (op == 0x06) ? 5 : (op == 0x16 || op == 0x0E) ? 6 : (6 + cross);
        break;
    }

    // --- LSR ---
    case 0x4A:
        P = static_cast<uint8_t>((P & ~FLAG_C) | (A & 0x01));
        A >>= 1;
        setZN(A);
        cyc = 2;
        break;
    case 0x46: case 0x56: case 0x4E: case 0x5E: {
        uint16_t ea = (op == 0x46) ? addrZp() : (op == 0x56) ? addrZpX() : (op == 0x4E) ? addrAbs() : addrAbsX(cross);
        uint8_t v = memRead(bus, ea);
        P = static_cast<uint8_t>((P & ~FLAG_C) | (v & 0x01));
        v >>= 1;
        memWrite(bus, ea, v);
        setZN(v);
        cyc = (op == 0x46) ? 5 : (op == 0x56 || op == 0x4E) ? 6 : (6 + cross);
        break;
    }

    // --- ROL ---
    case 0x2A: {
        uint8_t c = (P & FLAG_C) ? 1 : 0;
        P = static_cast<uint8_t>((P & ~FLAG_C) | ((A & 0x80) ? FLAG_C : 0));
        A = static_cast<uint8_t>((A << 1) | c);
        setZN(A);
        cyc = 2;
        break;
    }
    case 0x26: case 0x36: case 0x2E: case 0x3E: {
        uint16_t ea = (op == 0x26) ? addrZp() : (op == 0x36) ? addrZpX() : (op == 0x2E) ? addrAbs() : addrAbsX(cross);
        uint8_t v = memRead(bus, ea);
        uint8_t c = (P & FLAG_C) ? 1 : 0;
        P = static_cast<uint8_t>((P & ~FLAG_C) | ((v & 0x80) ? FLAG_C : 0));
        v = static_cast<uint8_t>((v << 1) | c);
        memWrite(bus, ea, v);
        setZN(v);
        cyc = (op == 0x26) ? 5 : (op == 0x36 || op == 0x2E) ? 6 : (6 + cross);
        break;
    }

    // --- ROR ---
    case 0x6A: {
        uint8_t c = (P & FLAG_C) ? 0x80 : 0;
        P = static_cast<uint8_t>((P & ~FLAG_C) | (A & 0x01));
        A = static_cast<uint8_t>((A >> 1) | c);
        setZN(A);
        cyc = 2;
        break;
    }
    case 0x66: case 0x76: case 0x6E: case 0x7E: {
        uint16_t ea = (op == 0x66) ? addrZp() : (op == 0x76) ? addrZpX() : (op == 0x6E) ? addrAbs() : addrAbsX(cross);
        uint8_t v = memRead(bus, ea);
        uint8_t c = (P & FLAG_C) ? 0x80 : 0;
        P = static_cast<uint8_t>((P & ~FLAG_C) | (v & 0x01));
        v = static_cast<uint8_t>((v >> 1) | c);
        memWrite(bus, ea, v);
        setZN(v);
        cyc = (op == 0x66) ? 5 : (op == 0x76 || op == 0x6E) ? 6 : (6 + cross);
        break;
    }

    // --- INC / DEC memory ---
    case 0xE6: case 0xF6: case 0xEE: case 0xFE: {
        uint16_t ea = (op == 0xE6) ? addrZp() : (op == 0xF6) ? addrZpX() : (op == 0xEE) ? addrAbs() : addrAbsX(cross);
        uint8_t v = static_cast<uint8_t>(memRead(bus, ea) + 1);
        memWrite(bus, ea, v);
        setZN(v);
        cyc = (op == 0xE6) ? 5 : (op == 0xF6 || op == 0xEE) ? 6 : 7;
        break;
    }
    case 0xC6: case 0xD6: case 0xCE: case 0xDE: {
        uint16_t ea = (op == 0xC6) ? addrZp() : (op == 0xD6) ? addrZpX() : (op == 0xCE) ? addrAbs() : addrAbsX(cross);
        uint8_t v = static_cast<uint8_t>(memRead(bus, ea) - 1);
        memWrite(bus, ea, v);
        setZN(v);
        cyc = (op == 0xC6) ? 5 : (op == 0xD6 || op == 0xCE) ? 6 : 7;
        break;
    }

    // --- 65C02 undefined NOPs (documented cycle/length behavior on WDC 65C02) ---
    default:
        ++illegalOpCount_;
        lastIllegalPc_ = opPc;
        lastIllegalOp_ = op;
        // 65C02 NOP lengths by column
        if ((op & 0x0F) == 0x02 || op == 0x44 || op == 0x54 || op == 0xD4 || op == 0xF4) {
            fetch(bus);
            cyc = (op == 0x44) ? 3 : ((op & 0x0F) == 0x04 ? 4 : 2);
        } else if (op == 0x5C || op == 0xDC || op == 0xFC) {
            fetch16(bus);
            cyc = (op == 0x5C) ? 8 : 4;
        } else {
            cyc = 1;
        }
        break;
    }

    totalCycles_ += cyc;
    return cyc;
}

} // namespace pss480
