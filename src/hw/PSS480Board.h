#pragma once

#include "Cpu65C02.h"
#include "YM3419Ryp7.h"
#include "YM3420Fm.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace pss480 {

// Full hardware-level PSS-480 / PSS-580 motherboard emulator:
// - YM3420 ("OPU"): 65C02 CPU + 12-voice 2-op FM + 4 hardware timers + MIDI UART + GPIO
// - YM3419 ("RYP7"): 8-channel PCM Drum Rompler + 128 KB XE402A0 Wave ROM
// - External Gate Array ($1800-$1813): 16-bank ROM switcher, 10x8 Panel Button Matrix,
//   7x 7-Segment LED digits, 40 Panel Status LEDs, Pitch Wheel ADC, Low-Battery detect
// - 256 KB Program ROM (XE418C00) + 8 KB Battery-Backed CMOS SRAM ($2000-$3FFF)
class PSS480Board : public Bus65C02 {
public:
    static constexpr size_t kPgmRomSize  = 262144; // 256 KB (uPD23C2001C, XE418C00)
    static constexpr size_t kWaveRomSize = 131072; // 128 KB (uPD23C1000C, XE402A0)
    static constexpr size_t kSramSize    = 8192;   // 8 KB external battery-backed SRAM ($2000-$3FFF)
    static constexpr size_t kLiveEditSize = kSramSize + 512 + 12 + 3;
    static constexpr int    kCpuCyclesPerFmSample = 24; // 1.375 MHz CPU / 57,291.6667 Hz FM (XTAL/4 vs XTAL/96)

    PSS480Board();
    void syncFastMemory() noexcept;

    // Load Program ROM (256 KB) and optional/standard Wave ROM (128 KB)
    bool loadProgramRom(const uint8_t* data, size_t size);
    bool loadWaveRom(const uint8_t* data, size_t size);
    bool hasProgramRom() const { return pgmRomLoaded_; }
    bool hasWaveRom() const { return ryp7_.hasWaveRom(); }

    // Hardware power-on reset (optionally preserving battery-backed CMOS SRAM)
    void reset(bool preserveSram = true);
    void factoryResetSram();

    // Advance hardware by exact native FM samples (57,291.6667 Hz)
    void stepNativeSample(float& outL, float& outR);
    void stepNativeSampleSplit(float& outL, float& outR,
                               float& fmLOut, float& fmROut,
                               float& drLOut, float& drROut);

    // Render stereo audio at any host sample rate via 4-point cubic Hermite resampling
    void renderAudio(float* outL, float* outR, int numFrames, double hostSampleRate);
    void renderAudioMulti(float* mainL, float* mainR,
                          float* fmOutL, float* fmOutR,
                          float* drumOutL, float* drumOutR,
                          int numFrames, double hostSampleRate);

    // MIDI UART interface (31,250 baud or Turbo mode)
    void setTurboMidi(bool turbo) { turboMidi_ = turbo; }
    bool turboMidi() const { return turboMidi_; }
    void sendMidiBytes(const uint8_t* data, size_t len);
    void sendMidiByte(uint8_t byte);
    bool popMidiTxByte(uint8_t& outByte);
    bool hasPendingMidiRx() const noexcept { return midiRxHead_ != midiRxTail_ || uartRxReady_; }
    bool hasAnySwitchDown() const noexcept;

    // Keyboard Matrix (49/61 keys: MIDI 36..96 -> row=(96-note)/6, col=(96-note)%6)
    void setKeyDown(int midiNote, bool down);
    void setKeyMatrixRaw(int row, int col, bool down);
    void releaseAllKeys();
    bool isKeyDown(int midiNote) const;

    // Front Panel Button Matrix (10 rows x 8 cols via $1801/$1802 -> $0318)
    void setButtonRaw(int row, int col, bool down);
    bool isButtonDown(int row, int col) const;
    void releaseAllButtons();

    // Pitch Bend Wheel ADC ($1810, 0..127, center = 64)
    void setPitchWheel(uint8_t value7Bit);
    uint8_t pitchWheel() const { return pitchWheel_; }

    // User-tunable analog mix controls (post-DAC)
    void setMasterGain(float gain) { masterGain_ = gain; masterRamp_.moveTo(gain); }
    void setFmMix(float gain) { fmMix_ = gain; fmRamp_.moveTo(gain); }
    void setDrumMix(float gain) { drumMix_ = gain; drumRamp_.moveTo(gain); }
    void snapGainsToTargets() noexcept {
        masterRamp_.jumpTo(masterGain_);
        fmRamp_.jumpTo(fmMix_);
        drumRamp_.jumpTo(drumMix_);
    }
    void setAnalogFilterEnabled(bool on) { analogFilterEnabled_ = on; }
    float masterGain() const { return masterGain_; }
    float fmMix() const { return fmMix_; }
    float drumMix() const { return drumMix_; }
    bool analogFilterEnabled() const { return analogFilterEnabled_; }

