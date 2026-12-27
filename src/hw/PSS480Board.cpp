#include <cstddef>
#include "PSS480Board.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace pss480 {

namespace {

inline float hermite4(float y0, float y1, float y2, float y3, float t) {
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

} // namespace

PSS480Board::PSS480Board() {
    pgmRom_.assign(kPgmRomSize, 0xFF);
    sram_.fill(0);
    reset(false);
}

void PSS480Board::syncFastMemory() noexcept {
    if (pgmRom_.size() < kPgmRomSize) {
        cpu_.setFastMemory(internalRam_.data(), sram_.data(), nullptr, nullptr);
        return;
    }
    const uint8_t* romBase = pgmRom_.data();
    const size_t bankOff = static_cast<size_t>(romBank_ & 0x0Fu) << 14;
    cpu_.setFastMemory(internalRam_.data(), sram_.data(), romBase + bankOff, romBase);
}

bool PSS480Board::loadProgramRom(const uint8_t* data, size_t size) {
    if (!data || size != kPgmRomSize) return false;
    // Basic sanity check: valid 65C02 vectors at 0x7FFA..0x7FFF (RESET in $C000..$FFFF)
    const uint16_t resetVec = static_cast<uint16_t>(data[0x7FFC] | (uint16_t(data[0x7FFD]) << 8));
    if (resetVec < 0x8000 || resetVec == 0xFFFF) return false;
    pgmRom_.assign(data, data + size);
    pgmRomLoaded_ = true;
    syncFastMemory();
    return true;
}

bool PSS480Board::loadWaveRom(const uint8_t* data, size_t size) {
    return ryp7_.loadWaveRom(data, size);
}

void PSS480Board::factoryResetSram() {
    sram_.fill(0);
}

void PSS480Board::reset(bool preserveSram) {
    internalRam_.fill(0);
    if (!preserveSram) {
        sram_.fill(0);
    }

    fm_.reset();
    ryp7_.reset();

    romBank_ = 2;
    btnScanLo_ = 0x00;
    btnScanHi_ = 0x00;
    displayLatches_.fill(0);
    pitchWheel_ = 0x40;
    gateCfg12_ = 0;
    gateCfg13_ = 0;

    sysCtrl_ = 0;
    std::memset(portDir_, 0, sizeof(portDir_));
    keyScanLo_ = 0xFF;
    keyScanHi_ = 0xFF;
    port31B_ = 0;

    keyMatrix_.fill(0);
    buttonMatrix_.fill(0);

    midiRxHead_ = 0;
    midiRxTail_ = 0;
    uartRxByte_ = 0;
    uartRxReady_ = false;
    uartRxCooldown_ = 0;
    midiTxHead_ = 0;
    midiTxTail_ = 0;
    uartCtrl_ = 0x1A;
    uartTxEmpty_ = true;
    uartTxCooldown_ = 0;

    resampleFrac_ = 0.0;
    std::memset(histL_, 0, sizeof(histL_));
    std::memset(histR_, 0, sizeof(histR_));
    std::memset(histFmL_, 0, sizeof(histFmL_));
    std::memset(histFmR_, 0, sizeof(histFmR_));
    std::memset(histDrL_, 0, sizeof(histDrL_));
    std::memset(histDrR_, 0, sizeof(histDrR_));
    mainFilter_.reset();
    fmFilter_.reset();
    drFilter_.reset();
    updateReconFilter(reconHostRate_ > 1000.0 ? reconHostRate_ : 48000.0);
    chorusBuf_.fill(0.0f);
    chorusWritePos_ = 0;
    chorusLfoPhase_ = 0.0f;
    chorusWetMix_ = 0.0f;
    masterRamp_.jumpTo(masterGain_);
    fmRamp_.jumpTo(fmMix_);
    drumRamp_.jumpTo(drumMix_);
    scopeBuf_.fill(0.0f);
    scopeWritePos_ = 0;

    nativeSampleCount_ = 0;
    cpuCycleDebt_ = 0;
    ioStats_ = IoStats{};
    syncFastMemory();

    if (pgmRomLoaded_) {
        cpu_.reset(*this);
    }
}

void PSS480Board::updateIrqLine() {
    const bool uartRxIrq = uartRxReady_;
    const bool uartTxIrq = uartTxEmpty_ && ((uartCtrl_ & 0x04) != 0);
    const bool timerIrq  = fm_.irqActive();
    cpu_.setIrqLine(uartRxIrq || uartTxIrq || timerIrq);
}

void PSS480Board::stepUart() {
    // 31,250 baud = 3,125 bytes/sec -> ~18.33 FM samples per byte at 57,291.67 Hz (or 1 in Turbo mode)
    const int samplesPerMidiByte = turboMidi_ ? 1 : 18;

    if (uartRxCooldown_ > 0) {
        --uartRxCooldown_;
    }
    if (!uartRxReady_ && uartRxCooldown_ == 0 && midiRxHead_ != midiRxTail_) {
        uartRxByte_ = midiRxRing_[midiRxTail_];
        midiRxTail_ = (midiRxTail_ + 1) & (kMidiRingCap - 1);
        uartRxReady_ = true;
        uartRxCooldown_ = samplesPerMidiByte;
    }

    if (!uartTxEmpty_) {
        if (uartTxCooldown_ > 0) {
            --uartTxCooldown_;
        }
        if (uartTxCooldown_ == 0) {
            uartTxEmpty_ = true;
        }
    }
}

uint8_t PSS480Board::readMatrixPort() const {
    uint8_t pressed = 0;

    // Active-LOW keyboard scan lines ($0319 = rows 0..7, $031A = rows 8..10)
    const uint16_t keyRowsActive = static_cast<uint16_t>(
        (static_cast<uint8_t>(~keyScanLo_)) |
        ((static_cast<uint16_t>(static_cast<uint8_t>(~keyScanHi_)) & 0x07u) << 8));
    if (keyRowsActive != 0) {
        for (int r = 0; r < 11; ++r) {
            if (keyRowsActive & (1u << r)) {
                pressed |= keyMatrix_[r];
            }
        }
    }

    // Active-HIGH front-panel button scan lines ($1801 = rows 0..7, $1802 = rows 8..9)
    const uint16_t btnRowsActive = static_cast<uint16_t>(
        btnScanLo_ | ((static_cast<uint16_t>(btnScanHi_) & 0x03u) << 8));
    if (btnRowsActive != 0) {
        for (int r = 0; r < 10; ++r) {
            if (btnRowsActive & (1u << r)) {
                pressed |= buttonMatrix_[r];
            }
        }
    }

    // Port $0318 is active-LOW (0xFF = no switch closed)
    return static_cast<uint8_t>(~pressed);
}

uint8_t PSS480Board::read(uint16_t addr) {
    // Fixed 32 KB ROM ($8000..$FFFF -> pgmRom[0x00000..0x07FFF])
    if (addr >= 0x8000) {
        return pgmRom_[addr - 0x8000];
    }
    // Banked 16 KB ROM ($4000..$7FFF -> pgmRom[romBank * 0x4000 ..])
    if (addr >= 0x4000) {
        const size_t off = (static_cast<size_t>(romBank_ & 0x0Fu) << 14) + (addr - 0x4000);
        return (off < pgmRom_.size()) ? pgmRom_[off] : 0xFF;
    }
    // External 8 KB CMOS SRAM ($2000..$3FFF)
    if (addr >= 0x2000) {
        return sram_[addr - 0x2000];
    }
    // Internal Zero-Page + Stack RAM ($0000..$01FF)
    if (addr < 0x0200) {
        return internalRam_[addr];
    }
    // YM3420 FM & Timer Status ($0200..$02FF)
    if (addr < 0x0300) {
        return fm_.readStatus();
    }
    // YM3420 Internal Peripherals ($0300..$03FF)
    if (addr < 0x0400) {
        switch (addr) {
        case 0x0300: return sysCtrl_;
        case 0x0310: return portDir_[0];
        case 0x0311: return portDir_[1];
        case 0x0312: return portDir_[2];
        case 0x0313: return portDir_[3];
        case 0x0318: return readMatrixPort();
        case 0x0319: return keyScanLo_;
        case 0x031A: return keyScanHi_;
        case 0x031B: return port31B_;
        case 0x0320: { // MIDI UART RX Data
            const uint8_t b = uartRxByte_;
            uartRxReady_ = false;
            updateIrqLine();
            return b;
        }
        case 0x0321: { // MIDI UART Status: bit7=RXR, bit6=ERR, bit5=TXE (when TX enabled)
            uint8_t st = 0;
            if (uartRxReady_) st |= 0x80;
            if (uartTxEmpty_ && ((uartCtrl_ & 0x04) != 0)) st |= 0x20;
            return st;
        }
        default:
            ++ioStats_.unmappedReads;
            ioStats_.lastUnmappedReadAddr = addr;
            return 0xFF;
        }
    }
    // External Gate Array ($1800..$181F)
    if (addr >= 0x1800 && addr < 0x1820) {
        switch (addr) {
        case 0x1810: return pitchWheel_ & 0x7F; // Pitch Bend Wheel ADC (PSS-580)
        case 0x1811: return 0x00;               // Battery OK (0 = healthy power, non-zero = low battery)
        default:
            if (addr >= 0x1803 && addr <= 0x180E) {
                return displayLatches_[addr - 0x1803];
            }
            ++ioStats_.unmappedReads;
            ioStats_.lastUnmappedReadAddr = addr;
            return 0x00;
        }
    }

    ++ioStats_.unmappedReads;
    ioStats_.lastUnmappedReadAddr = addr;
    return 0xFF;
}

void PSS480Board::write(uint16_t addr, uint8_t value) {
    // Internal Zero-Page + Stack RAM ($0000..$01FF)
    if (addr < 0x0200) {
        internalRam_[addr] = value;
        return;
    }
    // External 8 KB CMOS SRAM ($2000..$3FFF)
    if (addr >= 0x2000 && addr < 0x4000) {
        sram_[addr - 0x2000] = value;
        return;
    }
    // YM3420 FM & Timers ($0200..$02FF)
    if (addr >= 0x0200 && addr < 0x0300) {
        fm_.writeReg(static_cast<uint8_t>(addr & 0xFF), value);
        updateIrqLine();
        return;
    }
    // YM3420 Internal Peripherals ($0300..$03FF)
    if (addr >= 0x0300 && addr < 0x0400) {
        switch (addr) {
        case 0x0300: sysCtrl_ = value; return;
        case 0x0310: portDir_[0] = value; return;
        case 0x0311: portDir_[1] = value; return;
        case 0x0312: portDir_[2] = value; return;
        case 0x0313: portDir_[3] = value; return;
        case 0x0319: keyScanLo_ = value; return;
        case 0x031A: keyScanHi_ = value; return;
        case 0x031B: port31B_ = value; return;
        case 0x0327: // MIDI UART Control
            uartCtrl_ = value;
            updateIrqLine();
            return;
        case 0x0328: { // MIDI UART TX Data
            const size_t nextHead = (midiTxHead_ + 1) & (kMidiRingCap - 1);
            if (nextHead != midiTxTail_) {
                midiTxRing_[midiTxHead_] = value;
                midiTxHead_ = nextHead;
            }
            uartTxEmpty_ = false;
            uartTxCooldown_ = turboMidi_ ? 1 : 18;
            updateIrqLine();
            return;
        }
        default:
            ++ioStats_.unmappedWrites;
            ioStats_.lastUnmappedWriteAddr = addr;
            return;
        }
    }
    // YM3419 RYP7 PCM Drum Rompler ($1000..$1002)
    if (addr >= 0x1000 && addr < 0x1004) {
        ryp7_.writeReg(static_cast<uint8_t>(addr & 0x03), value);
        return;
    }
    // External Gate Array ($1800..$181F)
    if (addr >= 0x1800 && addr < 0x1820) {
        if (addr == 0x1800) {
            romBank_ = value & 0x0F;
            syncFastMemory();
            return;
        }
        if (addr == 0x1801) { btnScanLo_ = value; return; }
        if (addr == 0x1802) { btnScanHi_ = value; return; }
        if (addr >= 0x1803 && addr <= 0x180E) {
            displayLatches_[addr - 0x1803] = value;
            return;
        }
        if (addr == 0x1812) { gateCfg12_ = value; return; }
        if (addr == 0x1813) { gateCfg13_ = value; return; }
    }

    if (addr < 0x4000) {
        ++ioStats_.unmappedWrites;
        ioStats_.lastUnmappedWriteAddr = addr;
    }
}

void PSS480Board::stepNativeSample(float& outL, float& outR) {
    float fmL = 0.0f, fmR = 0.0f, drL = 0.0f, drR = 0.0f;
    stepNativeSampleSplit(outL, outR, fmL, fmR, drL, drR);
}

void PSS480Board::stepNativeSampleSplit(float& outL, float& outR,
                                        float& fmLOut, float& fmROut,
                                        float& drLOut, float& drROut) {
    if (!pgmRomLoaded_) {
        outL = outR = fmLOut = fmROut = drLOut = drROut = 0.0f;
        return;
    }

    // 1. Run 65C02 CPU for 1 FM-sample slice (24 cycles @ 1.375 MHz)
    cpuCycleDebt_ += kCpuCyclesPerFmSample;
    while (cpuCycleDebt_ > 0) {
        updateIrqLine();
        cpuCycleDebt_ -= cpu_.step(*this);
    }

    // 2. Advance MIDI UART pacing
    stepUart();

    // 3. Step YM3420 FM (+ 4 hardware timers) and YM3419 RYP7 PCM drum engine
    float fmL = 0.0f, fmR = 0.0f;
    float drL = 0.0f, drR = 0.0f;
    fm_.stepSample(fmL, fmR);
    ryp7_.stepSample(YM3420Fm::kSampleRateHz, drL, drR);

    updateIrqLine();
    ++nativeSampleCount_;

    // 4. Analog mixer + hardware Stereo Symphonic chorus ($031B bit 0) + post-DAC DC block & LPF
    float fmStereoL = fmL;
    float fmStereoR = fmR;

    // Hardware Stereo Symphonic analog BBD chorus (driven directly by YM3420 GPIO $031B bit 0)
    const float targetWet = (port31B_ & 0x01) ? 0.55f : 0.0f;
    chorusWetMix_ += 0.002f * (targetWet - chorusWetMix_);
    const float fmMono = 0.5f * (fmL + fmR);
    chorusBuf_[chorusWritePos_] = fmMono;
    if (chorusWetMix_ > 0.0005f) {
        constexpr float kTwoPi = 6.28318530718f;
        chorusLfoPhase_ += kTwoPi * 0.78f / static_cast<float>(YM3420Fm::kSampleRateHz);
        if (chorusLfoPhase_ >= kTwoPi) chorusLfoPhase_ -= kTwoPi;

        const float lfoL = std::sin(chorusLfoPhase_);
        const float lfoR = -lfoL;
        auto readDelay = [&](float delaySamples) -> float {
            const float d = std::clamp(delaySamples, 2.0f, static_cast<float>(kChorusBufSize - 4));
            float readPos = static_cast<float>(chorusWritePos_) - d;
            while (readPos < 0.0f) readPos += static_cast<float>(kChorusBufSize);
            const int ip = static_cast<int>(readPos);
            const float f = readPos - static_cast<float>(ip);
            constexpr int kMask = kChorusBufSize - 1;
            const float y0 = chorusBuf_[(ip - 1) & kMask];
            const float y1 = chorusBuf_[ip & kMask];
            const float y2 = chorusBuf_[(ip + 1) & kMask];
            const float y3 = chorusBuf_[(ip + 2) & kMask];
            const float c1 = 0.5f * (y2 - y0);
            const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * f + c2) * f + c1) * f + y1;
        };
        const float wetL = readDelay(360.0f + 135.0f * lfoL);
        const float wetR = readDelay(410.0f + 135.0f * lfoR);
        fmStereoL = fmL + chorusWetMix_ * wetL;
        fmStereoR = fmR + chorusWetMix_ * wetR;
    }
    chorusWritePos_ = (chorusWritePos_ + 1) & (kChorusBufSize - 1);

    const float master = masterRamp_.next();
    const float fmGain = fmRamp_.next() * master;
    const float drumGain = drumRamp_.next() * master;
    const float rawFmL = fmStereoL * fmGain;
    const float rawFmR = fmStereoR * fmGain;
    const float rawDrL = drL * drumGain;
    const float rawDrR = drR * drumGain;

    applyPostDacBus(mainFilter_, rawFmL + rawDrL, rawFmR + rawDrR, outL, outR);
    applyPostDacBus(fmFilter_, rawFmL, rawFmR, fmLOut, fmROut);
    applyPostDacBus(drFilter_, rawDrL, rawDrR, drLOut, drROut);

    // C^1-continuous soft-clip knee at +-0.95 (0.05 * 20.0 = 1.0 slope match)
    auto softClip = [](float x) -> float {
        if (x > 0.95f)  return 0.95f + 0.05f * std::tanh((x - 0.95f) * 20.0f);
        if (x < -0.95f) return -0.95f + 0.05f * std::tanh((x + 0.95f) * 20.0f);
        return x;
    };
    outL = softClip(outL);
    outR = softClip(outR);
    fmLOut = softClip(fmLOut);
    fmROut = softClip(fmROut);
    drLOut = softClip(drLOut);
    drROut = softClip(drROut);

    if ((nativeSampleCount_ & 1u) == 0u) {
        scopeBuf_[scopeWritePos_] = 0.5f * (outL + outR);
        scopeWritePos_ = (scopeWritePos_ + 1) & (kScopeSize - 1);
    }
}

