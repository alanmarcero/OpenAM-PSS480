# Yamaha PSS-480 / PSS-580 Hardware Architecture

`OpenPSS480` is a cycle-stepped, hardware-level motherboard emulator of the 1988 **Yamaha PortaSound PSS-480 / PSS-580** ("Music Station"), executing the unmodified 256 KB 65C02 firmware ROM (`XE418C00`) and decoding the raw 128 KB RYP-7 percussion wave ROM (`XE402A0`) directly in C++17.

## Clock Tree

| Subsystem | Clock Derivation | Frequency |
|---|---|---|
| Master Crystal (XTAL) | Base oscillator | `5,500,000 Hz` |
| WDC 65C02 CPU (inside YM3420 "OPU") | `XTAL / 4` | `1,375,000 Hz` (`24` CPU cycles per FM sample) |
| YM3420 FM Tone Generator | `XTAL / 96` | `57,291.6667 Hz` |
| YM3420 Programmable Timers (0–3) | `XTAL / 192` | `28,645.8333 Hz` (1 tick / 2 FM samples) |
| YM3419 ("RYP7") PCM Drum Clock | Full / Half speed | `~23,871.5 Hz` / `~11,935.8 Hz` |
| MIDI UART | Standard MIDI | `31,250 baud` (~18.33 FM samples / byte) |

## 65C02 Memory Map

| Address Range | Size | Hardware Function |
|---|---|---|
| `$0000 – $01FF` | 512 B | Internal YM3420 Zero-Page & Hardware Stack RAM |
| `$0200 – $02FF` | 256 B | YM3420 ("OPU") 12-Voice 2-Op FM Synth & 4 Programmable Timers |
| `$0300 – $0328` | 41 B | YM3420 Internal GPIO, Active-LOW Keyboard Matrix, Stereo Symphonic Relay (`$031B`), MIDI UART (`$0320–$0328`) |
| `$1000 – $1002` | 3 B | YM3419 ("RYP7") 8-Channel PCM Drum Rompler |
| `$1800 – $1813` | 20 B | External Gate Array (`IC5`): 16-Bank ROM Switcher (`$1800`), Active-HIGH Panel Button Matrix (`$1801–$1802`), 12 Display/LED Latches (`$1803–$180E`), ADC (`$1810`), Low-Battery Sense (`$1811`) |
| `$2000 – $3FFF` | 8 KB | External Battery-Backed CMOS SRAM (firmware state, 5 User Synth Banks, 5 Song Memory tracks) |
| `$4000 – $7FFF` | 16 KB | Banked ROM Window into 256 KB Program ROM (`XE418C00`, banks `0..15`, default code bank `2`) |
| `$8000 – $FFFF` | 32 KB | Fixed Program ROM (`0x00000 – 0x07FFF`; vectors: NMI `$FA15`, RESET `$F997`, IRQ `$EF30`) |

## YM3420 ("OPU") FM Register Layout (`$0200 – $02FF`)

The YM3420 implements **12 voices** arranged as **6 voice pairs** (`pair = reg & 0x07` for `0..5`), each voice consisting of a **Modulator (OP1)** and **Carrier (OP2)**:

- `$0200` (R): Status register (bit 7 = BUSY, bits `3:0` = Timer 0..3 IRQ flags).
- `$0208` (W): Key-On / Key-Off (`bits 2:0` = pair `0..5`, `bit 3` = odd/even voice, `bits 5:4` = OP1/OP2 Key-On).
- `$020A / $020B` (W): Timer reload high/low latch (`$020C..$020F` = Timer `0..3` load/run/IRQ control).
- `$0216 / $0217 / $021E` (W): Global LFO frequency, AMD/PMD depth, and LFO waveform.
- `$0218 – $023D` (W): Per-voice registers (`$18` FB/Out, `$20` F-Num hi, `$28` F-Num lo, `$30` Block, `$38` PMS/AMS; bit 7 selects odd vs even voice in the pair).
- `$0240 – $02FD` (W): Per-operator registers (`+0x00` even Mod, `+0x08` even Car, `+0x10` odd Mod, `+0x18` odd Car):
  - `$40`: `DT1` (4-bit signed) / `MUL` (4-bit)
  - `$60`: `TL` (7-bit Total Level, `0.75 dB/step`)
  - `$80`: `KS` (2-bit Key Scale) / `AR` (6-bit Attack Rate)
  - `$A0`: `AME` / `D1R` (6-bit Decay 1 Rate)
  - `$C0`: `SIN TBL` (2-bit waveform: Sine, Squared Sine, Half Sine, Squared Half Sine) / `D2R` (6-bit Decay 2 Rate)
  - `$E0`: `D1L` (4-bit Sustain Level) / `RR` (4-bit Release Rate)

## YM3419 ("RYP7") PCM Percussion Rompler (`$1000 – $1002`)

- `$1001` (W): `(pan3 << 5) | atten5` (3-bit stereo pan, 5-bit attenuation).
- `$1002` (W): `(halfSpeed << 6) | waveIndex` (11 percussion instruments in `XE402A0`).
- `$1000` (W): Channel trigger (`ch = val & 0x07`, bit 4 = key-on).
- Wave ROM (`XE402A0`, 128 KB) begins with 12 little-endian `uint16` pointers: `byteAddr = (ptr & 0xFFFE) * 8 + 1`, where `ptr & 1` selects 8-bit linear PCM (`1`) vs 12-bit packed PCM (`0`).

## Display Latches & Switch Matrices

- **7-Segment LEDs (`$1803 – $1809`, `L0..L6`):** Standard `a..g` in bits `0..6`.
  - `L1, L0`: 2-digit Voice/Rhythm display (`L1 bit 7` = `VOICE` LED, `L0 bit 7` = `RHYTHM` LED).
  - `L6, L5, L4`: 3-digit Tempo / Digital Synth / System display (`L6 bit 7` = decimal point).
- **Status LED Banks (`$180A – $180E`, `L7..L11`):**
  - `L8` bits `5, 6, 7`: Auto Bass Chord (`OFF`, `Single Finger`, `Fingered`).
  - `L10` bits `0..5`: Digital Effects (`Vibrato`, `Sustain`, `Duet`, `Portamento`, `Stereo Symphonic`, `Harmony`).
  - `L11` bit `2`: Accompaniment ON/OFF.
- **49-Key Keyboard + Data Entry Matrix (`$0319 / $031A -> $0318`, active-LOW):**
  - Keys C2 (36) – C6 (84): `row = (96 - note) / 6`, `col = (96 - note) % 6`.
  - `UP (+)`: Row 10, Col 6; `DOWN (-)`: Row 10, Col 7; `RESET`: both simultaneously.
- **Analog Stereo Symphonic Chorus:** Hardware BBD relay driven directly by YM3420 port `$031B` bit 0.