    // Hardware display & LED inspection ($1803..$180E)
    // Indices 0..6 = seven 7-segment LED digits (bits 0..6 = a..g, bit 7 = dp)
    // Indices 7..11 = five 8-bit LED status banks
    uint8_t displayLatch(int index) const {
        return (index >= 0 && index < 12) ? displayLatches_[index] : 0;
    }
    const std::array<uint8_t, 12>& displayLatches() const { return displayLatches_; }
    bool stereoSymphonicEnabled() const { return (port31B_ & 0x01) != 0; }
    void setStereoSymphonicEnabled(bool on) noexcept {
        port31B_ = static_cast<uint8_t>(on ? (port31B_ | 0x01u) : (port31B_ & ~0x01u));
    }

    // Direct SRAM inspection (firmware RAM state, user voices, song memory)
    const std::array<uint8_t, kSramSize>& sram() const { return sram_; }
    std::array<uint8_t, kSramSize>& sramMutable() { return sram_; }
    uint8_t peekSram(uint16_t addr) const {
        if (addr >= 0x2000 && addr < 0x4000) return sram_[addr - 0x2000];
        if (addr < 0x0200) return internalRam_[addr];
        return 0;
    }

    // Decoded hardware state helpers (read directly from live firmware SRAM / display latches)
    int currentVoiceNumber() const;   // 0..99, or 100..104 for User Voice 1..5
    int currentRhythmNumber() const;  // 0..99
    int currentTempoBpm() const;      // ~40..240 BPM
    int currentSynthParam() const;    // 0..8 when editing synth
    bool isRhythmPlaying() const;

    // Live oscilloscope ring buffer (last 256 mono mixed samples)
    void copyScopeBuffer(float* dst, int count) const;

    // Subsystems & Diagnostics
    const Cpu65C02& cpu() const { return cpu_; }
    Cpu65C02& cpuMutable() { return cpu_; }
    const YM3420Fm& fm() const { return fm_; }
    const YM3419Ryp7& ryp7() const { return ryp7_; }
    uint8_t romBank() const { return romBank_; }
    uint64_t nativeSampleCount() const { return nativeSampleCount_; }

    // Bus65C02 implementation
    uint8_t read(uint16_t addr) override;
    void write(uint16_t addr, uint8_t value) override;

    // Serialize/deserialize battery-backed SRAM & live edit-buffer snapshot (for DAW preset persistence)
    std::vector<uint8_t> saveSramState() const;
    bool loadSramState(const uint8_t* data, size_t size);
    std::vector<uint8_t> saveLiveEditState() const;
    void copyLiveEditState(uint8_t* dst) const noexcept;
    bool loadLiveEditState(const uint8_t* data, size_t size);

    // Unmapped I/O tracking (for hardware verification & bug hunt)
    struct IoStats {
        uint64_t unmappedReads = 0;
        uint64_t unmappedWrites = 0;
        uint16_t lastUnmappedReadAddr = 0;
        uint16_t lastUnmappedWriteAddr = 0;
    };
    const IoStats& ioStats() const { return ioStats_; }
    void clearIoStats() { ioStats_ = IoStats{}; }

private:
    Cpu65C02   cpu_;
    YM3420Fm   fm_;
    YM3419Ryp7 ryp7_;

    std::vector<uint8_t> pgmRom_;
    bool pgmRomLoaded_ = false;
    std::array<uint8_t, 512>       internalRam_{};
    std::array<uint8_t, kSramSize> sram_{};

    // Bank switcher & Gate array ($1800-$1813)
    uint8_t romBank_ = 2;
    uint8_t btnScanLo_ = 0x00; // $1801 (rows 0..7 active HIGH)
    uint8_t btnScanHi_ = 0x00; // $1802 (rows 8..9 active HIGH)
    std::array<uint8_t, 12> displayLatches_{}; // $1803..$180E
    uint8_t pitchWheel_ = 0x40; // $1810 (center = 64)
    uint8_t gateCfg12_ = 0;
    uint8_t gateCfg13_ = 0;

