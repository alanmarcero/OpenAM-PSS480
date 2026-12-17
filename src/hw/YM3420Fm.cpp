#include "YM3420Fm.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace pss480 {

uint16_t YM3420Fm::sLogSinTable[256] = {};
uint16_t YM3420Fm::sExpTable[256] = {};

namespace {

constexpr double kPi = 3.14159265358979323846;

// Yamaha OPM/OPN/OPL EG counter increment patterns (8 steps per rate group, 4 sub-rates).
constexpr uint8_t kEgIncTable[19][8] = {
    {0, 1, 0, 1, 0, 1, 0, 1}, // 0
    {0, 1, 0, 1, 1, 1, 0, 1}, // 1
    {0, 1, 1, 1, 0, 1, 1, 1}, // 2
    {0, 1, 1, 1, 1, 1, 1, 1}, // 3
    {1, 1, 1, 1, 1, 1, 1, 1}, // 4
    {1, 1, 1, 2, 1, 1, 1, 2}, // 5
    {1, 2, 1, 2, 1, 2, 1, 2}, // 6
    {1, 2, 2, 2, 1, 2, 2, 2}, // 7
    {2, 2, 2, 2, 2, 2, 2, 2}, // 8
    {2, 2, 2, 4, 2, 2, 2, 4}, // 9
    {2, 4, 2, 4, 2, 4, 2, 4}, // 10
    {2, 4, 4, 4, 2, 4, 4, 4}, // 11
    {4, 4, 4, 4, 4, 4, 4, 4}, // 12
    {4, 4, 4, 8, 4, 4, 4, 8}, // 13
    {4, 8, 4, 8, 4, 8, 4, 8}, // 14
    {4, 8, 8, 8, 4, 8, 8, 8}, // 15
    {8, 8, 8, 8, 8, 8, 8, 8}, // 16
    {0, 0, 0, 0, 0, 0, 0, 0}, // 17 (rate 0/1 = frozen)
    {0, 0, 0, 0, 0, 0, 0, 0}  // 18
};

// Standard Yamaha OPM/OPN detune table (indexed by [mag 0..3][kc 0..31], extended gently for mag 4..7)
constexpr uint8_t kDetuneBase[4][32] = {
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 8, 8, 8 },
    { 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 8, 9,10,11,12,13,14,16,16,16,16 },
    { 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 8, 9,10,11,12,13,14,16,17,19,20,22,22,22,22 }
};

inline uint8_t computeKeyCode(uint8_t block, uint16_t fnum) {
    // 5-bit key code (block 0..7 in bits 4:2, top 2 bits of fnum in bits 1:0)
    const uint8_t top2 = static_cast<uint8_t>((fnum >> 11) & 0x03);
    return static_cast<uint8_t>(((block & 0x07) << 2) | top2);
}

inline uint8_t egRateStep(uint8_t rate6, uint32_t egCounter) {
    if (rate6 < 2) return 0;
    if (rate6 >= 60) {
        return 8; // Maximum rate: 8 EG steps per tick
    }
    if (rate6 >= 48) {
        // Rates 48..59 -> rows 4..15 (steps 1..8 every tick)
        return kEgIncTable[4 + (rate6 - 48)][egCounter & 7];
    }
    // Rates 2..47 -> shift = 11 - (rate6 >> 2) in 0..11
    const int shift = 11 - (rate6 >> 2);
    if (shift > 0) {
        const uint32_t mask = (1u << shift) - 1u;
        if ((egCounter & mask) != 0) return 0;
    }
    const int row = (rate6 < 4) ? (rate6 & 1) : (rate6 & 3);
    return kEgIncTable[row][(egCounter >> shift) & 7];
}

// PMS scale (in 1/1024ths of fnum at max PMD=127, matching Yamaha OPM vibrato depth)
constexpr uint16_t kPmsDepth[8] = { 0, 5, 10, 20, 40, 80, 160, 320 };

// AMS shift (right-shift on LFO AM value 0..127 -> 0, 23.9, 47.8, 95.6 dB scaled to 10-bit EG)
constexpr uint8_t kAmsShift[4] = { 8, 2, 1, 0 };

} // namespace

