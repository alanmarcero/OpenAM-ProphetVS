# Changelog

## 2.1.1
- Added top-level `MIDI Learn` / `MIDI Unlearn` items to single- and multi-parameter right-click menus across the faceplate, Synth Programmer, Editor Deck, Vector Editor, and Analog Unison strip, with an in-editor MIDI Learn status and confirmation banner (Esc or click to cancel), footer learn readout, and Channel Mode Message (CC 120-127) guards during MIDI Learn.

## 2.1.0
- Added an integrated 3U 19-inch hardware **Synth Programmer for Prophet VS** mounted permanently above the 61-key keybed (`1440 x 1088` default window; `1440 x 1644` with the collapsible Editor Deck expanded):
  - **45 tactile rotary potentiometers** (39 matte-black pots + 6 electric-blue `MOD AMOUNT` pots) with radial LFO waveform icons (`TRI`, `SQR`, `SAW`, `RAMP`, `RND`), `2ND L` (`Mix Envelope` X/Y levels & rates) and `2ND R` (`8-Voice Pan`, `Program Name` characters `1-8`, and `Link Program`) illuminated secondary silkscreen layers.
  - **7 sculpted two-tier pushbuttons** (`2ND L`, `ARP`, `PEEK`, `2ND R`, `PREFS`, `PROGRAM`, and electric-blue `MOD`) plus a central **16x2 character OLED display** with twin-stem electric-blue encoder leader lines and **4 endless rotary encoders** covering paired `Coarse / Fine` oscillator tuning, `Rate 4 / 4A` dual-release stages, `Double Delay / Detune`, `Chorus L/R` mode, `Split Point / Keymode`, all 3 `Envelope Loop / Repeat` groups, 4-page 10-parameter `ARP` editing, all 7 sources x 49 switches in `MOD` routing mode, and non-destructive `PEEK` value inspection.
  - Full 1:1 host automation gesture pairing, double-click reset to default, scroll-wheel stepping, hover tooltips, and unified Right-click / Alt-click menus (`Lock Param`, `CC Assignment`, `Value`) across all 143 synthesis/modulation parameters and 8-character `$1A2F` 5-bit Program Name editing (`$C04E..$C055`).

## 2.0.11
- Switched Windows builds to `ClangCL` (`/O2 /clang:-O3`), added `MC68000` direct ROM/RAM fast-memory pointers, parallelized active multi-board rendering via `MultiBoardPool`, and eliminated `boardMutex_` lock contention in `getProgramName`.

## 2.0.10
- Added a 20 px bottom version footer bar (`v2.0.10`) across both collapsed (`1440 x 708`) and expanded (`1440 x 1264`) views with 26 px right padding to clear the bottom-right resize grip cleanly without overlapping keys, controls, or overlays.

## 2.0.9
- Raised polyphony to 24 voices by stacking 3 heap-allocated 8-voice hardware boards by default (24 Single voices, 12+12 Split voices, 12 Double-layered notes) with per-channel `(channel, note)` ownership tracking, Mono/Unison/Arpeggiator single-board coherence, identical single-voice loudness, and automatic idle sleep on auxiliary boards.
- Excluded `python`, `python3*`, and `pythonw` helper hosts from `LastSessionState` persistence.
- Hardened Windows CI validation to assert a non-empty `Contents/x86_64-win/*.vst3` binary before running `pluginval` and packaging.

## 2.0.8
- Paced state-reload NRPN bursts against the emulated UART ring buffer so restoring >15 edited parameters updates the OS r1.2 LCD cleanly, and clamped Split Point keys `0..36` to `C1`.
- Aligned screenshot LCD text with the active default program, fixed Extended Settings ROM status layout, and widened the `A>B` toolbar button.
- Direct value entry parses formatted parameter values, popup menus anchor to their target controls, and resetting to default clears active MIDI CC overrides.

## 2.0.7

- Hovering over any panel switch, performance control, utility button, unison control or editor-deck parameter shows its name. Before, none of the 221 controls showed hover text.

## 2.0.6

- In ROM mode, changing Link Program in Single mode keeps the program and its unsaved edits, and Split and Double use the new value. Before, the change restarted OS r1.2, which reloaded the program and set Link Program back to 00.
- Arp Mode offers NORM, LATCH and EXTND only, as OS r1.2 does. Before, the menu had an unnamed fourth mode, and in ROM mode choosing LATCH set NORMAL and choosing EXTND set AUTO-LATCH. A saved state that holds the fourth mode loads as EXTND.
- Split Point text names keys as the LCD and the manual do: MIDI 36 reads C1 and MIDI 60 reads C3. Before, the editor deck and host text read one octave higher than the LCD. Saved states and automation keep the same key.
- In the Vector Editor, a right-click or Alt-click on Close leaves the editor open, as on the other controls. Before, either click closed the editor.