    // YM3420 Internal Ports ($0300-$031B)
    uint8_t sysCtrl_ = 0;
    uint8_t portDir_[4] = {};
    uint8_t keyScanLo_ = 0xFF; // $0319 (rows 0..7 active LOW)
    uint8_t keyScanHi_ = 0xFF; // $031A (rows 8..10 active LOW)
    uint8_t port31B_   = 0x00; // $031B (misc / chorus / mute)

    // Physical switch matrices (bit=1 means pressed)
    std::array<uint8_t, 11> keyMatrix_{};
    std::array<uint8_t, 10> buttonMatrix_{};

    // MIDI UART ($0320 RX data, $0321 status, $0327 ctrl, $0328 TX data) — zero-alloc fixed ring buffers
    static constexpr size_t kMidiRingCap = 32768;
    std::array<uint8_t, kMidiRingCap> midiRxRing_{};
    size_t  midiRxHead_ = 0;
    size_t  midiRxTail_ = 0;
    uint8_t uartRxByte_ = 0;
    bool    uartRxReady_ = false;
    int     uartRxCooldown_ = 0;        // 31,250 baud pacing (~18 FM samples/byte)
    bool    turboMidi_ = false;

    std::array<uint8_t, kMidiRingCap> midiTxRing_{};
    size_t  midiTxHead_ = 0;
    size_t  midiTxTail_ = 0;
    uint8_t uartCtrl_ = 0x1A;           // bit 2 (0x04) = TX IRQ enable
    bool    uartTxEmpty_ = true;
    int     uartTxCooldown_ = 0;

    // Resampler (4-point cubic Hermite from 57,291.6667 Hz -> hostSampleRate)
    double resampleFrac_ = 0.0;
    float  histL_[4] = {};
    float  histR_[4] = {};
    float  histFmL_[4] = {};
    float  histFmR_[4] = {};
    float  histDrL_[4] = {};
    float  histDrR_[4] = {};

    // Post-DAC analog stage (DC blocker + 4th-order Butterworth reconstruction LPF + Stereo Symphonic BBD chorus)
    struct BiquadCoeffs {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    };
    struct BiquadState {
        float z1L = 0.0f, z2L = 0.0f, z1R = 0.0f, z2R = 0.0f;
        void reset() { z1L = z2L = z1R = z2R = 0.0f; }
    };
    struct PostDacState {
        float dcPrevInL = 0.0f, dcPrevOutL = 0.0f;
        float dcPrevInR = 0.0f, dcPrevOutR = 0.0f;
        BiquadState recon1{};
        BiquadState recon2{};
        void reset() {
            dcPrevInL = dcPrevOutL = dcPrevInR = dcPrevOutR = 0.0f;
            recon1.reset();
            recon2.reset();
        }
        void flushDenormals();
    };
    double reconHostRate_ = 0.0;
    BiquadCoeffs recon1Coeffs_{};
    BiquadCoeffs recon2Coeffs_{};
    PostDacState mainFilter_{};
    PostDacState fmFilter_{};
    PostDacState drFilter_{};
    static constexpr int kChorusBufSize = 2048;
    std::array<float, kChorusBufSize> chorusBuf_{};
    int   chorusWritePos_ = 0;
    float chorusLfoPhase_ = 0.0f;
    float chorusWetMix_   = 0.0f;
    // Moves a gain to a new target over 5 ms (286 samples at the YM3420 rate).
    struct GainRamp {
        float cur = 0.0f;
        float target = 0.0f;
        float step = 0.0f;
        int left = 0;
        void jumpTo(float want) { cur = target = want; left = 0; }
        void moveTo(float want) {
            if (want == target)
                return;
            target = want;
            step = (target - cur) / 286.0f;
            left = 286;
        }
        float next() {
            if (left > 0)
                cur = (--left > 0) ? (cur + step) : target;
            return cur;
        }
    };
    float masterGain_ = 0.90f;
    float fmMix_      = 1.00f;
    float drumMix_    = 1.00f;
    GainRamp masterRamp_, fmRamp_, drumRamp_;
    bool  analogFilterEnabled_ = true;

    // Live oscilloscope ring buffer
    static constexpr int kScopeSize = 512;
    std::array<float, kScopeSize> scopeBuf_{};
    int scopeWritePos_ = 0;

    uint64_t nativeSampleCount_ = 0;
    int cpuCycleDebt_ = 0;
    IoStats ioStats_{};

    void updateIrqLine();
    void stepUart();
    uint8_t readMatrixPort() const;
    void pushNativeSample(float& outL, float& outR);
    void updateReconFilter(double hostSampleRate);
    void applyPostDacBus(PostDacState& state, float inL, float inR, float& outL, float& outR) const;
};

} // namespace pss480