void YM3420Fm::initTables() {
    static std::once_flag once;
    std::call_once(once, [] {
        for (int i = 0; i < 256; ++i) {
            // Quarter-wave log-sine: -log2(sin((i + 0.5) * pi / 512)) * 256
            const double s = std::sin((static_cast<double>(i) + 0.5) * kPi / 512.0);
            const double logVal = -std::log2(s) * 256.0;
            sLogSinTable[i] = static_cast<uint16_t>(std::lround(logVal));

            // Exact Yamaha exponential table: round(2^(-(i + 1) / 256) * 2048) -> [1024..2042]
            const double expVal = std::pow(2.0, -static_cast<double>(i + 1) / 256.0) * 2048.0;
            sExpTable[i] = static_cast<uint16_t>(std::lround(expVal));
        }
    });
}

YM3420Fm::YM3420Fm() {
    initTables();
    reset();
}

void YM3420Fm::reset() {
    voices_.fill(Voice{});
    for (auto& v : voices_) {
        v.op[0].tl = 0x7F;
        v.op[1].tl = 0x7F;
        v.op[0].egLevel = 0x3FF;
        v.op[1].egLevel = 0x3FF;
    }
    timers_.fill(Timer{});
    lfoFreq_ = 0x31;
    lfoAmd_ = 0;
    lfoPmd_ = 0;
    lfoWave_ = 2;
    lfoPhase_ = 0;
    lfoLfsr_ = 0x1FFFFu;
    lfoPmVal_ = 0;
    lfoAmVal_ = 0;
    sampleCount_ = 0;
    egClockDiv_ = 0;
    egCounter_ = 0;
    regs_.fill(0);
    totalRegWrites_ = 0;
    totalKeyOns_ = 0;
}

uint8_t YM3420Fm::readStatus() const {
    uint8_t st = 0; // Bit 7 = BUSY (0 = ready)
    for (int t = 0; t < kNumTimers; ++t) {
        if (timers_[t].irqFlag) {
            st |= static_cast<uint8_t>(1u << t);
        }
    }
    return st;
}

bool YM3420Fm::irqActive() const {
    for (int t = 0; t < kNumTimers; ++t) {
        if (timers_[t].irqFlag && timers_[t].irqEnable) {
            return true;
        }
    }
    return false;
}

void YM3420Fm::setOperatorKeyOn(Operator& op, bool on, uint8_t keyCode) {
    if (on && !op.keyOn) {
        op.keyOn = true;
        op.phase = 0;
        op.fb[0] = 0;
        op.fb[1] = 0;
        const uint8_t ksr = static_cast<uint8_t>(keyCode >> (3 - op.ks));
        const uint8_t effAr = static_cast<uint8_t>(std::min<int>(63, op.ar + ksr));
        if (effAr >= 62) {
            op.egLevel = 0;
            op.egState = EgState::Decay1;
        } else if (op.ar == 0) {
            op.egState = EgState::Off;
        } else {
            op.egState = EgState::Attack;
        }
    } else if (!on && op.keyOn) {
        op.keyOn = false;
        if (op.egState != EgState::Off) {
            op.egState = EgState::Release;
        }
    }
}