## 2.0.5

- In ROM mode, fast host automation or mapped MIDI CC changes do not delay notes and note-offs. OS r1.2 receives the newest value once it has read the previous one. Before, 200 Osc A Wave changes in 2 s delayed the next note-off by about 4 s.
- In ROM mode, a fast editor knob drag does not delay notes and note-offs. Before, a 2 s drag of the Osc A Wave knob delayed the next note-off by 3.3 s.

## 2.0.4

### Fixed
- In ROM mode, edits from the host, the editor and automation lanes change the sound at once. Before, OS r1.2 ignored them until the program was loaded again.
- The plugin reports a 716 s tail, which covers the slowest amp release, so offline bounces keep the whole release.
- A note-off that the host sends in an empty (zero-sample) block now ends the note.
- Voice panning follows the CEM3379 linear pan law, so a centered voice is no longer 3 dB louder than a hard-panned one.
- The SoftClip limiter passes audio below 0.70 of its ceiling unchanged.
- Right-clicking a Vector Editor mix point opens the parameter menu instead of dragging the point, and the wave sliders have the menu too.
- The ANALOG unison menu has Lock, CC Assignment and Value items like the other controls.
- Split Point shows and sets the stored MIDI key over 0..127, so factory splits read correctly and splits above middle C can be set. Host automation of Split Point maps to different keys than before.
- LFO shape and arpeggiator value labels use the OS r1.2 LCD names.
- Switch parameters such as Unison restore as fully on or off when a session loads.
- Extended Settings no longer shows settings and tuning buttons that ProphetVS does not use.
- Standalone crash recovery checks the settings file the app writes, and validator runs no longer overwrite the last-session file.
- The Guide tab, the preset docs and the README match the plugin: cold-boot bank names, the Alan M files, and no dead build option.

## 2.0.3

### Added & Fixed
- Added Analog Unison ensemble strip with front-panel controls and removed manufacturer brand names across UI and docs.
- Smoothed `CEM3379` VCA release RC and master noise-gate turn-off fade for clean fade-out to silence.

## 2.0.2

### Added
- Added Alan M Bank A (100 programs and 32 user waves) as the cold-boot Internal bank; the factory banks stay selectable.
- Added external bank sources, zip scanning, sorting, an init filter and MIDI bank select to the patch bank manager.
- Added app icons for the Windows and macOS builds.

### Fixed
- Fixed the `CEM3379` ZDF `(1-G)` scaling, clamped the Pade tanh, switched the I-625 resampler to boxcar/cubic, and moved the chorus filters to 2-pole Butterworth at 9.5 kHz.
- Fixed the master gain clamp, a program-change restore race, the noise LFSR and the reconstruction low-pass filter.
- Held notes now release on CC 120/123, Panic, reset, bypass, scale-lock and channel-filter changes; CC 64 values 0..63 read as pedal up; MIDI from blocks that miss the hardware lock is kept; MIDI In bytes wait while the firmware receive ring is half full.
- Fixed the SafetyLimiter lookahead off-by-one, the PostFxRack sample-rate and allpass bugs, and the reported limiter latency (`zeroLatencyMode` is honored).
- Moved MIDI program-change sync off the audio thread and fixed undo serialization.
- Fixed the Windows, Linux and GCC builds, and CTest detects split v1.2 ROMs.

## 2.0.1

### Fixed
- Preserve `lockMasterSection` and locked `masterVol` across state restore and `applyPatchStateTree()`, drain pending UI commands before applying state trees, fix WAV overwrite, and fix Linux standalone config path.

## 2.0.0