void PSS480Board::pushNativeSample(float& outL, float& outR) {
    float sL = 0.0f, sR = 0.0f, fmL = 0.0f, fmR = 0.0f, drL = 0.0f, drR = 0.0f;
    stepNativeSampleSplit(sL, sR, fmL, fmR, drL, drR);
    histL_[0] = histL_[1]; histL_[1] = histL_[2]; histL_[2] = histL_[3]; histL_[3] = sL;
    histR_[0] = histR_[1]; histR_[1] = histR_[2]; histR_[2] = histR_[3]; histR_[3] = sR;
    histFmL_[0] = histFmL_[1]; histFmL_[1] = histFmL_[2]; histFmL_[2] = histFmL_[3]; histFmL_[3] = fmL;
    histFmR_[0] = histFmR_[1]; histFmR_[1] = histFmR_[2]; histFmR_[2] = histFmR_[3]; histFmR_[3] = fmR;
    histDrL_[0] = histDrL_[1]; histDrL_[1] = histDrL_[2]; histDrL_[2] = histDrL_[3]; histDrL_[3] = drL;
    histDrR_[0] = histDrR_[1]; histDrR_[1] = histDrR_[2]; histDrR_[2] = histDrR_[3]; histDrR_[3] = drR;
    outL = sL;
    outR = sR;
}