void YM3420Fm::writeReg(uint8_t reg, uint8_t value) {
    regs_[reg] = value;
    ++totalRegWrites_;

    // --- Global & Timer registers ($00..$17, $1E) ---
    if (reg == 0x01) {
        if (value & 0x02) lfoPhase_ = 0;
        return;
    }
    if (reg == 0x08) {
        // Key-On / Key-Off for pair = value & 7:
        //   Even voice (2*pair):   bits 4:3 (0x18) -> op0 = bit3, op1 = bit4
        //   Odd voice  (2*pair+1): bits 6:5 (0x60) -> op0 = bit5, op1 = bit6
        const int pair = value & 0x07;
        if (pair < kNumPairs) {
            Voice& vEven = voices_[pair * 2];
            Voice& vOdd  = voices_[pair * 2 + 1];
            const uint8_t kcEven = computeKeyCode(vEven.block, vEven.fnum);
            const uint8_t kcOdd  = computeKeyCode(vOdd.block, vOdd.fnum);
            const bool e0 = (value & 0x08) != 0;
            const bool e1 = (value & 0x10) != 0;
            const bool o0 = (value & 0x20) != 0;
            const bool o1 = (value & 0x40) != 0;
            if ((e1 && !vEven.op[1].keyOn) || (o1 && !vOdd.op[1].keyOn)) {
                ++totalKeyOns_;
            }
            setOperatorKeyOn(vEven.op[0], e0, kcEven);
            setOperatorKeyOn(vEven.op[1], e1, kcEven);
            setOperatorKeyOn(vOdd.op[0],  o0, kcOdd);
            setOperatorKeyOn(vOdd.op[1],  o1, kcOdd);
        }
        return;
    }
    if (reg == 0x0A) {
        const int t = (value >> 6) & 3;
        timers_[t].reloadHi = value & 0x3F;
        timers_[t].reload = static_cast<uint16_t>((uint16_t(timers_[t].reloadHi) << 6) | timers_[t].reloadLo);
        if (timers_[t].reload == 0) timers_[t].reload = 1;
        return;
    }
    if (reg == 0x0B) {
        const int t = (value >> 6) & 3;
        timers_[t].reloadLo = value & 0x3F;
        timers_[t].reload = static_cast<uint16_t>((uint16_t(timers_[t].reloadHi) << 6) | timers_[t].reloadLo);
        if (timers_[t].reload == 0) timers_[t].reload = 1;
        if (timers_[t].counter > timers_[t].reload) {
            timers_[t].counter = timers_[t].reload;
        }
        return;
    }
    if (reg >= 0x0C && reg <= 0x0F) {
        const int t = reg - 0x0C;
        Timer& tm = timers_[t];
        const bool wasRunning = tm.running;
        tm.running = (value & 0x01) != 0;
        tm.irqEnable = (value & 0x02) != 0;
        if (value & 0x04) {
            tm.irqFlag = false;
        }
        if (tm.running && !wasRunning) {
            tm.counter = tm.reload;
        }
        return;
    }
    if (reg == 0x16) {
        lfoFreq_ = value;
        return;
    }
    if (reg == 0x17) {
        if (value & 0x80) lfoPmd_ = value & 0x7F;
        else              lfoAmd_ = value & 0x7F;
        return;
    }
    if (reg == 0x1E) {
        lfoWave_ = value & 0x03;
        return;
    }

    // --- Per-Voice Channel Registers ($18..$3D, bit 7 of value selects odd/even voice in pair) ---
    if (reg >= 0x18 && reg <= 0x3F) {
        const int group = reg & 0xF8;
        const int pair  = reg & 0x07;
        if (pair >= kNumPairs) return;
        const int voiceIdx = pair * 2 + ((value & 0x80) ? 1 : 0);
        Voice& v = voices_[voiceIdx];
        const uint8_t d = value & 0x7F;

        switch (group) {
        case 0x18: // PMS (bits 6:4), AMS (bits 1:0)
            v.pms = (d >> 4) & 0x07;
            v.ams = d & 0x03;
            break;
        case 0x20: // Out enable (bit 6), Feedback (bits 5:3)
            v.outEnable = (d & 0x40) != 0;
            v.fb = (d >> 3) & 0x07;
            break;
        case 0x28: // F-Number bits [10:6] (bits 4:0)
            v.fnum = static_cast<uint16_t>((v.fnum & ~0x07C0u) | (uint16_t(d & 0x1F) << 6));
            break;
        case 0x30: // F-Number bits [5:0] (bits 5:0)
            v.fnum = static_cast<uint16_t>((v.fnum & ~0x003Fu) | (d & 0x3F));
            break;
        case 0x38: // F-Number bits [12:11] (bits 6:5), Block [2:0] (bits 4:2)
            v.fnum = static_cast<uint16_t>((v.fnum & ~0x1800u) | (uint16_t((d >> 5) & 0x03) << 11));
            v.block = (d >> 2) & 0x07;
            break;
        default:
            break;
        }
        return;
    }

    // --- Per-Operator Registers ($40..$FF) ---
    // Address layout: base ($40,$60,$80,$A0,$C0,$E0) + (odd ? 0x10 : 0) + (op ? 0x08 : 0) + pair (0..5)
    if (reg >= 0x40) {
        const int base  = reg & 0xE0;
        const int odd   = (reg & 0x10) ? 1 : 0;
        const int opIdx = (reg & 0x08) ? 1 : 0; // 0 = Modulator, 1 = Carrier
        const int pair  = reg & 0x07;
        if (pair >= kNumPairs) return;
        Operator& op = voices_[pair * 2 + odd].op[opIdx];

        switch (base) {
        case 0x40: // DT1 (7:4) | MUL (3:0)
            op.dt1 = (value >> 4) & 0x0F;
            op.mul = value & 0x0F;
            break;
        case 0x60: // EG Reverb (7) | TL (6:0)
            op.egReverb = (value & 0x80) != 0;
            op.tl = value & 0x7F;
            break;
        case 0x80: // KS (7:6) | AR (5:0)
            op.ks = (value >> 6) & 0x03;
            op.ar = value & 0x3F;
            break;
        case 0xA0: // AME (7) | DT2 (6) | D1R (5:0)
            op.ame = (value & 0x80) != 0;
            op.dt2 = (value & 0x40) != 0;
            op.d1r = value & 0x3F;
            break;
        case 0xC0: // SIN TBL (7:6) | D2R (5:0)
            op.wave = (value >> 6) & 0x03;
            op.d2r  = value & 0x3F;
            break;
        case 0xE0: // D1L (7:4) | RR (3:0)
            op.d1l = (value >> 4) & 0x0F;
            op.rr  = value & 0x0F;
            break;
        default:
            break;
        }
    }
}

