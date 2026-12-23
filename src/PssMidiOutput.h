// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstddef>

#include "suite/MidiOutFramer.h"
#include <array>
#include <cstdint>
#include <utility>

// The firmware plays incoming notes and transmits them again as keyboard
// (channel 1) or percussion (channel 16) events, with fixed velocities.
template <size_t MaxSysexBytes>
class PssMidiOutput {
public:
    void reset() noexcept {
        framer_.reset();
        keys_ = {};
        drums_ = {};
        blockStart_ = 0;
    }

    void hostNoteOn(const uint8_t (&message)[3], int sampleOffset, double sampleRate) noexcept {
        if (message[2] == 0) return;
        auto& note = ((message[0] & 0x0f) == 15 ? drums_ : keys_)[message[1]];
        if (blockStart_ > note.deadline) note.pending = 0;
        ++note.pending;
        // Allow the serial port to drain a chord. Unanswered inputs must
        // expire so they cannot swallow a later panel key or rhythm hit.
        note.deadline = blockStart_ + sampleOffset + static_cast<int64_t>(0.1 * sampleRate);
    }

    template <typename MidiBuffer>
    void pushByte(uint8_t byte, int samplePos, MidiBuffer& out) noexcept {
        if (byte == 0xfe) return; // Active Sensing
        framer_.pushByte(byte, samplePos, [&](const uint8_t* data, int size, int pos) {
            if (!consumeEcho(data, size)) out.addEvent(data, size, pos);
        });
    }

    void endBlock(int samples) noexcept { blockStart_ += samples; }

private:
    bool consumeEcho(const uint8_t* data, int size) noexcept {
        if (size != 3 || (data[0] & 0xe0) != 0x80) return false;
        const int channel = data[0] & 0x0f;
        if (channel != 0 && channel != 15) return false;

        auto& note = (channel == 15 ? drums_ : keys_)[data[1]];
        if ((data[0] & 0xf0) == 0x80 || data[2] == 0)
            return std::exchange(note.suppressRelease, false);

        const int velocity = channel == 15 ? 127 : 90;
        note.suppressRelease = data[2] == velocity && note.pending && blockStart_ <= note.deadline;
        if (note.suppressRelease) --note.pending;
        return note.suppressRelease;
    }

    struct Note {
        int64_t deadline = 0;
        unsigned pending = 0;
        bool suppressRelease = false;
    };
    std::array<Note, 128> keys_{}, drums_{};
    int64_t blockStart_ = 0;
    suite::MidiOutFramer<MaxSysexBytes> framer_;
};