void PSS480Board::renderAudio(float* outL, float* outR, int numFrames, double hostSampleRate) {
    renderAudioMulti(outL, outR, nullptr, nullptr, nullptr, nullptr, numFrames, hostSampleRate);
}

void PSS480Board::updateReconFilter(double hostSampleRate) {
    const double clampedSr = std::clamp(hostSampleRate, 8000.0, 384000.0);
    if (reconHostRate_ == clampedSr) return;
    reconHostRate_ = clampedSr;
    const double fc = std::clamp(std::min(19500.0, 0.43 * clampedSr), 3000.0, YM3420Fm::kSampleRateHz * 0.44);
    const double w0 = 2.0 * 3.14159265358979323846 * fc / YM3420Fm::kSampleRateHz;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    auto design = [&](BiquadCoeffs& bq, double q) {
        const double alpha = sw / (2.0 * q);
        const double invA0 = 1.0 / (1.0 + alpha);
        bq.b0 = static_cast<float>(((1.0 - cw) * 0.5) * invA0);
        bq.b1 = static_cast<float>((1.0 - cw) * invA0);
        bq.b2 = bq.b0;
        bq.a1 = static_cast<float>((-2.0 * cw) * invA0);
        bq.a2 = static_cast<float>((1.0 - alpha) * invA0);
    };
    design(recon1Coeffs_, 0.541196100146197);
    design(recon2Coeffs_, 1.3065629648763766);
}