void YM3420Fm::stepTimers() {
    for (int t = 0; t < kNumTimers; ++t) {
        Timer& tm = timers_[t];
        if (!tm.running) continue;
        if (tm.counter > 0) {
            --tm.counter;
        }
        if (tm.counter == 0) {
            tm.counter = tm.reload;
            tm.irqFlag = true;
        }
    }
}

void YM3420Fm::stepLfo() {
    // Yamaha OPM-like LFO frequency divider:
    // At lfoFreq_ = 0x31 (~5.5 Hz vibrato) with 24-bit accumulator @ 57,291.67 Hz:
    // inc ≈ (16 + (lfoFreq & 0x0F)) << (lfoFreq >> 4) -> shifted to yield ~5.5 Hz at 0x31.
    // Let's calibrate: at lfoFreq=0x31 -> (16 + 1) << 3 = 136. 5.5 Hz * 2^24 / 57291.67 = 1610 -> ~12 * 136!
    const uint32_t mant = 16u + (lfoFreq_ & 0x0Fu);
    const uint32_t exp  = (lfoFreq_ >> 4) & 0x0Fu;
    const uint32_t inc  = (mant << std::min<uint32_t>(exp, 12u)) * 12u;
    const uint8_t prevP8 = static_cast<uint8_t>(lfoPhase_ >> 16);
    lfoPhase_ = (lfoPhase_ + inc) & 0x00FFFFFFu;

    const uint8_t p8 = static_cast<uint8_t>(lfoPhase_ >> 16);
    if (lfoWave_ == 3 && p8 != prevP8) {
        const uint32_t bit = ((lfoLfsr_ >> 0) ^ (lfoLfsr_ >> 3)) & 1u;
        lfoLfsr_ = (lfoLfsr_ >> 1) | (bit << 16);
    }
    switch (lfoWave_) {
    case 0: // Sawtooth
        lfoPmVal_ = static_cast<int32_t>(p8) - 128;
        lfoAmVal_ = p8;
        break;
    case 1: // Square
        lfoPmVal_ = (p8 < 128) ? 127 : -128;
        lfoAmVal_ = (p8 < 128) ? 255 : 0;
        break;
    case 3: // Noise (17-bit LFSR)
        lfoPmVal_ = static_cast<int32_t>((lfoLfsr_ & 0xFFu)) - 128;
        lfoAmVal_ = lfoLfsr_ & 0xFFu;
        break;
    case 2: // Triangle (default on PSS-480: $1E = 0x02)
    default: {
        // Quarter-cycle triangle centered at 0
        int32_t tri = 0;
        if (p8 < 64)       tri = static_cast<int32_t>(p8) * 2;
        else if (p8 < 192) tri = 127 - static_cast<int32_t>(p8 - 64) * 2;
        else               tri = -128 + static_cast<int32_t>(p8 - 192) * 2;
        lfoPmVal_ = tri;
        lfoAmVal_ = static_cast<uint32_t>(p8 < 128 ? (p8 * 2) : ((255 - p8) * 2));
        break;
    }
    }
}

