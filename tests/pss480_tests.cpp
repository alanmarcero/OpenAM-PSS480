#include "hw/Cpu65C02.h"
#include "hw/PSS480Board.h"
#include "hw/YM3419Ryp7.h"
#include "hw/YM3420Fm.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace pss480;

namespace {

int gFailures = 0;

#define CHECK(cond, fmt, ...)                                              \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("  [FAIL] " fmt "\n", ##__VA_ARGS__);              \
            ++gFailures;                                                   \
        }                                                                  \
    } while (0)

struct FlatBus : Bus65C02 {
    std::array<uint8_t, 65536> mem{};
    uint8_t read(uint16_t a) override { return mem[a]; }
    void write(uint16_t a, uint8_t v) override { mem[a] = v; }
};

void testCpu65C02() {
    std::printf("=== Test 1: WDC 65C02 CPU Core ===\n");
    FlatBus bus;
    // Reset vector -> $8000, IRQ -> $9000
    bus.mem[0xFFFC] = 0x00; bus.mem[0xFFFD] = 0x80;
    bus.mem[0xFFFE] = 0x00; bus.mem[0xFFFF] = 0x90;

    // Program at $8000:
    //   LDA #$55; STA $10; STZ $10; LDA $10 (expect 0)
    //   LDA #$0F; TSB $11 (mem[$11]=$F0 -> $FF, Z=1); LDA #$05; TRB $11 (-> $FA, Z=0)
    //   LDA #$40; BIT #$40 (Z=0, N/V untouched)
    //   LDX #$12; PHX; LDX #$00; PLX (X=$12)
    //   INC A; DEC A; BRA +2; NOP; NOP
    //   SED; CLC; LDA #$19; ADC #$28 (-> $47 in BCD!); SEC; SBC #$19 (-> $28); CLD
    //   SMB3 $12; BBS3 $12, +2; LDA #$EE; RMB3 $12; BBR3 $12, +2; LDA #$EE
    //   WAI
    const uint8_t prog[] = {
        0xA9, 0x55,             // LDA #$55
        0x85, 0x10,             // STA $10
        0x64, 0x10,             // STZ $10
        0xA5, 0x10,             // LDA $10 -> 0
        0xA9, 0x0F,             // LDA #$0F
        0x04, 0x11,             // TSB $11 (mem[$11] was $F0 -> $FF, Z=1)
        0xA9, 0x05,             // LDA #$05
        0x14, 0x11,             // TRB $11 ($FF & ~$05 = $FA, Z=0)
        0xA9, 0x40,             // LDA #$40
        0x89, 0x40,             // BIT #$40 (Z=0)
        0xA2, 0x12,             // LDX #$12
        0xDA,                   // PHX
        0xA2, 0x00,             // LDX #$00
        0xFA,                   // PLX -> X=$12
        0x1A,                   // INC A -> $41
        0x3A,                   // DEC A -> $40
        0x80, 0x02,             // BRA +2
        0xA9, 0xEE,             // skipped
        0xF8,                   // SED
        0x18,                   // CLC
        0xA9, 0x19,             // LDA #$19
        0x69, 0x28,             // ADC #$28 -> $47 BCD
        0x85, 0x13,             // STA $13
        0x38,                   // SEC
        0xE9, 0x19,             // SBC #$19 -> $28 BCD
        0x85, 0x14,             // STA $14
        0xD8,                   // CLD
        0xB7, 0x12,             // SMB3 $12
        0xBF, 0x12, 0x02,       // BBS3 $12, +2
        0xA9, 0xEE,             // skipped
        0x37, 0x12,             // RMB3 $12
        0x3F, 0x12, 0x02,       // BBR3 $12, +2
        0xA9, 0xEE,             // skipped
        0x58,                   // CLI
        0xCB                    // WAI
    };
    std::memcpy(&bus.mem[0x8000], prog, sizeof(prog));
    bus.mem[0x11] = 0xF0;
    bus.mem[0x12] = 0x00;

    // IRQ handler at $9000: INC $15; RTI
    const uint8_t irq[] = { 0xE6, 0x15, 0x40 };
    std::memcpy(&bus.mem[0x9000], irq, sizeof(irq));

    Cpu65C02 cpu;
    cpu.reset(bus);
    for (int i = 0; i < 40 && !cpu.waiting(); ++i) {
        cpu.step(bus);
    }

    CHECK(cpu.waiting(), "CPU did not reach WAI");
    CHECK(bus.mem[0x10] == 0x00, "STZ $10 failed (got %02X)", bus.mem[0x10]);
    CHECK(bus.mem[0x11] == 0xFA, "TSB/TRB $11 failed (got %02X)", bus.mem[0x11]);
    CHECK(bus.mem[0x12] == 0x00, "SMB3/RMB3 $12 failed (got %02X)", bus.mem[0x12]);
    CHECK(bus.mem[0x13] == 0x47, "BCD ADC 19+28 failed (got %02X)", bus.mem[0x13]);
    CHECK(bus.mem[0x14] == 0x28, "BCD SBC 47-19 failed (got %02X)", bus.mem[0x14]);
    CHECK(cpu.X == 0x12, "PHX/PLX failed (got %02X)", cpu.X);
    CHECK(cpu.A == 0x28, "BBR3/BBS3 branch skipped wrong instruction (A=%02X)", cpu.A);
    CHECK(cpu.illegalOpCount() == 0, "Unexpected illegal ops: %llu", (unsigned long long)cpu.illegalOpCount());

    // Wake from WAI via IRQ
    cpu.setIrqLine(true);
    cpu.step(bus); // enters IRQ
    cpu.setIrqLine(false);
    cpu.step(bus); // INC $15
    cpu.step(bus); // RTI
    CHECK(bus.mem[0x15] == 1, "IRQ handler did not execute (mem[$15]=%02X)", bus.mem[0x15]);
    std::printf("  65C02 unit test complete.\n");
}