void PSS480Board::PostDacState::flushDenormals() {
    auto flushDn = [](float& v) { if (std::fabs(v) < 1.0e-24f) v = 0.0f; };
    flushDn(dcPrevOutL); flushDn(dcPrevOutR);
    flushDn(recon1.z1L); flushDn(recon1.z2L); flushDn(recon1.z1R); flushDn(recon1.z2R);
    flushDn(recon2.z1L); flushDn(recon2.z2L); flushDn(recon2.z1R); flushDn(recon2.z2R);
}

void PSS480Board::applyPostDacBus(PostDacState& st, float inL, float inR, float& outL, float& outR) const {
    constexpr float kDcR = 0.9993f;
    const float hpL = inL - st.dcPrevInL + kDcR * st.dcPrevOutL;
    st.dcPrevInL = inL;
    st.dcPrevOutL = hpL;
    const float hpR = inR - st.dcPrevInR + kDcR * st.dcPrevOutR;
    st.dcPrevInR = inR;
    st.dcPrevOutR = hpR;

    if (!analogFilterEnabled_) {
        outL = hpL;
        outR = hpR;
        return;
    }

    auto stepBq = [](const BiquadCoeffs& c, BiquadState& s, float xL, float xR, float& oL, float& oR) {
        oL = c.b0 * xL + s.z1L;
        s.z1L = c.b1 * xL - c.a1 * oL + s.z2L;
        s.z2L = c.b2 * xL - c.a2 * oL;
        oR = c.b0 * xR + s.z1R;
        s.z1R = c.b1 * xR - c.a1 * oR + s.z2R;
        s.z2R = c.b2 * xR - c.a2 * oR;
    };
    float mL = 0.0f, mR = 0.0f;
    stepBq(recon1Coeffs_, st.recon1, hpL, hpR, mL, mR);
    stepBq(recon2Coeffs_, st.recon2, mL, mR, outL, outR);
}