void YM3420Fm::stepOpEnvelope(Operator& op, uint8_t keyCode) {
    if (op.egState == EgState::Off) {
        op.egLevel = 0x3FF;
        return;
    }

    const uint8_t ksr = static_cast<uint8_t>(keyCode >> (3 - op.ks));

    switch (op.egState) {
    case EgState::Attack: {
        if (op.ar == 0) return;
        const uint8_t effRate = static_cast<uint8_t>(std::min<int>(63, op.ar + ksr));
        if (effRate >= 62) {
            op.egLevel = 0;
            op.egState = EgState::Decay1;
            return;
        }
        const uint8_t step = egRateStep(effRate, egCounter_);
        if (step > 0) {
            const int32_t delta = ((~static_cast<int32_t>(op.egLevel)) * step) >> 4;
            int32_t next = static_cast<int32_t>(op.egLevel) + delta;
            if (next <= 0) {
                op.egLevel = 0;
                op.egState = EgState::Decay1;
            } else {
                op.egLevel = static_cast<uint16_t>(next);
            }
        }
        break;
    }
    case EgState::Decay1: {
        const uint16_t sustainTarget = (op.d1l == 15) ? 0x3E0 : static_cast<uint16_t>(op.d1l << 5);
        if (op.egLevel >= sustainTarget) {
            op.egState = EgState::Decay2;
            break;
        }
        if (op.d1r == 0) break;
        const uint8_t effRate = static_cast<uint8_t>(std::min<int>(63, op.d1r + ksr));
        const uint8_t step = egRateStep(effRate, egCounter_);
        if (step > 0) {
            uint16_t next = static_cast<uint16_t>(op.egLevel + step);
            if (next >= sustainTarget) {
                op.egLevel = std::min<uint16_t>(next, 0x3FF);
                op.egState = EgState::Decay2;
            } else {
                op.egLevel = next;
            }
        }
        break;
    }
    case EgState::Decay2: {
        if (op.d2r == 0) break;
        const uint8_t effRate = static_cast<uint8_t>(std::min<int>(63, op.d2r + ksr));
        const uint8_t step = egRateStep(effRate, egCounter_);
        if (step > 0) {
            uint16_t next = static_cast<uint16_t>(op.egLevel + step);
            if (next >= 0x3FF) {
                op.egLevel = 0x3FF;
                op.egState = EgState::Off;
            } else {
                op.egLevel = next;
            }
        }
        break;
    }
    case EgState::Release: {
        const uint8_t baseRr = static_cast<uint8_t>(op.rr * 4 + 2);
        const uint8_t effRate = static_cast<uint8_t>(std::min<int>(63, baseRr + ksr));
        const uint8_t step = egRateStep(effRate, egCounter_);
        if (step > 0) {
            uint16_t next = static_cast<uint16_t>(op.egLevel + step);
            if (next >= 0x3FF) {
                op.egLevel = 0x3FF;
                op.egState = EgState::Off;
            } else {
                op.egLevel = next;
                if (op.egReverb && op.egLevel >= 0x0C0u) {
                    op.egState = EgState::ReverbTail;
                }
            }
        }
        break;
    }
    case EgState::ReverbTail: {
        const uint8_t relRate = static_cast<uint8_t>((op.rr > 0) ? (op.rr * 4 + 2) : 20);
        const uint8_t baseRr = std::min<uint8_t>(relRate, 20);
        const uint8_t effRate = static_cast<uint8_t>(std::min<int>(63, baseRr + ksr));
        const uint8_t step = egRateStep(effRate, egCounter_);
        if (step > 0) {
            uint16_t next = static_cast<uint16_t>(op.egLevel + step);
            if (next >= 0x3FF) {
                op.egLevel = 0x3FF;
                op.egState = EgState::Off;
            } else {
                op.egLevel = next;
            }
        }
        break;
    }
    case EgState::Off:
        op.egLevel = 0x3FF;
        break;
    }
}

void YM3420Fm::stepEnvelopes() {
    ++egCounter_;
    for (auto& v : voices_) {
        const uint8_t kc = computeKeyCode(v.block, v.fnum);
        stepOpEnvelope(v.op[0], kc);
        stepOpEnvelope(v.op[1], kc);
    }
}