void testPitchWheelAndKeyboardMatrix() {
    std::printf("=== Test 1b: Gate Array Pitch Wheel ADC & 49-Key Matrix ===\n");
    PSS480Board board;
    CHECK(board.pitchWheel() == 0x40, "Default pitch wheel should center at 0x40 (got %02X)", board.pitchWheel());
    CHECK(board.read(0x1810) == 0x40, "Gate array $1810 should read 0x40 at center (got %02X)", board.read(0x1810));

    board.setPitchWheel(0x00);
    CHECK(board.read(0x1810) == 0x00, "Gate array $1810 min failed (got %02X)", board.read(0x1810));
    board.setPitchWheel(0x7F);
    CHECK(board.read(0x1810) == 0x7F, "Gate array $1810 max failed (got %02X)", board.read(0x1810));
    board.setPitchWheel(0xFF);
    CHECK(board.read(0x1810) == 0x7F, "Gate array $1810 7-bit mask failed (got %02X)", board.read(0x1810));

    board.setKeyDown(36, true);
    board.setKeyDown(84, true);
    CHECK(board.isKeyDown(36) && board.isKeyDown(84), "C2/C6 boundary keys should register pressed");
    CHECK(!board.isKeyDown(35) && !board.isKeyDown(97), "Out-of-range MIDI notes should stay false");
    board.reset(false);
    CHECK(board.read(0x1810) == 0x40, "Reset should re-center pitch wheel to 0x40 (got %02X)", board.read(0x1810));
    CHECK(!board.isKeyDown(36) && !board.isKeyDown(84), "Reset should release all keys");
    std::printf("  Pitch wheel & keyboard matrix test complete.\n");
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    ifs.seekg(0, std::ios::end);
    const auto sz = ifs.tellg();
    if (sz <= 0) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    ifs.read(reinterpret_cast<char*>(out.data()), sz);
    return ifs.good();
}

// Decode a 7-segment byte (bits 0..6 = a..g) to a readable char for diagnostics
char decode7Seg(uint8_t seg) {
    switch (seg & 0x7F) {
    case 0x00: return ' ';
    case 0x3F: return '0';
    case 0x06: return '1';
    case 0x5B: return '2';
    case 0x4F: return '3';
    case 0x66: return '4';
    case 0x6D: return '5';
    case 0x7D: return '6';
    case 0x27: case 0x07: return '7';
    case 0x7F: return '8';
    case 0x6F: case 0x67: return '9';
    case 0x40: return '-';
    case 0x3E: case 0x1C: return 'U';
    case 0x77: return 'A';
    case 0x7C: return 'b';
    case 0x39: case 0x58: return 'C';
    case 0x5E: return 'd';
    case 0x79: return 'E';
    case 0x71: return 'F';
    case 0x76: case 0x74: return 'H';
    case 0x38: return 'L';
    case 0x73: return 'P';
    case 0x50: return 'r';
    case 0x54: return 'n';
    case 0x5C: return 'o';
    case 0x78: return 't';
    default:   return '?';
    }
}

std::string formatDisplay(const PSS480Board& b) {
    // Digits 0..6: [1][0] (Voice), [3][2] (Rhythm), [6] [5][4] (Synth Param + Val)
    char s[32];
    std::snprintf(s, sizeof(s), "D10=%c%c D32=%c%c D654=%c:%c%c",
                  decode7Seg(b.displayLatch(1)), decode7Seg(b.displayLatch(0)),
                  decode7Seg(b.displayLatch(3)), decode7Seg(b.displayLatch(2)),
                  decode7Seg(b.displayLatch(6)), decode7Seg(b.displayLatch(5)), decode7Seg(b.displayLatch(4)));
    return std::string(s);
}

void runBoardMs(PSS480Board& board, int ms, std::vector<float>* monoOut = nullptr) {
    const int samples = static_cast<int>(YM3420Fm::kSampleRateHz * ms / 1000.0);
    if (monoOut) monoOut->reserve(monoOut->size() + static_cast<size_t>(samples));
    for (int i = 0; i < samples; ++i) {
        float l = 0.0f, r = 0.0f;
        board.stepNativeSample(l, r);
        if (monoOut) monoOut->push_back(0.5f * (l + r));
    }
}

// Estimate dominant frequency in Hz using Goertzel DFT sweep around expectedHz
double measureDominantFreq(const std::vector<float>& x, double fs, double fMin, double fMax, double stepHz) {
    const size_t n = x.size();
    double bestFreq = 0.0;
    double bestMag2 = -1.0;
    for (double f = fMin; f <= fMax; f += stepHz) {
        const double w = 2.0 * 3.14159265358979323846 * f / fs;
        const double coeff = 2.0 * std::cos(w);
        double s1 = 0.0, s2 = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double win = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * i / (n - 1));
            const double s0 = x[i] * win + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double mag2 = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        if (mag2 > bestMag2) {
            bestMag2 = mag2;
            bestFreq = f;
        }
    }
    return bestFreq;
}

