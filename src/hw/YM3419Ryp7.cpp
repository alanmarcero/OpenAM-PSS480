#include <cstddef>
#include "YM3419Ryp7.h"

#include <algorithm>
#include <cmath>

namespace pss480 {

const std::vector<int16_t> YM3419Ryp7::kEmptyWave{};

void YM3419Ryp7::reset() {
    channels_.fill(Channel{});
    latchedVolPan_ = 0x1F;
    latchedWave_ = 0x00;
    totalTriggers_ = 0;
}

bool YM3419Ryp7::loadWaveRom(const uint8_t* data, size_t size) {
    if (!data || size < 0x100) return false;
    waveRom_.assign(data, data + size);
    for (auto& w : decodedWaves_) w.clear();
    waveCount_ = 0;

    // RYP7 Wave ROM header: up to 64 little-endian 16-bit pointers at 0x0000..0x007F.
    // Bit 0 of pointer = format flag (0 = 12-bit packed signed PCM, 1 = 8-bit linear signed PCM).
    // Byte address = (ptr & 0xFFFE) * 8. Sample payload starts at address + 1 (byte 0 is header/pad 0x00).
    uint16_t ptrs[64] = {};
    int numPtrs = 0;
    for (int i = 0; i < 64; ++i) {
        const uint16_t p = static_cast<uint16_t>(waveRom_[i * 2] | (uint16_t(waveRom_[i * 2 + 1]) << 8));
        if (p == 0 && i > 0) break;
        ptrs[numPtrs++] = p;
    }

    if (numPtrs < 2) return false;
    waveCount_ = std::min(numPtrs - 1, kMaxWaves);

    for (int i = 0; i < waveCount_; ++i) {
        const bool is8Bit = (ptrs[i] & 0x0001u) != 0;
        const size_t startByte = static_cast<size_t>(ptrs[i] & 0xFFFEu) * 8u + 1u;
        const size_t endByte   = std::min(size, static_cast<size_t>(ptrs[i + 1] & 0xFFFEu) * 8u);
        if (startByte >= endByte || startByte >= size) continue;

        auto& dst = decodedWaves_[i];
        if (is8Bit) {
            dst.reserve(endByte - startByte);
            for (size_t pos = startByte; pos < endByte; ++pos) {
                const int8_t s8 = static_cast<int8_t>(waveRom_[pos]);
                // Scale 8-bit signed to 16-bit signed (matching reference extraction: (s8 << 8) | (s8 & 0xFF))
                const int16_t s16 = static_cast<int16_t>((static_cast<int16_t>(s8) << 8) | (static_cast<uint8_t>(s8)));
                dst.push_back(s16);
            }
        } else {
            // 12-bit packed PCM: every 3 bytes -> 2 signed 12-bit samples
            // s0 = (b0 << 4) | (b1 & 0x0F), s1 = (b2 << 4) | (b1 >> 4)
            dst.reserve(((endByte - startByte) / 3u) * 2u);
            size_t pos = startByte;
            for (; pos + 2 < endByte; pos += 3) {
                const uint8_t b0 = waveRom_[pos];
                const uint8_t b1 = waveRom_[pos + 1];
                const uint8_t b2 = waveRom_[pos + 2];

                int32_t v0 = (static_cast<int32_t>(b0) << 4) | (b1 & 0x0F);
                if (v0 >= 2048) v0 -= 4096;
                int32_t v1 = (static_cast<int32_t>(b2) << 4) | (b1 >> 4);
                if (v1 >= 2048) v1 -= 4096;

                dst.push_back(static_cast<int16_t>(v0 << 4));
                dst.push_back(static_cast<int16_t>(v1 << 4));
            }
            if (pos + 1 < endByte) {
                const uint8_t b0 = waveRom_[pos];
                const uint8_t b1 = waveRom_[pos + 1];
                int32_t v0 = (static_cast<int32_t>(b0) << 4) | (b1 & 0x0F);
                if (v0 >= 2048) v0 -= 4096;
                dst.push_back(static_cast<int16_t>(v0 << 4));
            }
        }
    }
    return waveCount_ > 0;
}

void YM3419Ryp7::writeReg(uint8_t reg, uint8_t value) {
    switch (reg & 0x03) {
    case 1: // $1001: Pan (bits 7:5) | Attenuation (bits 4:0, 0=loudest, 31=silent)
        latchedVolPan_ = value;
        break;
    case 2: // $1002: Half-rate (bit 6) | Wave index (bits 5:0)
        latchedWave_ = value;
        break;
    case 0: { // $1000: Channel trigger / stop
        const int chIdx = value & 0x07;
        Channel& ch = channels_[chIdx];
        const uint8_t atten = latchedVolPan_ & 0x1F;
        if (atten >= 0x1F) {
            // Mute / stop channel (as used in firmware init $C4EE)
            ch.active = false;
            return;
        }
        const int waveIdx = latchedWave_ & 0x3F;
        if (waveIdx >= waveCount_ || decodedWaves_[waveIdx].empty()) {
            ch.active = false;
            return;
        }
        const bool halfRate = (latchedWave_ & 0x40) != 0;
        const int pan = (latchedVolPan_ >> 5) & 0x07; // 0..7 (PSS-480 ROM uses 1..6)

        // ~1.5 dB attenuation per step (0..30 -> 0..-45 dB)
        const float gain = std::pow(10.0f, -static_cast<float>(atten) * 1.5f / 20.0f);
        // Constant-power-like stereo pan across pan 1..6 (0=hard L, 3-4=center, 7=hard R)
        const float panNorm = std::clamp((static_cast<float>(pan) - 1.0f) / 5.0f, 0.0f, 1.0f);
        const float angle = panNorm * 1.57079632679f;

        ch.active = true;
        ch.waveIndex = waveIdx;
        ch.pos = 0.0;
        ch.rateRatio = halfRate ? 0.5 : 1.0;
        ch.gainL = gain * std::cos(angle);
        ch.gainR = gain * std::sin(angle);
        ++totalTriggers_;
        break;
    }
    default:
        break;
    }
}

void YM3419Ryp7::stepSample(double hostRateHz, float& outL, float& outR) {
    if (hostRateHz <= 0.0) {
        outL = 0.0f;
        outR = 0.0f;
        return;
    }
    float sumL = 0.0f;
    float sumR = 0.0f;
    const double baseStep = kBaseSampleRateHz / hostRateHz;

    for (auto& ch : channels_) {
        if (!ch.active) continue;
        const auto& samples = decodedWaves_[ch.waveIndex];
        const size_t n = samples.size();
        const size_t idx0 = static_cast<size_t>(ch.pos);
        if (idx0 >= n) {
            ch.active = false;
            continue;
        }
        const float frac = static_cast<float>(ch.pos - static_cast<double>(idx0));
        const float s0 = static_cast<float>(samples[idx0]) / 32768.0f;
        const float s1 = (idx0 + 1 < n) ? (static_cast<float>(samples[idx0 + 1]) / 32768.0f) : 0.0f;
        const float s = s0 + (s1 - s0) * frac;

        sumL += s * ch.gainL;
        sumR += s * ch.gainR;

        ch.pos += baseStep * ch.rateRatio;
        if (ch.pos >= static_cast<double>(n)) {
            ch.active = false;
        }
    }

    // Balance RYP7 drums against the 12-voice FM engine (hardware analog mix ratio)
    constexpr float kDrumMixGain = 0.52f;
    outL = sumL * kDrumMixGain;
    outR = sumR * kDrumMixGain;
}

const std::vector<int16_t>& YM3419Ryp7::decodedWave(int index) const {
    if (index < 0 || index >= waveCount_) return kEmptyWave;
    return decodedWaves_[index];
}

int YM3419Ryp7::activeChannelCount() const {
    int count = 0;
    for (const auto& ch : channels_) {
        if (ch.active) ++count;
    }
    return count;
}

uint32_t YM3419Ryp7::activeWaveMask() const {
    uint32_t mask = 0;
    for (const auto& ch : channels_) {
        if (ch.active && ch.waveIndex < 32) {
            mask |= (1u << ch.waveIndex);
        }
    }
    return mask;
}

} // namespace pss480