uint32_t YM3420Fm::calcPhaseInc(const Voice& v, const Operator& op) const {
    // Base F-number with LFO Pitch Modulation
    int32_t fnumMod = static_cast<int32_t>(v.fnum);
    if (v.pms > 0 && lfoPmd_ > 0) {
        const int64_t pmScale = static_cast<int64_t>(lfoPmVal_) * lfoPmd_ * kPmsDepth[v.pms];
        const int32_t delta = static_cast<int32_t>((static_cast<int64_t>(v.fnum) * pmScale) >> 24);
        fnumMod = std::clamp<int32_t>(fnumMod + delta, 1, 8191);
    }

    // 23-bit phase increment: fnum << block (verified: A4 MIDI 69 -> 4027 << 4 = 64432 -> 440.05 Hz)
    int32_t inc = fnumMod << v.block;

    // Fine Detune DT1 (bit 3 = negative sign, bits 2:0 = magnitude 0..7)
    const uint8_t dtMag = op.dt1 & 0x07;
    if (dtMag > 0) {
        const uint8_t kc = computeKeyCode(v.block, v.fnum);
        // Scale OPM 20-bit detune units to 23-bit phase space (x8)
        int32_t dtDelta = 0;
        if (dtMag <= 3) {
            dtDelta = static_cast<int32_t>(kDetuneBase[dtMag][kc]) << 3;
        } else {
            // Extended detune magnitudes 4..7 (used in electric pianos, bells, vibraphone, strings)
            dtDelta = static_cast<int32_t>(kDetuneBase[3][kc]) * (dtMag - 2) * 8;
        }
        if (op.dt1 & 0x08) inc -= dtDelta;
        else               inc += dtDelta;
        if (inc < 1) inc = 1;
    }

    // Frequency multiplier MUL (0 -> x0.5, 1..15 -> x1..x15) + DT2 (+600 cents = sqrt(2))
    uint32_t outInc = (op.mul == 0) ? static_cast<uint32_t>(inc >> 1) : (static_cast<uint32_t>(inc) * op.mul);
    if (op.dt2) {
        outInc = static_cast<uint32_t>((static_cast<uint64_t>(outInc) * 92682u + 32768u) >> 16);
    }
    return outInc;
}

int16_t YM3420Fm::evalOperator(const Operator& op, uint32_t phase10, uint16_t amsAtten) const {
    const uint32_t p = phase10 & 0x3FFu;
    const bool negHalf = (p & 0x200u) != 0;

    // Half-wave forms (SIN TBL = 2 or 3) output exact 0 on negative half-cycle
    if ((op.wave >= 2) && negHalf) {
        return 0;
    }

    // Quarter-wave index (0..255)
    uint32_t qIdx = p & 0xFFu;
    if (p & 0x100u) {
        qIdx = 255u - qIdx;
    }

    // Log-sine value (4.8 fixed point, 256 = 6.02 dB)
    uint32_t logSin = sLogSinTable[qIdx];
    // Squared Sine / Squared Half Sine (SIN TBL = 1 or 3): double the log-sine attenuation (sin^2 in linear!)
    if (op.wave == 1 || op.wave == 3) {
        logSin <<= 1;
    }

    // Total attenuation in 4.8 fixed-point (egLevel is 10-bit 0..1023 -> << 2 converts to 4.8 where 256 = 6 dB;
    // TL is 7-bit 0..127 -> 0.75 dB/step -> << 5 in 4.8!)
    uint32_t totalAtten = logSin
                        + (static_cast<uint32_t>(op.egLevel) << 2)
                        + (static_cast<uint32_t>(op.tl) << 5)
                        + (static_cast<uint32_t>(amsAtten) << 2);

    // Silence threshold (~78 dB = 13 octaves -> shifted out of 13-bit operator output)
    if (totalAtten >= (13u << 8)) {
        return 0;
    }

    const uint32_t shift = totalAtten >> 8;
    const uint32_t frac  = totalAtten & 0xFFu;
    // Authentic Yamaha OPM/OPN/OPU 13-bit signed operator output: sExpTable (1024..2048) << 1 -> peak ±4096
    // Gives exact 4*pi max FM modulation index (modOut >> 1 = ±2048 in 10-bit phase space)
    int32_t mag = static_cast<int32_t>((static_cast<uint32_t>(sExpTable[frac]) << 1) >> shift);
    return static_cast<int16_t>(negHalf ? -mag : mag);
}