### Picture-Esque 1986 Prophet VS Hardware Redesign
- Complete visual redesign eliminating `v1.0.0` dark UI cards and ahistorical wood cheeks in favor of a 1:1 1986 61-key Prophet VS steel chassis clone (`1440 x 688` collapsed default).
- Folded matte charcoal-black pebble powder-coated steel with fixed-seed deterministic micro-grain, directional 11 o'clock studio shading, twin asymmetric electric-blue horizontal accent bars, all-italic embedded SIL OFL `Archivo` silkscreen with flush-left switch labels, and `OPENAM` faceplate emblem.
- Exact 3-row 51-switch Omron B3J hardware matrix (10 pine-teal `0..9` caps, pine-teal `Cartridge`, vermilion `Store`, and 10 uniform round 3 mm ruby-red LED domes), Vector Joystick (`Waveform Mix`) with upward-tapering brushed-aluminum frustum cone on polished chrome gimbal, stacked `Balance` / `Master Volume` knobs, 7-tick `Data Entry` slider, 5-stage Envelope schematic, far-right `Cartridge Port` + 7x7 `Modulation/Control Routing` matrix, and playable 61-key black-felt keybed with vertical Y-axis velocity and 25-key 1:1 QWERTY map (`C3-C5`).
- Authentic 1986 Pitch Bend and Modulation wheels: smooth semi-gloss solid-black thermoplastic drums with single deep U-shaped concave thumb scoop emerging directly from two narrow rectangular slots cut into the flat matte-black powder-coated steel left cheek block.
- Multi-tier optical bloom FX across the seafoam-aqua 16x2 EL-backlit LCD (`$E400` bit 11 `BKLT EN`), inline 2-digit slanted ruby-crimson 7-segment `Program` display, and 10 round 3 mm ruby-red switch LED domes.

### Collapsible Full Parameter Editor Deck & Unified Controls
- Added collapsible Prophet VS-styled Full Parameter Editor Deck (`1440 x 1244` expanded via top-bar `EDITOR` pill) covering all 143 editable OS r1.2 synthesis and routing parameters (`$C000..$C073`) via verified OS r1.2 reversed-order scaled NRPN (`CC 98 -> CC 99 -> CC 38 -> CC 6`) + APVTS.
- Unified Right-click / Alt-click menu (`Lock Param`, `CC Assignment`, `Value`) with explicit Prophet VS `PopupMenu` LookAndFeel and zero padlock UI clutter.
- Hardened 1:1 host automation gesture pairing, mid-drag teardown safety, hover repaint gating, and pure `classifyDroppedFiles()` drag-and-drop support.

### Pre-Bundled Open-Web Presets & Pure C++17 SysEx Codec
- Added pure C++17 `sysex/ProphetVsSysex.{h,cpp}` codec supporting 169B single programs, 16,405B All-100 program banks, 12,293B All-32 user-wave banks, `$B808` checksums, `.mid` SMF SysEx extraction, and `.zip` archive extraction (16 MB cap).
- Pre-bundled 10 verified open-web Prophet VS banks + paired 32-wave user-wave banks + CC0 1.0 `AKWF` 32-wave bank (`presets/`), seeding Internal NVRAM (`VS Factory Set 1`, `00 ZENNY 1`) and Virtual RAM Cartridge (`VS Factory ROM Cart Set 2`, `00 NEWRHOAD`) on cold boot. Strictly zero EPROM binaries.

### OS r1.2 / SysEx / Hardware Bug Fixes
- Fixed `exportCurrentProgramSysex()` to emit authentic 169-byte MSB-first `F0 01 0A <prog> <164 nibbles> F7` from active Internal or Cartridge memory, plus added 100-program bank and 32-wave bank export.
- Fixed `loadSysexFile()` truncation/stalls and increased `MidiOutFramer` capacity to 32,768 bytes so 16,405B/12,293B dumps never overflow.
- Renamed mislabeled `$E400` bit 11 from front-panel MIDI LED to `lcdBacklightOn()` (`BKLT EN`) with DAW-friendly keep-awake toggle in Extended Settings.
- Fixed incoming host MIDI Pitch Bend / CC 1 / Aftertouch / CC 64 double-driving the 8-bit hardware ADC, fixed CC 64 (`>= 1`) and CC 121 Reset All Controllers handling.
- Fixed raw Work-RAM APVTS oscillator wave writes to emit OS r1.2 scaled NRPN so I-625 Wave RAM reloads immediately on live ROMs.
- Fixed Cartridge-blind board helpers, no-ROM `"AAAAAAAA"` cold-boot display, curated bank mod-matrix offsets (`0x6D`/`0x6F`), `[ENTER]+[0..9]` combo bindings, removed hardcoded developer paths, and restored `EDITOR_WANTS_KEYBOARD_FOCUS TRUE`.
- Added cross-platform GitHub Actions CI (`.github/workflows/build.yml`), Linux `-fPIC` on `pvs_core`, and macOS `.pkg` installer script (`packaging/macos/build_pkg.sh`).

## 1.0.0
- Initial hardware-level MC68000 / 4x I-625 / 8x CEM3379 / dual BBD Chorus Prophet VS emulator release.