void PSS480Board::renderAudioMulti(float* mainL, float* mainR,
                                   float* fmOutL, float* fmOutR,
                                   float* drumOutL, float* drumOutR,
                                   int numFrames, double hostSampleRate) {
    if (!pgmRomLoaded_ || numFrames <= 0 || hostSampleRate <= 1000.0) {
        const size_t bytes = sizeof(float) * static_cast<size_t>(std::max(0, numFrames));
        if (mainL) std::memset(mainL, 0, bytes);
        if (mainR) std::memset(mainR, 0, bytes);
        if (fmOutL) std::memset(fmOutL, 0, bytes);
        if (fmOutR) std::memset(fmOutR, 0, bytes);
        if (drumOutL) std::memset(drumOutL, 0, bytes);
        if (drumOutR) std::memset(drumOutR, 0, bytes);
        return;
    }

    updateReconFilter(hostSampleRate);
    const double step = YM3420Fm::kSampleRateHz / hostSampleRate;
    for (int i = 0; i < numFrames; ++i) {
        resampleFrac_ += step;
        while (resampleFrac_ >= 1.0) {
            float dummyL = 0.0f, dummyR = 0.0f;
            pushNativeSample(dummyL, dummyR);
            resampleFrac_ -= 1.0;
        }
        const float t = static_cast<float>(resampleFrac_);
        if (mainL) mainL[i] = hermite4(histL_[0], histL_[1], histL_[2], histL_[3], t);
        if (mainR) mainR[i] = hermite4(histR_[0], histR_[1], histR_[2], histR_[3], t);
        if (fmOutL) fmOutL[i] = hermite4(histFmL_[0], histFmL_[1], histFmL_[2], histFmL_[3], t);
        if (fmOutR) fmOutR[i] = hermite4(histFmR_[0], histFmR_[1], histFmR_[2], histFmR_[3], t);
        if (drumOutL) drumOutL[i] = hermite4(histDrL_[0], histDrL_[1], histDrL_[2], histDrL_[3], t);
        if (drumOutR) drumOutR[i] = hermite4(histDrR_[0], histDrR_[1], histDrR_[2], histDrR_[3], t);
    }
    mainFilter_.flushDenormals();
    fmFilter_.flushDenormals();
    drFilter_.flushDenormals();
}