void YM3420Fm::stepSample(float& outL, float& outR) {
    // Hardware timers tick every 2 FM samples (28,645.8333 Hz = 5.5 MHz / 192)
    if ((sampleCount_ & 1u) == 0u) {
        stepTimers();
    }
    ++sampleCount_;

    // Global LFO advances every sample
    stepLfo();

    // Envelope generator advances once every 3 FM samples (19,097.2 Hz, standard OPM/OPN ratio)
    if (++egClockDiv_ >= 3u) {
        egClockDiv_ = 0;
        stepEnvelopes();
    }

    int32_t mix = 0;
    for (int i = 0; i < kNumVoices; ++i) {
        Voice& v = voices_[i];
        Operator& mod = v.op[0];
        Operator& car = v.op[1];

        // Advance phase accumulators (23-bit)
        mod.phase = (mod.phase + calcPhaseInc(v, mod)) & 0x007FFFFFu;
        car.phase = (car.phase + calcPhaseInc(v, car)) & 0x007FFFFFu;

        if (!v.outEnable || (car.egState == EgState::Off && car.egLevel >= 0x3FF)) {
            v.lastOut = 0.0f;
            continue;
        }

        // Compute AM attenuation in 10-bit EG units
        uint16_t amBase = 0;
        if (v.ams > 0 && lfoAmd_ > 0) {
            amBase = static_cast<uint16_t>(((lfoAmVal_ * lfoAmd_) >> 8) >> kAmsShift[v.ams]);
        }

        // Modulator feedback phase offset (10-bit phase space, authentic Yamaha OPM shift: 9 - fb)
        int32_t fbMod = 0;
        if (v.fb > 0) {
            fbMod = (static_cast<int32_t>(mod.fb[0]) + static_cast<int32_t>(mod.fb[1])) >> (9 - v.fb);
        }

        const uint32_t modPhase10 = static_cast<uint32_t>((static_cast<int32_t>(mod.phase >> 13) + fbMod) & 0x3FF);
        const int16_t modOut = evalOperator(mod, modPhase10, mod.ame ? amBase : 0);
        mod.fb[1] = mod.fb[0];
        mod.fb[0] = modOut;

        // Carrier modulated by Modulator output (authentic Yamaha OPM/OPN 4*pi max modulation index)
        const uint32_t carPhase10 = static_cast<uint32_t>((static_cast<int32_t>(car.phase >> 13) + (modOut >> 1)) & 0x3FF);
        const int16_t carOut = evalOperator(car, carPhase10, car.ame ? amBase : 0);

        mix += carOut;
        v.lastOut = static_cast<float>(carOut) / 4096.0f;
    }

    // Scale 12-voice sum into clean studio headroom (matching YM3420 hardware DAC gain:
    // factory voices have Carrier TL = 6..25 plus keyboard velocity offset, so single note ≈ 0.15-0.30,
    // 4-note chord ≈ 0.55-0.80, full 12-voice accomp + melody stays cleanly below clipping)
    const float sample = static_cast<float>(mix) / 3600.0f;
    outL = sample;
    outR = sample;
}

YM3420Fm::VoiceTelemetry YM3420Fm::getVoiceTelemetry(int voice) const {
    VoiceTelemetry t{};
    if (voice < 0 || voice >= kNumVoices) return t;
    const Voice& v = voices_[voice];
    t.keyOn = v.op[1].keyOn;
    t.fnum = v.fnum;
    t.block = v.block;
    t.feedback = v.fb;
    t.modMul = v.op[0].mul;
    t.carMul = v.op[1].mul;
    t.modTl = v.op[0].tl;
    t.carTl = v.op[1].tl;
    t.modWave = v.op[0].wave;
    t.carWave = v.op[1].wave;
    t.modEnvLevel = (v.op[0].egState == EgState::Off) ? 0.0f : std::pow(2.0f, -static_cast<float>(v.op[0].egLevel) / 64.0f);
    t.carEnvLevel = (v.op[1].egState == EgState::Off) ? 0.0f : std::pow(2.0f, -static_cast<float>(v.op[1].egLevel) / 64.0f);
    t.outputLevel = v.lastOut;
    return t;
}

int YM3420Fm::activeVoiceCount() const {
    int count = 0;
    for (const auto& v : voices_) {
        if (v.op[1].egState != EgState::Off && v.op[1].egLevel < 0x3E0) {
            ++count;
        }
    }
    return count;
}

} // namespace pss480