void probeAllButtons(const std::vector<uint8_t>& pgm, const std::vector<uint8_t>& wave) {
    std::printf("\n=== Button Matrix Live Firmware Probe (10 rows x 8 cols) ===\n");
    // Pre-boot once and snapshot clean post-boot state (takes ~600 ms for Yamaha power-on self-init!)
    PSS480Board base;
    base.loadProgramRom(pgm.data(), pgm.size());
    if (!wave.empty()) base.loadWaveRom(wave.data(), wave.size());
    base.reset(false);
    runBoardMs(base, 750);
    std::printf("  Clean post-boot (750ms): %s | V=%d R=%d T=%d P=%d play=%d | Latches:",
                formatDisplay(base).c_str(),
                base.currentVoiceNumber(), base.currentRhythmNumber(),
                base.currentTempoBpm(), base.currentSynthParam(),
                base.isRhythmPlaying() ? 1 : 0);
    for (int i = 0; i < 12; ++i) std::printf(" %02X", base.displayLatch(i));
    std::printf("\n");

    for (int r = 0; r < 10; ++r) {
        for (int c = 0; c < 8; ++c) {
            PSS480Board b = base;
            const auto beforeDisp = b.displayLatches();
            const int beforeVoice = b.currentVoiceNumber();
            const int beforeRhythm = b.currentRhythmNumber();
            const int beforeTempo = b.currentTempoBpm();
            const int beforeParam = b.currentSynthParam();
            const bool beforePlay = b.isRhythmPlaying();
            const uint64_t beforeTriggers = b.ryp7().totalTriggers();
            const uint64_t beforeKeyOns = b.fm().totalKeyOns();

            // Press button for 80 ms, then release and settle 250 ms
            b.setButtonRaw(r, c, true);
            runBoardMs(b, 80);
            b.setButtonRaw(r, c, false);
            runBoardMs(b, 250);

            const auto afterDisp = b.displayLatches();
            bool dispChanged = (beforeDisp != afterDisp);
            int dVoice = b.currentVoiceNumber() - beforeVoice;
            int dRhythm = b.currentRhythmNumber() - beforeRhythm;
            int dTempo = b.currentTempoBpm() - beforeTempo;
            int dParam = b.currentSynthParam() - beforeParam;
            bool playChanged = (b.isRhythmPlaying() != beforePlay);
            uint64_t dTrig = b.ryp7().totalTriggers() - beforeTriggers;
            uint64_t dKey = b.fm().totalKeyOns() - beforeKeyOns;

            // Also detect any SRAM flag changes in $2000..$2600 / $3F00..$3F60
            int sramDiffs = 0;
            for (uint16_t a = 0x2400; a < 0x2580; ++a) {
                if (b.peekSram(a) != base.peekSram(a)) ++sramDiffs;
            }
            for (uint16_t a = 0x3F30; a < 0x3F50; ++a) {
                if (b.peekSram(a) != base.peekSram(a)) ++sramDiffs;
            }

            if (dispChanged || dVoice || dRhythm || dTempo || dParam || playChanged || dTrig || dKey || sramDiffs > 4) {
                std::printf("  Btn(r=%d,c=%d): %s | V=%d R=%d T=%d P=%d play=%d trig=+%llu key=+%llu | LEDs:",
                            r, c, formatDisplay(b).c_str(),
                            b.currentVoiceNumber(), b.currentRhythmNumber(),
                            b.currentTempoBpm(), b.currentSynthParam(),
                            b.isRhythmPlaying() ? 1 : 0,
                            (unsigned long long)dTrig, (unsigned long long)dKey);
                for (int i = 0; i < 12; ++i) {
                    if (beforeDisp[i] != afterDisp[i]) {
                        std::printf(" L%d:%02X->%02X", i, beforeDisp[i], afterDisp[i]);
                    }
                }
                std::printf("\n");
            }
        }
    }
}

