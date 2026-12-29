# OpenAM-PSS480

Hardware-level emulator of the 1988 PSS-480 and PSS-580 Music Station, packaged as a VST3, AU, CLAP, LV2, and Standalone instrument plugin with JUCE 8. It runs the original 256 KB 65C02 firmware ROM (`XE418C00`) and 128 KB RYP-7 percussion wave ROM (`XE402A0`) on a cycle-stepped hardware motherboard combining the YM3420 ("OPU") 65C02 + 2-op FM tone generator, YM3419 ("RYP7") PCM drum rompler, external gate array (`IC5`), and Stereo Symphonic BBD chorus.

![OpenAM-PSS480 front panel running Voice 00 Synth Brass with Stereo Symphonic](docs/screenshots/preview.png)

[Install plugins with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Bring your own ROM

No proprietary firmware or wave ROM binaries are included in this repository. Supply your own legally dumped PSS-480 / PSS-580 Program and Wave ROMs (or a `.zip` archive containing both):

| File | Description | Size |
|---|---|---|
| `pss480_pss580_pgm_xe418c00.bin` | Program, Voice, and Style ROM (`IC4`, `XE418C00`) | 262,144 bytes (256 KB) |
| `pss480_pss580_wave_xe402a0.bin` | RYP-7 PCM Drum Wave ROM (`IC3`, `XE402A0`) | 131,072 bytes (128 KB) |
| `pss480_pss580.zip` (alternative) | ZIP archive containing both binaries above | Both ROMs |

On startup, OpenAM-PSS480 automatically searches:

1. `<Documents>/OpenAM-PSS480/ROMs/` (and legacy `<Documents>/OpenPSS480/ROMs/`)
2. `<Downloads>/`
3. The plugin/executable directory
4. The current working directory

You can also click **LOAD ROM** in the top bar or drag and drop a `.zip`, `.bin`, or `.syx` file directly onto the plugin window.

## Bundled patch banks

OpenAM-PSS480 ships with **`Alan M Bank A`** (`presets/Alan_M_PSS480_Bank_A.syx`, 100 2-operator FM voices translated from Alan Marcero's SH-01A, Slim Phatty, Prophet '08, NL2X, and JP-08 banks) loaded as the default bank on startup, while keeping all 100 factory voices selectable in the Patch Browser alongside external `.syx`, `.mid`, and `.zip` banks.

## Emulated hardware architecture

| Subsystem | Original silicon | Emulation details |
|---|---|---|
| Main CPU | WDC 65C02 inside `YM3420` ("OPU") (`src/hw/Cpu65C02.h/.cpp`) | Runs at `1.375 MHz` (`5.5 MHz / 4`, 24 CPU cycles per native FM sample), executing the unmodified `XE418C00` firmware with zero illegal opcodes and zero unmapped bus accesses. |
| FM sound engine | Dual stacked `YM3420` ("OPU") 24-voice (2x12), 2-operator FM (`src/hw/YM3420Fm.h/.cpp`) | Clocked at `57,291.6667 Hz` (`5.5 MHz / 96`) with 256-entry `logsin`/`exp` tables, 23-bit phase accumulators, all 4 `SIN TBL` waveforms (`Sine`, `Squared Sine`, `Half Sine`, `Squared Half Sine`), 6-bit envelope rates, modulator feedback (`0-7`), global LFO (`PMS`/`AMS`/`AME`), and 4 programmable hardware timers (`28.65 kHz`). The secondary board steps on demand only while holding notes, sounding tails, or syncing state. |
| PCM drum engine | `YM3419` ("RYP7") 8-channel PCM rompler (`src/hw/YM3419Ryp7.h/.cpp`) | Decodes the 128 KB `XE402A0` Wave ROM directly (12-bit packed and 8-bit linear PCM, full/half-speed playback, 5-bit attenuation, 3-bit stereo pan) across all 11 percussion instruments. |
| Gate array, chorus, and memory | External Gate Array (`IC5`) + BBD Chorus + 8 KB SRAM (`src/hw/PSS480Board.h/.cpp`) | 16-bank ROM switcher, 10x8 front-panel button matrix, 11x8 keyboard + data-entry matrix, 12 display/LED latches driving slanted red 7-segment displays, Stereo Symphonic BBD chorus switched directly by `$031B` bit 0, 8 KB battery-backed CMOS SRAM persisted in DAW state, and 4-point cubic Hermite resampling to any host sample rate. |

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the reverse-engineered 65C02 memory map, YM3420 FM register table, YM3419 RYP7 wave format, and front-panel matrix wiring.

## Front panel and screenshots

- Authentic 1988 PSS-480 "Music Station" front panel in matte charcoal ABS, wide horizontal louvered stereo speaker grilles, smoked piano-black glass fascia, color-coded tactile bar switches (mint-teal `VOICE`, warm-gold `STYLE`/`INTRO/FILL`/`DEMO`, coral-red `START/STOP`/`STORE`, cool-grey `AUTO ACCOMPANIMENT`/`SYNC BREAK`/`BANKS`), and grooved horizontal `ANALOG LPF`, `MASTER VOL`, `FM LEVEL`, and `DRUM LEVEL` slide controls.
- Slanted red 3-digit Tempo/Digital Synth and 2-digit Voice/Style 7-segment LEDs paired with clickable catalog readouts (100 factory FM voices, 5 User Synth Banks, 100 Rhythm styles), live mint-teal oscilloscope, real-time 2-op FM signal flow (`OP1 MOD -> OP2 CAR`) with 24-voice polyphony bar, and 11-pad RYP7 PCM drum monitor.
- Recessed serrated **Modulation** (`CC 1`) wheel beside a playable 49-key (`C2-C6`) vintage ivory keybed with mouse glissando, QWERTY playback (`Z-M`, `Q-I`, `[`/`]` octave shift), bidirectional MIDI UART I/O, and dual-color key tracking (played/DAW notes vs live YM3420 FM notes). The panel has no pitch bend wheel: the PSS-480 has none, and the firmware ignores pitch bend in its default MIDI mode 00. The Pitch Bend Wheel host parameter stays so saved sessions load.

Digital Synthesizer edit mode (`Voice 73 Classic Guitar`, `6.07 F.B. LEVEL`, Vibrato + Sustain + Symphonic):

![OpenAM-PSS480 Digital Synthesizer edit mode](docs/screenshots/pss480-synth-edit.png)

Built-in 1988 Demo Song and RYP7 stereo PCM drums live (`124 BPM`, `KICK` + `CHH` active, live FM keyboard tracking):

![OpenAM-PSS480 rhythm and demo song live](docs/screenshots/pss480-rhythm-live.png)

## Building from source

Requires CMake 3.22+ and a C11/C++17 compiler. Formats default to VST3, CLAP and Standalone, plus AU on macOS and LV2 on Linux. Override the JUCE formats with `-DPSS480_FORMATS=...`; turn off CLAP with `-DOPENAM_BUILD_CLAP=OFF`. JUCE 8.0.9 is fetched from GitHub unless `-DPSS480_JUCE_DIR=/path/to/JUCE` is set.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

On Windows with LLVM `clang-cl`, Ninja, and `xwin`:

```powershell
.\build.ps1
```

Outputs are written under `build/OpenPSS480_artefacts/Release/` (`VST3/OpenAM-PSS480.vst3`, `CLAP/OpenAM-PSS480.clap`, `AU/OpenAM-PSS480.component` on macOS, `LV2/OpenAM-PSS480.lv2` on Linux, and `Standalone/OpenAM-PSS480`).

### Running verification tests

```bash
# 10-stage hardware verification (65C02, ROM boot, 440 Hz tuning, 100 voices, RYP7 drums,
# Demo Song, Synth edit + STORE to Bank 1, Stereo Symphonic, Transpose, SRAM persistence)
./build/pss480_tests /path/to/pgm_xe418c00.bin /path/to/wave_xe402a0.bin --full-verify

# Validate compiled VST3 bundle in a JUCE VST3 host (44.1 kHz & 48 kHz + state + editor)
./build/OpenPSS480Shot_artefacts/Release/OpenPSS480Shot --validate-vst3 ./build/OpenPSS480_artefacts/Release/VST3/OpenAM-PSS480.vst3
```

## License

Distributed under the **GNU Affero General Public License v3.0 (AGPL-3.0)** — see [LICENSE](LICENSE) and [THIRD_PARTY.md](THIRD_PARTY.md). Bundled UI fonts under `fonts/` are licensed under the SIL Open Font License 1.1 (`fonts/OFL-*.txt`).
