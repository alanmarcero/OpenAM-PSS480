#pragma once
#include <cstddef>

#include <array>
#include <cstdint>
#include <vector>

namespace pss480 {

// Hardware-level Yamaha YM3419 ("RYP7") PCM Drum Rompler ($1000-$1002)
// driving the external 128 KB XE402A0 Wave ROM (12-bit packed + 8-bit linear PCM).
class YM3419Ryp7 {
public:
    static constexpr double kBaseSampleRateHz = 23871.5278; // 5.5 MHz / 230.4 (~23.8 kHz; half-rate ~11.9 kHz)
    static constexpr int kMaxChannels = 8;
    static constexpr int kMaxWaves = 63;

    YM3419Ryp7() = default;

    void reset();
    bool loadWaveRom(const uint8_t* data, size_t size);
    bool hasWaveRom() const { return !waveRom_.empty(); }
    int waveCount() const { return waveCount_; }

    // Bus write interface ($1000..$1002 -> reg = addr & 0x03)
    void writeReg(uint8_t reg, uint8_t value);

    // Step one sample at the board's native FM master rate (57,291.6667 Hz)
    void stepSample(double hostRateHz, float& outL, float& outR);

    // Inspect decoded wave samples (for hardware unit verification against reference dumps)
    const std::vector<int16_t>& decodedWave(int index) const;

    int activeChannelCount() const;
    uint64_t totalTriggers() const { return totalTriggers_; }
    uint32_t activeWaveMask() const;

private:
    struct Channel {
        bool   active = false;
        int    waveIndex = 0;
        double pos = 0.0;
        double rateRatio = 1.0;
        float  gainL = 0.0f;
        float  gainR = 0.0f;
    };

    std::vector<uint8_t> waveRom_;
    std::array<std::vector<int16_t>, kMaxWaves> decodedWaves_{};
    int waveCount_ = 0;

    std::array<Channel, kMaxChannels> channels_{};
    uint8_t latchedVolPan_ = 0x1F; // $1001: bits 7:5 = pan (0..7), bits 4:0 = attenuation (0..31)
    uint8_t latchedWave_   = 0x00; // $1002: bit 6 = half-speed, bits 5:0 = wave index
    uint64_t totalTriggers_ = 0;

    static const std::vector<int16_t> kEmptyWave;
};

} // namespace pss480