void runFullVerification(const std::vector<uint8_t>& pgm, const std::vector<uint8_t>& wave) {
    PSS480Board board;
    board.loadProgramRom(pgm.data(), pgm.size());
    if (!wave.empty()) board.loadWaveRom(wave.data(), wave.size());
    board.reset(false);
    runBoardMs(board, 750);

    // --- Test 5: Sweep ALL 100 Factory FM Voices (00..99) ---
    std::printf("\n=== Test 5: All 100 Factory FM Voices (00..99) Sweep ===\n");
    int silentVoices = 0;
    int clippedVoices = 0;
    int badVoices = 0;
    float minPeak = 1e9f, maxPeak = 0.0f;
    int quietestVoice = -1, loudestVoice = -1;
    for (int v = 0; v < 100; ++v) {
        const uint8_t pcMsg[2] = { 0xC0, static_cast<uint8_t>(v) };
        board.sendMidiBytes(pcMsg, 2);
        runBoardMs(board, 15);
        const uint8_t noteOn[3] = { 0x90, 60, 100 };
        board.sendMidiBytes(noteOn, 3);
        std::vector<float> seg;
        runBoardMs(board, 110, &seg);
        const uint8_t noteOff[3] = { 0x80, 60, 0 };
        board.sendMidiBytes(noteOff, 3);
        runBoardMs(board, 40);

        float pk = 0.0f;
        for (float s : seg) {
            if (!std::isfinite(s)) { ++badVoices; break; }
            pk = std::max(pk, std::fabs(s));
        }
        if (pk < 0.01f) {
            ++silentVoices;
            std::printf("  [WARN] Voice %02d very quiet: peak=%.5f\n", v, pk);
        }
        if (pk > 0.999f) ++clippedVoices;
        if (pk < minPeak) { minPeak = pk; quietestVoice = v; }
        if (pk > maxPeak) { maxPeak = pk; loudestVoice = v; }
    }
    std::printf("  100-Voice Sweep: minPeak=%.4f (V%02d), maxPeak=%.4f (V%02d), silent=%d, bad=%d, clipped=%d\n",
                minPeak, quietestVoice, maxPeak, loudestVoice, silentVoices, badVoices, clippedVoices);
    CHECK(badVoices == 0, "Non-finite samples in %d voices!", badVoices);
    CHECK(silentVoices == 0, "%d voices produced silent output!", silentVoices);

    // --- Test 6: Rhythm Playback & RYP7 Stereo Drums ---
    std::printf("\n=== Test 6: Rhythm Playback & RYP7 Stereo Drums ===\n");
    board.reset(false);
    runBoardMs(board, 750);
    board.setButtonRaw(8, 0, true); // START/STOP
    runBoardMs(board, 60);
    board.setButtonRaw(8, 0, false);

    float maxDiffLR = 0.0f, drumPeak = 0.0f;
    const int nSamples2s = static_cast<int>(YM3420Fm::kSampleRateHz * 2.0);
    for (int i = 0; i < nSamples2s; ++i) {
        float l = 0.0f, r = 0.0f;
        board.stepNativeSample(l, r);
        drumPeak = std::max(drumPeak, std::max(std::fabs(l), std::fabs(r)));
        maxDiffLR = std::max(maxDiffLR, std::fabs(l - r));
    }
    const uint64_t trig2s = board.ryp7().totalTriggers();
    const bool playingNow = board.isRhythmPlaying();
    // Stop rhythm
    board.setButtonRaw(8, 0, true);
    runBoardMs(board, 60);
    board.setButtonRaw(8, 0, false);
    runBoardMs(board, 120);
    const bool stoppedNow = !board.isRhythmPlaying();

    std::printf("  Rhythm 2.0s: playing=%d stopped=%d ryp7Triggers=%llu peak=%.4f stereoDiffLR=%.4f\n",
                playingNow ? 1 : 0, stoppedNow ? 1 : 0, (unsigned long long)trig2s, drumPeak, maxDiffLR);
    CHECK(playingNow, "Rhythm did not start!");
    CHECK(stoppedNow, "Rhythm did not stop!");
    CHECK(trig2s >= 10, "Too few RYP7 drum triggers in 2s (%llu)", (unsigned long long)trig2s);
    CHECK(drumPeak > 0.1f, "Rhythm audio too quiet (%.4f)", drumPeak);
    CHECK(maxDiffLR > 0.02f, "RYP7 stereo panning not audible (maxDiffLR=%.5f)", maxDiffLR);

    // --- Test 7: Demo Song (3.0 seconds FM + RYP7 concurrent polyphony) ---
    std::printf("\n=== Test 7: Built-in 1988 Demo Song (3.0s) ===\n");
    board.reset(false);
    runBoardMs(board, 750);
    const uint64_t demoStartKeys = board.fm().totalKeyOns();
    const uint64_t demoStartTrigs = board.ryp7().totalTriggers();
    board.setButtonRaw(1, 5, true); // DEMO
    runBoardMs(board, 60);
    board.setButtonRaw(1, 5, false);
    std::vector<float> demoBuf;
    runBoardMs(board, 3000, &demoBuf);
    float demoPeak = 0.0f;
    bool demoFinite = true;
    for (float s : demoBuf) {
        if (!std::isfinite(s)) demoFinite = false;
        demoPeak = std::max(demoPeak, std::fabs(s));
    }
    const uint64_t demoKeys = board.fm().totalKeyOns() - demoStartKeys;
    const uint64_t demoTrigs = board.ryp7().totalTriggers() - demoStartTrigs;
    std::printf("  Demo 3.0s: peak=%.4f fmKeyOns=+%llu ryp7Trigs=+%llu tempo=%d illegalOps=%llu unmappedIO=%llu/%llu\n",
                demoPeak, (unsigned long long)demoKeys, (unsigned long long)demoTrigs,
                board.currentTempoBpm(),
                (unsigned long long)board.cpu().illegalOpCount(),
                (unsigned long long)board.ioStats().unmappedReads,
                (unsigned long long)board.ioStats().unmappedWrites);
    CHECK(demoFinite, "Non-finite samples during Demo Song!");
    CHECK(demoKeys >= 20, "Demo Song FM voices did not play (keyOns=%llu)", (unsigned long long)demoKeys);
    CHECK(demoTrigs >= 15, "Demo Song RYP7 drums did not play (trigs=%llu)", (unsigned long long)demoTrigs);
    CHECK(board.cpu().illegalOpCount() == 0, "Illegal opcodes during Demo Song!");

    // --- Test 8: Digital Synthesizer Edit + UP/DOWN + STORE to Bank 1 + Tempo UP/DOWN ---
    std::printf("\n=== Test 8: Digital Synthesizer Edit, UP/DOWN, STORE & Tempo ===\n");
    board.reset(false);
    runBoardMs(board, 750);
    const int initTempo = board.currentTempoBpm();
    // Hold UP (keyMatrix row 10, col 6) for 200 ms to increment tempo
    board.setKeyMatrixRaw(10, 6, true);
    runBoardMs(board, 250);
    board.setKeyMatrixRaw(10, 6, false);
    runBoardMs(board, 80);
    const int upTempo = board.currentTempoBpm();
    // Hold DOWN (keyMatrix row 10, col 7) to decrement tempo
    board.setKeyMatrixRaw(10, 7, true);
    runBoardMs(board, 350);
    board.setKeyMatrixRaw(10, 7, false);
    runBoardMs(board, 80);
    const int downTempo = board.currentTempoBpm();
    std::printf("  Tempo UP/DOWN: init=%d -> up=%d -> down=%d\n", initTempo, upTempo, downTempo);
    CHECK(upTempo > initTempo, "Tempo UP did not increase tempo (%d -> %d)", initTempo, upTempo);
    CHECK(downTempo < upTempo, "Tempo DOWN did not decrease tempo (%d -> %d)", upTempo, downTempo);

    // Select WAVE (Feedback) param (row 5, col 4 -> P=6, val=07 on V00)
    board.setButtonRaw(5, 4, true);
    runBoardMs(board, 60);
    board.setButtonRaw(5, 4, false);
    runBoardMs(board, 80);
    const std::string waveBefore = formatDisplay(board);
    const uint8_t fbBefore = board.displayLatch(4); // ones digit of FB
    // Press DOWN (row 10, col 7) to change Feedback
    board.setKeyMatrixRaw(10, 7, true);
    runBoardMs(board, 250);
    board.setKeyMatrixRaw(10, 7, false);
    runBoardMs(board, 80);
    const std::string waveAfter = formatDisplay(board);
    const uint8_t fbAfter = board.displayLatch(4);
    std::printf("  Synth WAVE edit: %s -> %s\n", waveBefore.c_str(), waveAfter.c_str());
    CHECK(fbBefore != fbAfter, "Synth WAVE parameter did not change via DOWN button!");

    // STORE (hold 4,5 + press Bank 1 = 4,0)
    board.setButtonRaw(4, 5, true);
    runBoardMs(board, 40);
    board.setButtonRaw(4, 0, true);
    runBoardMs(board, 60);
    board.setButtonRaw(4, 0, false);
    board.setButtonRaw(4, 5, false);
    runBoardMs(board, 100);
    std::printf("  After STORE to Bank 1: %s | V=%d\n", formatDisplay(board).c_str(), board.currentVoiceNumber());
    CHECK(board.currentVoiceNumber() == 100, "STORE to Bank 1 did not switch/store Bank 1 (V=%d)", board.currentVoiceNumber());

    // --- Test 9: Stereo Symphonic Chorus ($031B bit 0) & Pitch Bend Wheel ($1810) ---
    std::printf("\n=== Test 9: Stereo Symphonic Chorus & Pitch Bend Wheel ===\n");
    board.reset(false);
    runBoardMs(board, 750);
    CHECK(!board.stereoSymphonicEnabled(), "Stereo Symphonic should default OFF");
    board.setButtonRaw(6, 4, true); // STEREO SYMPHONIC toggle
    runBoardMs(board, 60);
    board.setButtonRaw(6, 4, false);
    runBoardMs(board, 80);
    CHECK(board.stereoSymphonicEnabled(), "Stereo Symphonic ($031B bit 0) did not engage!");

    // Play A4 and verify real stereo L/R difference from BBD chorus!
    board.setKeyDown(69, true);
    float symDiffLR = 0.0f;
    const int symSamples = static_cast<int>(YM3420Fm::kSampleRateHz * 0.25);
    for (int i = 0; i < symSamples; ++i) {
        float l = 0.0f, r = 0.0f;
        board.stepNativeSample(l, r);
        symDiffLR = std::max(symDiffLR, std::fabs(l - r));
    }
    board.setKeyDown(69, false);
    runBoardMs(board, 250);
    std::printf("  Stereo Symphonic active=%d, L/R chorus diff=%.4f\n",
                board.stereoSymphonicEnabled() ? 1 : 0, symDiffLR);
    CHECK(symDiffLR > 0.015f, "Stereo Symphonic chorus produced insufficient stereo width (%.5f)", symDiffLR);

    // Hardware TRANSPOSE (+1 semitone via Panel Btn(7,1) + UP -> A4 plays at A#4 = 466.16 Hz!)
    board.setButtonRaw(6, 4, true); // turn chorus off for clean pitch test
    runBoardMs(board, 60);
    board.setButtonRaw(6, 4, false);
    runBoardMs(board, 80);

    board.setButtonRaw(7, 1, true); // Select TRANSPOSE (9. 0)
    runBoardMs(board, 60);
    board.setButtonRaw(7, 1, false);
    runBoardMs(board, 60);
    board.setKeyMatrixRaw(10, 6, true); // Press UP (+) -> 9. 1 (+1 semitone)
    runBoardMs(board, 240);
    board.setKeyMatrixRaw(10, 6, false);
    runBoardMs(board, 80);
    const std::string transDisp = formatDisplay(board);

    board.setKeyDown(69, true); // Play A4 key (transposed +1 -> A#4 = 466.16 Hz)
    std::vector<float> transAudio;
    runBoardMs(board, 250, &transAudio);
    board.setKeyDown(69, false);
    runBoardMs(board, 150);
    const size_t bSkip = static_cast<size_t>(YM3420Fm::kSampleRateHz * 0.06);
    std::vector<float> transSteady(transAudio.begin() + bSkip, transAudio.end());
    const double transFreq = measureDominantFreq(transSteady, YM3420Fm::kSampleRateHz, 440.0, 500.0, 0.25);
    std::printf("  Hardware TRANSPOSE +1 (%s) on A4: measured freq=%.2f Hz (expected ~466.16 Hz)\n",
                transDisp.c_str(), transFreq);
    CHECK(std::fabs(transFreq - 466.16) < 3.5, "Hardware TRANSPOSE +1 off-target (got %.2f Hz)", transFreq);

    // --- Test 10: SRAM Save / Restore & All 6 Effect LEDs ---
    std::printf("\n=== Test 10: All 6 Effect Toggles & Battery-Backed SRAM Persistence ===\n");
    const uint8_t l10Init = board.displayLatch(10);
    for (int col = 0; col < 6; ++col) {
        const uint8_t before = board.displayLatch(10);
        board.setButtonRaw(6, col, true);
        runBoardMs(board, 50);
        board.setButtonRaw(6, col, false);
        runBoardMs(board, 60);
        const uint8_t after = board.displayLatch(10);
        CHECK(((before ^ after) & (1u << col)) != 0, "Effect button (6,%d) did not toggle L10 bit %d (before=%02X after=%02X)", col, col, before, after);
    }
    const auto savedSram = board.saveSramState();
    CHECK(savedSram.size() == PSS480Board::kSramSize, "Unexpected SRAM state size %zu", savedSram.size());
    PSS480Board board2;
    board2.loadProgramRom(pgm.data(), pgm.size());
    if (!wave.empty()) board2.loadWaveRom(wave.data(), wave.size());
    CHECK(board2.loadSramState(savedSram.data(), savedSram.size()), "loadSramState failed");
    board2.reset(true); // warm reboot preserving CMOS SRAM!
    runBoardMs(board2, 750);
    CHECK(board2.cpu().illegalOpCount() == 0, "Warm reboot with restored SRAM had illegal opcodes!");
    std::printf("  All 6 Effect LEDs verified (init L10=%02X -> final L10=%02X) & SRAM warm reboot OK.\n",
                l10Init, board.displayLatch(10));
}

} // namespace

