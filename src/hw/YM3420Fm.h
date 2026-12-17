#pragma once

#include <array>
#include <cstdint>

namespace pss480 {

// Hardware-level Yamaha YM3420 ("OPU") 12-Voice, 2-Operator FM Tone Generator
// and 4-channel programmable hardware timer subsystem ($0200-$02FF).
class YM3420Fm {
public:
    static constexpr double kMasterClockHz = 5'500'000.0;
    static constexpr double kSampleRateHz  = kMasterClockHz / 96.0;   // 57,291.6667 Hz
    static constexpr double kTimerClockHz  = kMasterClockHz / 192.0;  // 28,645.8333 Hz (1 tick / 2 FM samples)
    static constexpr int kNumVoices = 12;
    static constexpr int kNumPairs  = 6;
    static constexpr int kNumTimers = 4;

    YM3420Fm();

    void reset();

    // Bus interface ($0200..$02FF -> reg = addr & 0xFF)
    uint8_t readStatus() const;
    void writeReg(uint8_t reg, uint8_t value);

    // Advance one native FM sample (at 57,291.6667 Hz) and return stereo float sample pair.
    void stepSample(float& outL, float& outR);

    // True when any enabled timer has a pending IRQ flag.
    bool irqActive() const;

    // Telemetry for UI visualizer & tests
    struct VoiceTelemetry {
        bool keyOn = false;
        uint16_t fnum = 0;
        uint8_t block = 0;
        uint8_t feedback = 0;
        uint8_t modMul = 1;
        uint8_t carMul = 1;
        uint8_t modTl = 127;
        uint8_t carTl = 127;
        uint8_t modWave = 0;
        uint8_t carWave = 0;
        float modEnvLevel = 0.0f; // 0..1 linear envelope
        float carEnvLevel = 0.0f; // 0..1 linear envelope
        float outputLevel = 0.0f; // instantaneous normalized voice level
    };
    VoiceTelemetry getVoiceTelemetry(int voice) const;
    int activeVoiceCount() const;
    uint64_t totalRegWrites() const { return totalRegWrites_; }
    uint64_t totalKeyOns() const { return totalKeyOns_; }

private:
    enum class EgState : uint8_t { Off = 0, Attack, Decay1, Decay2, Release, ReverbTail };

    struct Operator {
        // Register fields
        uint8_t dt1 = 0;    // 4-bit signed (bit 3 = sign, bits 2:0 = mag 0..7)
        uint8_t mul = 1;    // 4-bit (0 -> 0.5x, 1..15 -> 1..15x)
        uint8_t tl  = 0x7F; // 7-bit total level (0..127, 0.75 dB/step)
        bool    egReverb = false; // $60/$68 bit 7 (hardware EG pseudo-reverb tail)
        uint8_t ks  = 0;    // 2-bit key rate scaling (0..3)
        uint8_t ar  = 0;    // 6-bit attack rate (0..63)
        bool    ame = false;// AM enable
        bool    dt2 = false;// $A0/$A8 bit 6 (+600 cents coarse detune)
        uint8_t d1r = 0;    // 6-bit decay 1 rate (0..63)
        uint8_t wave = 0;   // 2-bit SIN TBL (0=sine, 1=sq-sine, 2=half-sine, 3=sq-half-sine)
        uint8_t d2r = 0;    // 6-bit decay 2 rate (0..63)
        uint8_t d1l = 0;    // 4-bit sustain level (0..15)
        uint8_t rr  = 0;    // 4-bit release rate (0..15)

        // Live generator state
        uint32_t phase = 0;      // 23-bit phase accumulator
        uint16_t egLevel = 0x3FF;// 10-bit attenuation (0=max, 0x3FF=silence)
        EgState  egState = EgState::Off;
        bool     keyOn = false;
        int16_t  fb[2] = {0, 0}; // Modulator 2-sample feedback history
    };

    struct Voice {
        Operator op[2];      // op[0] = Modulator, op[1] = Carrier
        uint16_t fnum = 0;   // 13-bit F-Number (0..8191)
        uint8_t  block = 0;  // 3-bit octave block (0..7)
        uint8_t  fb = 0;     // 3-bit modulator feedback (0..7)
        bool     outEnable = true;
        uint8_t  pms = 0;    // 3-bit pitch mod sensitivity (0..7)
        uint8_t  ams = 0;    // 2-bit amp mod sensitivity (0..3)
        float    lastOut = 0.0f;
    };

    struct Timer {
        uint8_t  reloadHi = 0;
        uint8_t  reloadLo = 0;
        uint16_t reload = 1;
        uint16_t counter = 1;
        bool     running = false;
        bool     irqEnable = false;
        bool     irqFlag = false;
    };

    std::array<Voice, kNumVoices> voices_{};
    std::array<Timer, kNumTimers> timers_{};

    // Global LFO state ($16 freq, $17 AMD/PMD, $1E wave)
    uint8_t  lfoFreq_ = 0x31;
    uint8_t  lfoAmd_  = 0;
    uint8_t  lfoPmd_  = 0;
    uint8_t  lfoWave_ = 2;
    uint32_t lfoPhase_ = 0;
    uint32_t lfoLfsr_ = 0x1FFFFu;
    int32_t  lfoPmVal_ = 0;   // signed -128..+127
    uint32_t lfoAmVal_ = 0;   // unsigned 0..255

    // Clocks / prescalers
    uint32_t sampleCount_ = 0;
    uint32_t egClockDiv_  = 0;
    uint32_t egCounter_   = 0;

    // Raw register mirror for debugging
    std::array<uint8_t, 256> regs_{};
    uint64_t totalRegWrites_ = 0;
    uint64_t totalKeyOns_ = 0;

    // Yamaha authentic lookup tables
    static uint16_t sLogSinTable[256];
    static uint16_t sExpTable[256];
    static void initTables();

    void stepTimers();
    void stepLfo();
    void stepEnvelopes();
    void stepOpEnvelope(Operator& op, uint8_t keyCode);
    int16_t evalOperator(const Operator& op, uint32_t phase10, uint16_t amsAtten) const;
    uint32_t calcPhaseInc(const Voice& v, const Operator& op) const;
    void setOperatorKeyOn(Operator& op, bool on, uint8_t keyCode);
};

} // namespace pss480
