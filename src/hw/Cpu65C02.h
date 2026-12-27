#pragma once

#include <cstdint>

namespace pss480 {

class Bus65C02 {
public:
    virtual ~Bus65C02() = default;
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t value) = 0;
};

// Cycle-accurate WDC 65C02 CPU core (as integrated inside the YM3420 "OPU" LSI).
class Cpu65C02 {
public:
    enum Flag : uint8_t {
        FLAG_C = 0x01,
        FLAG_Z = 0x02,
        FLAG_I = 0x04,
        FLAG_D = 0x08,
        FLAG_B = 0x10,
        FLAG_U = 0x20,
        FLAG_V = 0x40,
        FLAG_N = 0x80
    };

    Cpu65C02() = default;
    Cpu65C02(const Cpu65C02& other) noexcept;
    Cpu65C02& operator=(const Cpu65C02& other) noexcept;

    void setFastMemory(uint8_t* lowRam0000, uint8_t* sram2000,
                       const uint8_t* bankRom4000, const uint8_t* fixedRom8000) noexcept {
        fastLowRam_ = lowRam0000;
        fastSram2000_ = sram2000;
        fastBank4000_ = bankRom4000;
        fastRom8000_ = fixedRom8000;
    }

    void reset(Bus65C02& bus);

    // Execute one instruction and return cycles consumed.
    int step(Bus65C02& bus);

    // Edge-triggered NMI and level-triggered IRQ lines.
    void triggerNmi() { nmiPending_ = true; }
    void setIrqLine(bool active) { irqLine_ = active; }
    bool irqLine() const { return irqLine_; }

    // Register inspection / serialization
    uint8_t A = 0;
    uint8_t X = 0;
    uint8_t Y = 0;
    uint8_t S = 0xFF;
    uint8_t P = FLAG_U | FLAG_I;
    uint16_t PC = 0;

    bool waiting() const { return waiting_; }
    bool stopped() const { return stopped_; }
    uint64_t totalCycles() const { return totalCycles_; }
    uint64_t illegalOpCount() const { return illegalOpCount_; }
    uint16_t lastIllegalPc() const { return lastIllegalPc_; }
    uint8_t lastIllegalOp() const { return lastIllegalOp_; }
    void clearIllegalStats() { illegalOpCount_ = 0; lastIllegalPc_ = 0; lastIllegalOp_ = 0; }

private:
    bool nmiPending_ = false;
    bool irqLine_ = false;
    bool waiting_ = false;
    bool stopped_ = false;
    uint64_t totalCycles_ = 0;
    uint64_t illegalOpCount_ = 0;
    uint16_t lastIllegalPc_ = 0;
    uint8_t lastIllegalOp_ = 0;
    uint8_t* fastLowRam_ = nullptr;
    uint8_t* fastSram2000_ = nullptr;
    const uint8_t* fastBank4000_ = nullptr;
    const uint8_t* fastRom8000_ = nullptr;

    inline uint8_t memRead(Bus65C02& bus, uint16_t addr) const {
        if (addr >= 0x8000 && fastRom8000_ != nullptr)
            return fastRom8000_[addr - 0x8000];
        if (addr < 0x0200 && fastLowRam_ != nullptr)
            return fastLowRam_[addr];
        if (addr >= 0x4000 && addr < 0x8000 && fastBank4000_ != nullptr)
            return fastBank4000_[addr - 0x4000];
        if (addr >= 0x2000 && addr < 0x4000 && fastSram2000_ != nullptr)
            return fastSram2000_[addr - 0x2000];
        return bus.read(addr);
    }

    inline void memWrite(Bus65C02& bus, uint16_t addr, uint8_t val) const {
        if (addr < 0x0200 && fastLowRam_ != nullptr) {
            fastLowRam_[addr] = val;
            return;
        }
        if (addr >= 0x2000 && addr < 0x4000 && fastSram2000_ != nullptr) {
            fastSram2000_[addr - 0x2000] = val;
            return;
        }
        if (addr >= 0x4000 && fastRom8000_ != nullptr)
            return;
        bus.write(addr, val);
    }

    inline void setZN(uint8_t v) {
        P = static_cast<uint8_t>((P & ~(FLAG_Z | FLAG_N)) | (v == 0 ? FLAG_Z : 0) | (v & FLAG_N));
    }

    inline uint8_t fetch(Bus65C02& bus) { return memRead(bus, PC++); }
    inline uint16_t fetch16(Bus65C02& bus) {
        uint8_t lo = fetch(bus);
        uint8_t hi = fetch(bus);
        return static_cast<uint16_t>(lo | (uint16_t(hi) << 8));
    }
    inline uint16_t read16(Bus65C02& bus, uint16_t addr) {
        uint8_t lo = memRead(bus, addr);
        uint8_t hi = memRead(bus, static_cast<uint16_t>(addr + 1));
        return static_cast<uint16_t>(lo | (uint16_t(hi) << 8));
    }
    inline uint16_t read16Zp(Bus65C02& bus, uint8_t zp) {
        uint8_t lo = memRead(bus, zp);
        uint8_t hi = memRead(bus, static_cast<uint8_t>(zp + 1));
        return static_cast<uint16_t>(lo | (uint16_t(hi) << 8));
    }
    inline void push(Bus65C02& bus, uint8_t v) {
        memWrite(bus, static_cast<uint16_t>(0x0100 | S), v);
        --S;
    }
    inline uint8_t pull(Bus65C02& bus) {
        ++S;
        return memRead(bus, static_cast<uint16_t>(0x0100 | S));
    }

    void doAdc(uint8_t val);
    void doSbc(uint8_t val);
    void doCmp(uint8_t reg, uint8_t val);
    int doBranch(Bus65C02& bus, bool cond);
    int serviceInterrupt(Bus65C02& bus, uint16_t vector, bool isBrk);
};

} // namespace pss480