int main(int argc, char** argv) {
    testCpu65C02();
    testPitchWheelAndKeyboardMatrix();

    if (argc < 2) {
        std::printf("Usage: pss480_tests <pgm_rom.bin> [wave_rom.bin] [--probe-buttons] [--full-verify]\n");
        return gFailures ? 1 : 0;
    }

    std::vector<uint8_t> pgm, wave;
    bool doProbe = false;
    bool doFull = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--probe-buttons") == 0) doProbe = true;
        if (std::strcmp(argv[i], "--full-verify") == 0) doFull = true;
    }

    CHECK(readFile(argv[1], pgm), "Failed to read Program ROM: %s", argv[1]);
    if (argc >= 3 && argv[2][0] != '-') {
        CHECK(readFile(argv[2], wave), "Failed to read Wave ROM: %s", argv[2]);
    }

    if (pgm.size() == PSS480Board::kPgmRomSize) {
        std::printf("\n=== Test 2: Real Yamaha PSS-480 Boot & Hardware Verification ===\n");
        PSS480Board board;
        CHECK(board.loadProgramRom(pgm.data(), pgm.size()), "loadProgramRom failed");
        if (!wave.empty()) {
            CHECK(board.loadWaveRom(wave.data(), wave.size()), "loadWaveRom failed");
            CHECK(board.ryp7().waveCount() == 11, "Expected 11 RYP7 waves, got %d", board.ryp7().waveCount());
            std::printf("  RYP7 Wave ROM loaded: %d waves\n", board.ryp7().waveCount());
            for (int w = 0; w < board.ryp7().waveCount(); ++w) {
                std::printf("    w%02d: %zu samples\n", w, board.ryp7().decodedWave(w).size());
            }
        }
        board.reset(false);
        runBoardMs(board, 750);

        std::printf("  Post-boot PC=$%04X, cycles=%llu, illegalOps=%llu\n",
                    board.cpu().PC,
                    (unsigned long long)board.cpu().totalCycles(),
                    (unsigned long long)board.cpu().illegalOpCount());
        std::printf("  Post-boot IO: unmappedR=%llu (last $%04X), unmappedW=%llu (last $%04X)\n",
                    (unsigned long long)board.ioStats().unmappedReads, board.ioStats().lastUnmappedReadAddr,
                    (unsigned long long)board.ioStats().unmappedWrites, board.ioStats().lastUnmappedWriteAddr);
        std::printf("  Post-boot Display: %s | Voice=%d Rhythm=%d Tempo=%d\n",
                    formatDisplay(board).c_str(),
                    board.currentVoiceNumber(), board.currentRhythmNumber(), board.currentTempoBpm());
        std::printf("  Post-boot Latches[0..11]:");
        for (int i = 0; i < 12; ++i) std::printf(" %02X", board.displayLatch(i));
        std::printf("\n");
        std::printf("  Post-boot FM reg writes=%llu\n", (unsigned long long)board.fm().totalRegWrites());

        CHECK(board.cpu().illegalOpCount() == 0, "Illegal 65C02 opcodes encountered (last $%02X at $%04X)",
              board.cpu().lastIllegalOp(), board.cpu().lastIllegalPc());
        CHECK(board.ioStats().unmappedReads == 0, "Unmapped I/O reads (last $%04X)", board.ioStats().lastUnmappedReadAddr);
        CHECK(board.ioStats().unmappedWrites == 0, "Unmapped I/O writes (last $%04X)", board.ioStats().lastUnmappedWriteAddr);
        CHECK(board.fm().totalRegWrites() > 200, "FM chip was not initialized by firmware (writes=%llu)",
              (unsigned long long)board.fm().totalRegWrites());

        // Test 3: Play A4 (MIDI 69) via Keyboard Matrix & verify exact 440 Hz pitch!
        std::printf("\n=== Test 3: Keyboard Matrix Playback & 440 Hz Pitch Calibration ===\n");
        board.setKeyDown(69, true); // A4
        std::vector<float> audioA4;
        runBoardMs(board, 300, &audioA4);
        board.setKeyDown(69, false);
        std::vector<float> releaseBuf;
        runBoardMs(board, 600, &releaseBuf);

        float peak = 0.0f;
        double sumSq = 0.0, dcSum = 0.0;
        bool finite = true;
        for (float s : audioA4) {
            if (!std::isfinite(s)) finite = false;
            peak = std::max(peak, std::fabs(s));
            sumSq += double(s) * s;
            dcSum += s;
        }
        const double rms = std::sqrt(sumSq / std::max<size_t>(1, audioA4.size()));
        const double dc  = dcSum / std::max<size_t>(1, audioA4.size());
        // Measure steady-state segment (skip first 80 ms attack)
        const size_t skip = static_cast<size_t>(YM3420Fm::kSampleRateHz * 0.08);
        std::vector<float> steady(audioA4.begin() + std::min(skip, audioA4.size()), audioA4.end());
        const double freqHz = measureDominantFreq(steady, YM3420Fm::kSampleRateHz, 420.0, 460.0, 0.25);

        float tailPeak = 0.0f;
        const size_t tailStart = releaseBuf.size() * 3 / 4;
        for (size_t i = tailStart; i < releaseBuf.size(); ++i) {
            tailPeak = std::max(tailPeak, std::fabs(releaseBuf[i]));
        }

        std::printf("  A4 Keyboard Note: peak=%.4f rms=%.4f dc=%.6f freq=%.2f Hz keyOns=%llu tailPeak=%.5f\n",
                    peak, rms, dc, freqHz, (unsigned long long)board.fm().totalKeyOns(), tailPeak);
        CHECK(finite, "Non-finite samples in A4 audio!");
        CHECK(peak > 0.05f && peak <= 1.0f, "Unexpected A4 peak level: %.4f", peak);
        CHECK(rms > 0.01f, "A4 audio too quiet (rms=%.5f)", rms);
        CHECK(std::fabs(freqHz - 440.0) < 3.0, "A4 pitch off-tune! Expected ~440 Hz, got %.2f Hz", freqHz);
        CHECK(tailPeak < peak * 0.15f, "Note did not release cleanly (tailPeak=%.5f vs peak=%.5f)", tailPeak, peak);

        // Test 4: MIDI UART Note On/Off + Program Change + Resampler @ 44.1 kHz
        std::printf("\n=== Test 4: MIDI UART Input & 44.1 kHz Resampler ===\n");
        const uint8_t midiSeq[] = { 0xC0, 0x03, 0x90, 0x3C, 0x64, 0x90, 0x40, 0x64, 0x90, 0x43, 0x64 }; // Prog 03 (Piano 1) + C4/E4/G4
        board.sendMidiBytes(midiSeq, sizeof(midiSeq));
        std::vector<float> outL(44100 / 2, 0.0f), outR(44100 / 2, 0.0f);
        board.renderAudio(outL.data(), outR.data(), static_cast<int>(outL.size()), 44100.0);
        float midiPeak = 0.0f;
        bool midiFinite = true;
        for (size_t i = 0; i < outL.size(); ++i) {
            if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) midiFinite = false;
            midiPeak = std::max(midiPeak, std::max(std::fabs(outL[i]), std::fabs(outR[i])));
        }
        // Check MIDI TX active sensing or note echo
        int txCount = 0;
        uint8_t txByte = 0;
        while (board.popMidiTxByte(txByte)) ++txCount;

        std::printf("  MIDI Piano Chord @ 44.1kHz: peak=%.4f voice=%d midiTxBytes=%d\n",
                    midiPeak, board.currentVoiceNumber(), txCount);
        CHECK(midiFinite, "Non-finite samples at 44.1 kHz!");
        CHECK(midiPeak > 0.05f, "MIDI UART chord produced no audio (peak=%.5f)", midiPeak);

        // Release chord
        const uint8_t midiOff[] = { 0x80, 0x3C, 0x00, 0x80, 0x40, 0x00, 0x80, 0x43, 0x00 };
        board.sendMidiBytes(midiOff, sizeof(midiOff));
        runBoardMs(board, 300);

        if (doProbe) {
            probeAllButtons(pgm, wave);
        }
        if (doFull) {
            runFullVerification(pgm, wave);
        }

        // Regression checks: trailing 12-bit RYP7 sample, hostRateHz<=0 guard, DT2, egReverb, 26kHz->44.1kHz filter
        CHECK(board.ryp7().decodedWave(0).size() == 1311, "RYP7 wave 00 must decode 1311 frames (got %zu)", board.ryp7().decodedWave(0).size());
        {
            YM3419Ryp7 ryp;
            float zl = 1.0f, zr = 1.0f;
            ryp.stepSample(0.0, zl, zr);
            CHECK(std::isfinite(zl) && std::isfinite(zr) && zl == 0.0f && zr == 0.0f, "RYP7 hostRateHz=0 guard");
        }
        {
            auto setup = [](YM3420Fm& fm, bool dt2, bool rev) {
                fm.writeReg(0x20, 0x40);
                fm.writeReg(0x40, 0x01); fm.writeReg(0x60, 0x7F); fm.writeReg(0x80, 0x3F);
                fm.writeReg(0x48, 0x01); fm.writeReg(0x68, rev ? 0x80 : 0x00); fm.writeReg(0x88, 0x3F);
                fm.writeReg(0xA8, dt2 ? 0x40 : 0x00); fm.writeReg(0xE8, 0x08);
                fm.writeReg(0x28, (4027 >> 6) & 0x1F); fm.writeReg(0x30, 4027 & 0x3F);
                fm.writeReg(0x38, (((4027 >> 11) & 3) << 5) | (4 << 2));
                fm.writeReg(0x08, 0x18);
            };
            auto zcFreq = [](YM3420Fm& fm) {
                std::vector<float> b(16000);
                float r = 0;
                for (auto& s : b) fm.stepSample(s, r);
                std::vector<double> z;
                for (size_t i = 2000; i < b.size(); ++i)
                    if (b[i - 1] <= 0.0f && b[i] > 0.0f) z.push_back((i - 1) - b[i - 1] / (b[i] - b[i - 1]));
                return z.size() >= 4 ? YM3420Fm::kSampleRateHz * (z.size() - 1) / (z.back() - z.front()) : 0.0;
            };
            YM3420Fm f0, fDt;
            setup(f0, false, false); setup(fDt, true, false);
            const double ct = 1200.0 * std::log2(zcFreq(fDt) / std::max(1.0, zcFreq(f0)));
            CHECK(std::fabs(ct - 600.0) < 2.0, "YM3420 DT2 must shift +600 ct (got %.2f)", ct);

            YM3420Fm fDry, fRev;
            setup(fDry, false, false); setup(fRev, false, true);
            float l = 0, r = 0;
            for (int i = 0; i < 4000; ++i) { fDry.stepSample(l, r); fRev.stepSample(l, r); }
            fDry.writeReg(0x08, 0x00); fRev.writeReg(0x08, 0x00);
            for (int i = 0; i < 28645; ++i) { fDry.stepSample(l, r); fRev.stepSample(l, r); }
            float pDry = 0.0f, pRev = 0.0f;
            for (int i = 0; i < 2000; ++i) {
                fDry.stepSample(l, r); pDry = std::max(pDry, std::fabs(l));
                fRev.stepSample(l, r); pRev = std::max(pRev, std::fabs(l));
            }
            CHECK(pDry < 0.005f && pRev > pDry * 3.0f, "YM3420 egReverb tail (dry=%.5f rev=%.5f)", pDry, pRev);
        }
        {
            // Regression: WDC 65C02 BCD ADC V flag reflects post-low-nibble-adjust sum (0x00+0x79+1 -> 0x80, V=1)
            struct FlatBus : pss480::Bus65C02 {
                std::array<uint8_t, 65536> m{};
                uint8_t read(uint16_t a) override { return m[a]; }
                void write(uint16_t a, uint8_t v) override { m[a] = v; }
            } fb;
            fb.m[0x2000] = 0x69; fb.m[0x2001] = 0x79;
            pss480::Cpu65C02 cpu;
            cpu.A = 0x00; cpu.P = pss480::Cpu65C02::FLAG_U | pss480::Cpu65C02::FLAG_D | pss480::Cpu65C02::FLAG_C;
            cpu.PC = 0x2000;
            cpu.step(fb);
            CHECK(cpu.A == 0x80 && (cpu.P & pss480::Cpu65C02::FLAG_V) != 0, "65C02 BCD ADC sets V from intermediate sum");
        }
    }

    std::printf("\n=== Summary: %d failure(s) ===\n", gFailures);
    return gFailures ? 1 : 0;
}
