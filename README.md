# OpenPSS480

**Hardware-level emulator of the 1988 Yamaha PortaSound PSS-480 / PSS-580 "Music Station"** — running the genuine 256 KB 65C02 firmware ROM (`XE418C00`) and 128 KB RYP-7 percussion wave ROM (`XE402A0`) as a Windows Standalone `.exe` and `.vst3` instrument plugin.

![OpenPSS480 Front Panel — Voice 00 Synth Brass with Stereo Symphonic](docs/screenshots/pss480-hero.png)

## Highlights

- **Cycle-Stepped Hardware Motherboard (`pss480_core`, zero external DSP dependencies):**
  - **WDC 65C02 CPU** inside Yamaha **YM3420 ("OPU")** running at `5.5 MHz / 4 = 1.375 MHz` (`24` CPU cycles per native FM sample) executing the unmodified Yamaha firmware ROM with zero illegal opcodes and zero unmapped bus accesses.
  - **YM3420 ("OPU") 12-Voice, 2-Operator FM Tone Generator** clocked at `5.5 MHz / 96 = 57,291.6667 Hz` with authentic Yamaha 256-entry `logsin`/`exp` lookup tables, 23-bit phase accumulators, all 4 `SIN TBL` waveforms (Sine, Squared Sine, Half Sine, Squared Half Sine), 6-bit envelope rates, modulator feedback (`0–7`), global LFO (`PMS`/`AMS`/`AME`), and 4 programmable hardware timers (`28.65 kHz`).
  - **YM3419 ("RYP7") 8-Channel PCM Drum Rompler** decoding the raw 128 KB `XE402A0` Wave ROM directly (both 12-bit packed and 8-bit linear PCM, full/half-speed playback, 5-bit attenuation, and 3-bit stereo pan) for all 11 percussion instruments.
  - **External Gate Array (`IC5`) & Analog Output Stage:** 16-bank ROM switcher, 10×8 front-panel button matrix, 11×8 keyboard + data-entry matrix, 12 display/LED latches driving authentic slanted red 7-segment LEDs, hardware **Stereo Symphonic** BBD chorus switched directly by `$031B` bit 0, 8 KB battery-backed CMOS SRAM persisted in DAW project state, and 4-point cubic Hermite resampling to any DAW sample rate.
- **Full 1988 Front-Panel & Studio Telemetry UI:**
  - Authentic 2-digit Voice/Rhythm and 3-digit Tempo/Digital Synth red 7-segment LEDs + full catalog name readout for all **100 factory FM voices**, **5 User Synth Banks**, and **100 Rhythm styles**.
  - Live phosphor-cyan oscilloscope, real-time **2-Op FM Signal Flow** (`OP1 MOD -> OP2 CAR`) with live operator waveform previews and envelope bars, 12-voice FM polyphony bar, and 11-pad **RYP7 PCM Drum Monitor**.
  - Playable 49-key (`C2–C6`) mini-keyboard with mouse glissando, computer QWERTY keyboard support (`Z–M`, `Q–I`, `[`/`]` octave shift), bidirectional MIDI UART I/O, and dual-color key visualization (played/DAW notes vs live YM3420 FM notes from Demo/Accompaniment).

## Screenshots

### Digital Synthesizer Edit Mode (`Voice 73 — Synth Brass 2`, `6.07 WAVE/FB`, Vibrato + Sustain + Symphonic)
![OpenPSS480 Digital Synthesizer Edit Mode](docs/screenshots/pss480-synth-edit.png)

### Built-In 1988 Demo Song & RYP7 Stereo PCM Drums Live (`124 BPM`, `RIM` + `CHH` firing, live FM keyboard tracking)
![OpenPSS480 Rhythm & Demo Song Live](docs/screenshots/pss480-rhythm-live.png)

## ROM Setup (Bring Your Own ROM)

No copyrighted Yamaha firmware or wave ROM binaries are included in this repository. To run `OpenPSS480`, supply your own Yamaha PSS-480 / PSS-580 ROM dump:

- **Program ROM (`IC4`, 262,144 bytes):** `yamaha_pss480_pss580_pgm_xe418c00.bin`
- **Wave ROM (`IC3`, 131,072 bytes):** `yamaha_pss480_pss580_wave_xe402a0.bin`
- Or a single `.zip` archive containing both `.bin` files (e.g., `yamaha_pss480_pss580.zip`).

**Auto-Discovery:** Place the `.zip` or `.bin` files in any of the following locations and `OpenPSS480` will load and warm-boot them automatically on startup:
1. `Documents\OpenPSS480\ROMs\`
2. `Downloads\`
3. Next to `OpenPSS480.exe` / `OpenPSS480.vst3`

You can also click **LOAD ROM** or **drag and drop** a `.zip`, `.bin`, or `.syx` file directly onto the plugin window.

## Building from Source (Windows)

Requirements: CMake 3.22+, Ninja, LLVM/Clang (`clang-cl`) or MSVC C++17 toolchain, and JUCE 8.0.9 (auto-fetched via CMake `FetchContent` or pointed to locally via `PSS480_JUCE_DIR`).

```powershell
# Build Standalone (.exe), VST3 (.vst3), hardware test suite, and screenshot/validator tool
.\build.ps1
```

Build outputs:
- **Standalone:** `build\OpenPSS480_artefacts\Release\Standalone\OpenPSS480.exe`
- **VST3 Plugin:** `build\OpenPSS480_artefacts\Release\VST3\OpenPSS480.vst3`
- **Hardware Verification Runner:** `build\pss480_tests.exe`
- **VST3 Host Validator & Screenshot Tool:** `build\OpenPSS480Shot_artefacts\Release\OpenPSS480Shot.exe`

### Running Verification Tests

```powershell
# Run full 10-stage hardware verification (65C02, real ROM boot, 440 Hz tuning, 100-voice sweep,
# RYP7 drums, 1988 Demo Song, Synth edit + STORE to Bank 1, Stereo Symphonic, Transpose, SRAM persistence)
.\build\pss480_tests.exe <path\to\pgm_xe418c00.bin> <path\to\wave_xe402a0.bin> --full-verify

# Validate compiled VST3 bundle in a real JUCE VST3 host (44.1 kHz & 48 kHz audio + DAW state + editor)
.\build\OpenPSS480Shot_artefacts\Release\OpenPSS480Shot.exe --validate-vst3 .\build\OpenPSS480_artefacts\Release\VST3\OpenPSS480.vst3
```

## Architecture Documentation

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the complete reverse-engineered 65C02 memory map, YM3420 FM register table, YM3419 RYP7 wave decoding format, and front-panel matrix mapping.

## License

`OpenPSS480` source code is licensed under the **Mozilla Public License 2.0 (MPL-2.0)** — see [LICENSE](LICENSE). Yamaha, PortaSound, and PSS-480 are trademarks of Yamaha Corporation; this project is an independent preservation and emulation effort.
