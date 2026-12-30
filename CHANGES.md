# OpenAM-PSS480 changes

## 1.2.13
- Add top-level MIDI Learn / MIDI Unlearn items to every parameter right-click menu, an in-editor MIDI Learn status and confirmation banner (Esc or click to cancel), and friendly parameter names in the hover info bar while learning.
- Route MIDI Learn and mapped CCs ahead of inverted Sustain (CC 64) with immediate parameter application while ignoring Channel Mode Messages (CC 120-127) during MIDI Learn.

## 1.2.12
- Switched Windows builds to `ClangCL` (`/O2 /clang:-O3`), added `65C02` direct zero-page/stack/SRAM/banked-ROM fast-memory paths across both boards, and excluded blinking rhythm LEDs from the UI state hash so 30 Hz editor ticks do not lock `boardMutex_` on every beat.

## 1.2.11
- Added the plugin version (`v1.2.11`) to the bottom-right corner of `HoverInfoBar`, clear of hover readouts and the window resize grip.

## 1.2.10
- Raised FM polyphony to 24 voices by stacking a second on-demand `PSS480Board` (2x12 YM3420 FM voices) enabled by default, with per-channel least-busy / round-robin Note On routing, exact `(channel, note)` Note Off ownership, control/voice/SysEx/effect mirroring, and idle CPU gating so single-voice output and idle CPU match a single board.
- Updated the front-panel FM polyphony bar and FM editor overlay to display all 24 voices (2x12), and excluded `python` / `python3*` / `pythonw` helper processes from `LastSessionState` persistence.
- Added a Windows CI assertion verifying the compiled `Contents/x86_64-win/*.vst3` binary exists and is non-empty before `pluginval` and packaging.

## 1.2.9
- Replaced fixed 60 ms panel button pulses with continuous momentary hold tracking plus a `PORTA` hold latch so `INTRO/FILL` repeat and `PORTAMENTO + VALUE` speed adjustment work with a mouse.
- Added a right-click MIDI CC and Value menu on the mod wheel, live `HoverInfoBar` readouts across wheels and panel controls, and refreshed full-frame `1320x768` screenshots.
- Direct value entry parses formatted parameter text, popup menus anchor to their target controls, and resetting to default clears active MIDI CC overrides.

## 1.2.8
- Reserve a 16 MB stack for OpenPSS480Shot on MSVC so UI and ROM-search suite checks run without overflowing the default 1 MB Windows stack.

## 1.2.7
- Headless UI verification runs against an isolated scratch home directory during tests.

## 1.2.6
- The EFFECT buttons that switch REVERB and DUET carry those names. They read DUET and HARMONY.
- RHYTHM CONTROL reads SYNC START / ENDING and INTRO/FILL 1, 2 and 3. The third INTRO/FILL button read ENDING, but it starts an intro or plays a fill in; the ending comes from SYNC START while the rhythm plays.
- Parameters 4/5 and 6 read FREQUENCY and F.B. LEVEL on the panel, in the display readout and in the FM editor. They read SPECTRUM and WAVE.
- The MIDI buttons read MIDI MODE and TRANSMIT CH. They read MIDI CH and MIDI CTL, and MIDI CH followed by + selects MIDI mode 99, in which the keyboard makes no sound. The display readout names b, C, d and E as MELODY VOLUME, MIDI MODE, RECEIVE CH FILTER and TRANSMIT CHANNEL.
- The TUNING and TRANSMIT CH indicators light while their parameter is selected, and the display readout names them. They stayed dark, and the readout said DIGITAL SYNTH EDIT.
- The button labeled ACCOMP ON / OFF reads SYNC BREAK, on a light-grey cap. It switches SYNCHRO BREAK, which stops the rhythm while the percussion keys play; it never switched the accompaniment.
- The percussion key names sit over the keys that play them: RIM, SNR, CHH, OHH, CRASH and RIDE over E5 to C6. RIM sat over D5, a melody key, and three other keys carried the names of other drums.
- The drum monitor names each pad by the drum the firmware plays on it: KICK, SNR, RIM, CHH, OHH, RIDE, CRASH, TOM H and TOM L. A bass drum lit RIM, a rim shot lit COWB, a crash cymbal lit CLAP, TOM LOW lit KICK and TOM HI lit TOM L. The pads for the two waves the firmware never plays read WAVE 6 and WAVE 7.
- The panel's printed graphics (logo, chip line and section headers) render at the display's pixel scale, so they stay sharp at editor scales above 100% and on high-density displays.
- Right-click and Alt-click on a toolbar button or the master volume do nothing. Before, they ran the button, moved the volume to the pointer or reset it to 0 dB.
- The README and the screenshots show the corrected labels.

## 1.2.5
- With no ROM installed, the plugin opens at once. It searches the documented ROM folders without walking their subfolders (it took 28.9 s with a large working folder). A ROM inside a subfolder of those folders no longer loads.
- The mod wheel sends CC 1 only for a new value, at most every 10 ms, and host CC 1 goes through the same gate, so a mod wheel ramp no longer mutes the held note.
- Export SYX writes the 72-byte voice packet that the importer reads (it wrote a 39-byte packet).
- SysEx files up to 32 KB load whole, and larger files are refused. The bundled bank lost its last 3,105 bytes and still reported success.
- The panel no longer draws a pitch bend wheel, which the hardware lacks and the firmware ignores.
- Voice 58, voices 65 to 99 and the style names match the Owner's Manual.
- A centred pitch bend reads 0% instead of -0%.
- The FM and drum levels ramp like the master level, so level changes no longer click.
- MIDI that the host sends in an empty (zero-sample) block is kept.
- The plugin reports a 138 s tail, which covers release rate 0, so offline bounces keep the whole release.
- The SoftClip limiter passes audio below 0.70 of its ceiling unchanged, and the LIM button stays lit only while the limiter is on.
- Switch parameters restore as fully on or off when a session loads.
- The toolbar shows the current voice when the editor opens, and clicks on a menu no longer change the panel control under it.
- Extended Settings no longer shows controls or buttons that the plugin does not use.
- Standalone crash recovery checks the settings file the app writes, and validator runs no longer overwrite the last-session file.
- The README lists the working directory in the ROM search and names the CLAP format, the Guide names the file types the window accepts, and the README images show voice 00.
