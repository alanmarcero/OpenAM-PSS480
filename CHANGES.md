# OpenAM-PSS480 changes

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