void PSS480Board::sendMidiByte(uint8_t byte) {
    const size_t nextHead = (midiRxHead_ + 1) & (kMidiRingCap - 1);
    if (nextHead != midiRxTail_) {
        midiRxRing_[midiRxHead_] = byte;
        midiRxHead_ = nextHead;
    }
}

void PSS480Board::sendMidiBytes(const uint8_t* data, size_t len) {
    if (!data) return;
    for (size_t i = 0; i < len; ++i) {
        sendMidiByte(data[i]);
    }
}

bool PSS480Board::popMidiTxByte(uint8_t& outByte) {
    if (midiTxHead_ == midiTxTail_) return false;
    outByte = midiTxRing_[midiTxTail_];
    midiTxTail_ = (midiTxTail_ + 1) & (kMidiRingCap - 1);
    return true;
}

bool PSS480Board::hasAnySwitchDown() const noexcept {
    const auto nonZero = [](uint8_t bits) { return bits != 0u; };
    return std::any_of(buttonMatrix_.begin(), buttonMatrix_.end(), nonZero)
        || std::any_of(keyMatrix_.begin(), keyMatrix_.end(), nonZero);
}

void PSS480Board::setKeyDown(int midiNote, bool down) {
    // Bank 3 $47D6 matrix: row = (96 - note) / 6, col = (96 - note) % 6 for notes 31..96 (PSS-480 = 36..84)
    if (midiNote < 31 || midiNote > 96) return;
    const int idx = 96 - midiNote;
    const int row = idx / 6;
    const int col = idx % 6;
    setKeyMatrixRaw(row, col, down);
}

