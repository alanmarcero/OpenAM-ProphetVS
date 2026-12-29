# OpenAM-ProphetVS

Hardware-level emulator of the 1986 Prophet VS hybrid vector synthesizer with **24-voice polyphony** (3 stacked 8-voice hardware boards enabled by default), packaged as a cross-platform VST3, AU, LV2, CLAP, and Standalone instrument (Windows, macOS Universal `arm64;x86_64`, and Linux). Each board executes the original Motorola MC68000 firmware ROM (`OS r1.2`) at 8.000 MHz and drives component-level models of the 4 custom I-625 12-bit digital oscillator chips, 4x CEM5510 + 2x CEM5530 sample-and-hold DAC banks, 8x CEM3379 analog filter/VCA/pan voice chips, and dual analog BBD stereo chorus directly from the 68000's live bus writes. Auxiliary boards automatically sleep when idle to keep single-board CPU load minimal and single-voice loudness identical to one hardware unit.

Unofficial independent preservation project.

![OpenAM-ProphetVS 1986 61-key front panel and 3U Synth Programmer](docs/screenshots/preview.png)

[Install plugins with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Bring your own ROM

No proprietary EPROM binaries are included in this repository. Supply your own legally dumped Prophet VS OS r1.2 High/Low EPROM pair, a pre-interleaved 64 KB binary, or a `.zip` archive containing them:

| File | Description | Size |
|---|---|---|
| `PROPHET VS 12 [Most Significant Bit].BIN` (or filename containing `most`/`high`/`msb`/`even`/`u23`/`_h`) | Even-byte (MSB) 27256 EPROM (`U23`) | 32,768 bytes (32 KB) |
| `PROPHET VS 12 [Least Significant Bit].BIN` (or filename containing `least`/`low`/`lsb`/`odd`/`u24`/`_l`) | Odd-byte (LSB) 27256 EPROM (`U24`) | 32,768 bytes (32 KB) |
| `prophet_vs_v12.bin` (alternative; filename containing `vs` or `prophet`) | Pre-interleaved 16-bit big-endian 68000 ROM | 65,536 bytes (64 KB) |

On startup, OpenAM-ProphetVS automatically searches:

1. `<cwd>/roms/`
2. `<plugin_or_executable>/roms/` and `<plugin_or_executable>/../roms/`
3. `<Documents>/OpenAM-ProphetVS/roms/`
4. `<AppData>/OpenAM-ProphetVS/roms/`
5. `<Downloads>` (including `*Prophet*VS*.zip` / `*prophet*vs*.zip`)

You can also click **LOAD ROM** in the top utility bar or drag-and-drop a `.zip`, 64 KB `.bin`/`.rom`, or 32 KB High/Low EPROM pair directly onto the plugin window.

## Front panel, 3U hardware Synth Programmer, authentic wheels, and collapsible Full Parameter Editor

![OpenAM-ProphetVS expanded 143-parameter Full Parameter Editor Deck](docs/screenshots/editor_expanded.png)

- **1986 61-key hardware clone (`1440 x 1088` default):** Folded matte charcoal-black pebble powder-coated steel chassis (zero wood cheeks), twin asymmetric electric-blue horizontal accent bars, all-italic silkscreen typography with flush-left switch legends, front-panel Analog Unison strip (`UNISON`, `ANALOG`, `VOICES`, `DETUNE`, `SPREAD`), exact 3-row **51-switch** Omron B3J hardware matrix (10 pine-teal `0..9` caps, pine-teal `Cartridge`, vermilion `Store`, and 10 uniform round 3 mm ruby-red switch LED domes), Vector Joystick (`Waveform Mix`), stacked `Balance` and `Master Volume` knobs, 7-tick `Data Entry` slider, punched-aperture seafoam-aqua 16x2 EL-backlit LCD (`$E400` bit 11 `BKLT EN`), inline 2-digit slanted ruby-crimson 7-segment `Program` LED, 5-stage Envelope schematic, far-right `Cartridge Port` + 7x7 `Modulation/Control Routing` matrix, and playable 61-key black-felt keybed (`C2-C7`, vertical Y-axis velocity, off-keybed glissando release, 25-key 1:1 QWERTY map `C3-C5`).
- **Integrated 3U 19-inch hardware Synth Programmer above the keyboard:** Dedicated hands-on rack programmer mounted directly between the 1986 front panel and the 61-key keybed with **45 rotary pots** (39 matte-black pots + 6 electric-blue `MOD AMOUNT` pots), **7 sculpted pushbuttons** (`2ND L`, `ARP`, `PEEK`, `2ND R`, `PREFS`, `PROGRAM`, and electric-blue `MOD`), a central **16x2 character OLED display** with twin-stem electric-blue encoder frame, and **4 endless rotary encoders** driving all 143 synthesis and modulation routing parameters (`Coarse / Fine` oscillator tuning, `Rate 4 / 4A` dual-release envelopes, `Mix Level X/Y` & `Mix Rate` on `2ND L`, `8-Voice Pan` / `Program Name 1-8` / `Link Program` on `2ND R`, 4-page `ARP` mode, 7-source x 49-switch `MOD` mode, `PROGRAM` / `PREFS` modes, and non-destructive `PEEK` inspection).
- **Authentic 1986 Pitch Bend & Modulation wheels:** Smooth semi-gloss solid-black molded thermoplastic drums with single deep half-round U-shaped concave thumb scoop emerging directly from two narrow rectangular slots cut into the flat matte-black powder-coated steel left cheek block.
- **Collapsible Full Parameter Editor Deck (`1440 x 1644` expanded):** Toggled via the top-bar **EDITOR** pill, exposing all 143 editable OS r1.2 synthesis and modulation routing parameters (`$C000..$C073`, 116-byte edit buffer) via verified OS r1.2 reversed-order scaled NRPN (`CC 98 -> CC 99 -> CC 38 -> CC 6`) + APVTS automation, live 12-bit corner waveform scopes, interactive 5-stage Mix Envelope diamond, Filter/Amp contour plots, and full 7x15 interactive Modulation Matrix.
- **Unified Right-click / Alt-click menu:** Right-click or Alt-click any parameter control for **Lock Param** (protects live values across Program/Bank Change, Init, Randomize, and SysEx load), **CC Assignment** (Wiggle-to-Learn + CC 0..127), and **Value**.

![OpenAM-ProphetVS live CEM3379 Filter editing on the 16x2 EL-backlit LCD](docs/screenshots/filter_edit.png)

## Pre-bundled preset & user-wave banks

Cold boot loads **`Alan M Bank A`** (`presets/Alan_M_ProphetVS_Bank_A.syx` + `presets/Alan_M_ProphetVS_Waves_A.syx`, 100 programs + 32 custom 12-bit user waves translated from Alan Marcero's JP-08, Prophet '08, Slim Phatty, and NL2X banks) as the default bank, while keeping the verified **VS Factory Set 1**, **VS Factory ROM Cart Set 2**, and 10 additional banks selectable from the Patch Browser (`.syx`, `.mid`, and `.zip` import/export supported at runtime):

| Bank | Programs | Paired User Waves | Notes |
|---|---|---|---|
| **Alan M Bank A** (default startup) | 100 | 32 | `Alan_M_ProphetVS_Bank_A.syx` + `Alan_M_ProphetVS_Waves_A.syx` |
| **VS Factory Set 1** | 100 | 32 | Clean VSE `allphil.zip` `Set1.mid` + `Factory_Patch__wave_data.syx` |
| **VS Factory ROM Cart Set 2** | 100 | 32 | `rom-cart-patches.syx` + `rom-cart-waves.syx` |
| **VS Factory Cart #1** | 100 | ROM waves only | `VS Factory - CART #1.syx` |
| **VS MIDI Set #5** | 100 | 32 | `Vs4wav.mid` + paired `Vs4.mid` |
| **VS MIDI Set #3** | 100 | 32 | `Set3.mid` + paired `Vs5wav.mid` |
| **Cary Collection** | 100 | 32 | `CaryVSPrograms.syx` + `CaryVSWaves.syx` |
| **VS Keyboard Library** | 100 | 32 | `vs_keyboard_patches.syx` + `vs_keyboard_waves.syx` |
| **Christian Internal Bank** | 100 | 32 | `Patches_Internal.syx` + `Waves_Internal.syx` |
| **John Moser Collection** | 100 | 32 | `john-moser-patches.syx` + `john-moser-waves.syx` |
| **OpenAM Curated** | 32 | 32 | Built-in clean-room OpenAM bank |
| **AKWF CC0 Waves** | — | 32 | 32 Adventure Kid Waveforms (CC0 1.0) converted to 12-bit 128-sample VS waves |

Full SHA-256 checksums, upstream URLs, and SysEx wire specifications are documented in [`docs/SYSEX.md`](docs/SYSEX.md) and [`presets/README.md`](presets/README.md).

## Emulated hardware architecture

| Subsystem | Emulated hardware | Implementation details |
|---|---|---|
| Stacked polyphony | 3x 8-voice Prophet VS mainboards (**24 voices** total) | Enabled by default: 24 Single voices, 12+12 Split voices, or 12 Double-layered notes with per-channel `(channel, note)` board tracking and automatic idle sleep on auxiliary boards. Unison, Mono, and Arpeggiator modes route cleanly to Board 0. |
| Main CPU | Motorola MC68000 @ 8.000 MHz per board (`emu/Cpu68k.h/.cpp`) | Complete MC68000 ISA, exact `X/N/Z/V/C` flags, supervisor/user stacks, exception vectors, and 3-level autovectored interrupts (`IRQ1` 976.5625 Hz, `IRQ2` MC68B01 scanner, `IRQ3` MC6850 MIDI ACIA). Runs OS r1.2 (`U23`/`U24`) with all 95 factory 12-bit ROM waveforms (`32..126`), 5-stage loopable envelopes, dual LFOs, mod matrix, Split/Double modes, Arpeggiator, and `[ENTER]+[0..9]` routines. |
| NVRAM and Cartridge | 16 KB battery-backed NVRAM + virtual 16 KB RAM Cartridge | `$FFFF8000..$FFFFBFFF` and `$010000..$013FFF`. Bit-exact 116-field / 82-byte program packing (`$48F6` descriptor) with `$B808` checksum maintenance, 100 Internal Programs + 32 User Waves, and 100 Cartridge Programs + 32 User Waves persisted in DAW state. |
| Digital oscillators | 4x I-625 chips per board (`$016000..$01607F`, `$E801..$EB01`) | 32 digital oscillators per board (96 total across 3 stacked boards) clocked at 31,250 Hz (`8 MHz / 256`, 19-bit phase accumulator), live 12-bit signed Wave RAM upload ports, dual wave banks, 4 pre-decimated octave tables, and bit-3 LFSR noise mode (Wave #127). |
| Control DAC banks | 4x CEM5510 (32-ch) + 2x CEM5530 (30-ch) S&H DACs per board (`$E700..$E77A`) | All 62 analog CVs per board latched live from the 68000: 32 vector mix gains, 8 VCA CVs, 8 VCF Cutoff CVs, 8 Stereo Pan CVs, L/R Resonance, Dual BBD Chorus LFOs, and gain-compensated Master Volume/Balance. |
| Peripherals | MC6850 ACIA, HD44780 16x2 EL LCD, MC68B01 scanner, 51-switch matrix, 8-ch ADC | Bidirectional MIDI In/Out and `.syx`/`.mid` at 31,250 bps (`$E001/$E003`); 5x7 dot-matrix LCD with live CGRAM glyphs (`$E101/$E103`); 51-switch matrix (`$E302..$E30F`); dual 7-seg + audio/chorus relays + EL backlight latch `$E400` bit 11 (`BKLT EN`); 10 round 3 mm red switch LEDs (`$E500`); 8-channel multiplexed ADC (`$E600..$E60E` / `$EF01`). |
| Analog voices and chorus | 8x CEM3379 VCF/VCA/Panner + Dual BBD Chorus per board (`dsp/`) | 24 CEM3379 voice paths across 3 stacked boards; switchable authentic 12-bit 31.25 kHz ZOH DAC readout or linear interpolation; 2x-oversampled ZDF/TPT 4-pole OTA ladder (`-24 dB/oct`) with differential-pair saturation and equal-power panning; dual analog stereo BBD chorus. |

## Building from source

Requires CMake 3.22+ and a C11/C++17 compiler. Formats default to VST3, CLAP, and Standalone, plus AU on macOS (Universal `arm64;x86_64`) and LV2 on Linux (override via `-DPVS_FORMATS=...`). JUCE 8.0.9 is fetched from GitHub unless `-DPVS_JUCE_DIR=/path/to/JUCE` is set.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

On Windows with LLVM `clang-cl`, Ninja, and `xwin`:

```powershell
.\build.ps1
```

## License

Distributed under the **GNU Affero General Public License v3.0 (AGPL-3.0)** — see [LICENSE](LICENSE) and [THIRD_PARTY.md](THIRD_PARTY.md). Bundled UI fonts under `fonts/` are licensed under the SIL Open Font License 1.1 (`fonts/OFL-*.txt`).

- Historical/community third-party `.syx` banks under `presets/` are excluded from the AGPL-3.0 source grant; see [`presets/README.md`](presets/README.md).