void PSS480Board::setKeyMatrixRaw(int row, int col, bool down) {
    if (row < 0 || row >= 11 || col < 0 || col >= 8) return;
    const uint8_t mask = static_cast<uint8_t>(1u << col);
    if (down) keyMatrix_[row] |= mask;
    else      keyMatrix_[row] &= static_cast<uint8_t>(~mask);
}

void PSS480Board::releaseAllKeys() {
    keyMatrix_.fill(0);
}

bool PSS480Board::isKeyDown(int midiNote) const {
    if (midiNote < 31 || midiNote > 96) return false;
    const int idx = 96 - midiNote;
    const int row = idx / 6;
    const int col = idx % 6;
    return (keyMatrix_[row] & (1u << col)) != 0;
}

void PSS480Board::setButtonRaw(int row, int col, bool down) {
    if (row < 0 || row >= 10 || col < 0 || col >= 8) return;
    const uint8_t mask = static_cast<uint8_t>(1u << col);
    if (down) buttonMatrix_[row] |= mask;
    else      buttonMatrix_[row] &= static_cast<uint8_t>(~mask);
}

bool PSS480Board::isButtonDown(int row, int col) const {
    if (row < 0 || row >= 10 || col < 0 || col >= 8) return false;
    return (buttonMatrix_[row] & (1u << col)) != 0;
}

void PSS480Board::releaseAllButtons() {
    buttonMatrix_.fill(0);
}

void PSS480Board::setPitchWheel(uint8_t value7Bit) {
    pitchWheel_ = value7Bit & 0x7F;
}

int PSS480Board::currentVoiceNumber() const {
    // $254C stores the active voice index (0..99 = factory voice, 0xFA..0xFE = User Voice 1..5)
    const uint8_t v = sram_[0x254C - 0x2000];
    if (v >= 0xFA && v <= 0xFE) return 100 + (v - 0xFA);
    return std::min<int>(v, 99);
}

int PSS480Board::currentRhythmNumber() const {
    // $254D stores the active rhythm style (0..99)
    return std::min<int>(sram_[0x254D - 0x2000], 99);
}

int PSS480Board::currentTempoBpm() const {
    // $2573 stores the active tempo index (40..240 BPM)
    return static_cast<int>(sram_[0x2573 - 0x2000]);
}

int PSS480Board::currentSynthParam() const {
    return static_cast<int>(sram_[0x254E - 0x2000]);
}

bool PSS480Board::isRhythmPlaying() const {
    // $2107 bit 0/2 tracks active rhythm/accompaniment playback
    return (sram_[0x2107 - 0x2000] & 0x05) != 0;
}

void PSS480Board::copyScopeBuffer(float* dst, int count) const {
    if (!dst || count <= 0) return;
    const int n = std::min(count, kScopeSize);
    int idx = (scopeWritePos_ - n + kScopeSize) & (kScopeSize - 1);
    for (int i = 0; i < n; ++i) {
        dst[i] = scopeBuf_[idx];
        idx = (idx + 1) & (kScopeSize - 1);
    }
}

std::vector<uint8_t> PSS480Board::saveSramState() const {
    return std::vector<uint8_t>(sram_.begin(), sram_.end());
}

bool PSS480Board::loadSramState(const uint8_t* data, size_t size) {
    if (!data || size != kSramSize) return false;
    std::memcpy(sram_.data(), data, kSramSize);
    return true;
}

std::vector<uint8_t> PSS480Board::saveLiveEditState() const {
    std::vector<uint8_t> out(kLiveEditSize);
    copyLiveEditState(out.data());
    return out;
}

void PSS480Board::copyLiveEditState(uint8_t* dst) const noexcept {
    if (dst == nullptr)
        return;
    size_t off = 0;
    std::memcpy(dst + off, sram_.data(), kSramSize); off += kSramSize;
    std::memcpy(dst + off, internalRam_.data(), internalRam_.size()); off += internalRam_.size();
    std::memcpy(dst + off, displayLatches_.data(), displayLatches_.size()); off += displayLatches_.size();
    dst[off++] = port31B_;
    dst[off++] = romBank_;
    dst[off++] = pitchWheel_;
}

bool PSS480Board::loadLiveEditState(const uint8_t* data, size_t size) {
    const size_t expected = kSramSize + internalRam_.size() + displayLatches_.size() + 3;
    if (!data || size != expected) return false;
    size_t off = 0;
    std::memcpy(sram_.data(), data + off, kSramSize); off += kSramSize;
    std::memcpy(internalRam_.data(), data + off, internalRam_.size()); off += internalRam_.size();
    std::memcpy(displayLatches_.data(), data + off, displayLatches_.size()); off += displayLatches_.size();
    port31B_ = data[off++];
    romBank_ = data[off++] & 0x0F;
    pitchWheel_ = data[off++] & 0x7F;
    syncFastMemory();
    return true;
}

} // namespace pss480
