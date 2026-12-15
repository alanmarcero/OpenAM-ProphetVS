# OpenAM-ProphetVS

Hardware-level emulator of the 1986 Sequential Circuits Prophet VS 8-voice hybrid vector synthesizer, packaged as a VST3, AU, LV2, and Standalone instrument. It executes the original Motorola MC68000 firmware ROM (`OS r1.2`) at 8.000 MHz and drives component-level models of the 4 custom Sequential I-625 12-bit digital oscillator chips, 4x CEM5510 + 2x CEM5530 sample-and-hold DAC banks, 8x Curtis CEM3379 analog filter/VCA/pan voice chips, and dual analog BBD stereo chorus directly from the 68000's live bus writes.

Unofficial preservation project: not made, endorsed, or supported by Sequential Circuits / Sequential LLC.

![OpenAM-ProphetVS front panel running Program 00 VECTOR 1](docs/screenshots/preview.png)

[Install plugins with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager-releases/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Bring your own ROM

No proprietary Sequential Circuits EPROM binaries are included in this repository. Supply your own legally dumped Prophet VS OS r1.2 High/Low EPROM pair, a pre-interleaved 64 KB binary, or a `.zip` archive containing them:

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

You can also click **LOAD ROM** in the top bar to pick a `.zip`, 64 KB `.bin`/`.rom`, or either file of a 32 KB High/Low pair.

## Emulated hardware architecture

| Subsystem | Emulated hardware | Implementation details |
|---|---|---|
| Main CPU | Motorola MC68000 @ 8.000 MHz (`emu/Cpu68k.h/.cpp`) | Complete MC68000 ISA, exact `X/N/Z/V/C` flags, supervisor/user stacks, exception vectors, and 3-level autovectored interrupts (`IRQ1` 976.5625 Hz feeding the 244.14 Hz modulation/envelope engine, `IRQ2` MC68B01 keyboard scanner, `IRQ3` MC6850 MIDI ACIA). Runs OS r1.2 (`U23`/`U24`) with all 95 factory 12-bit ROM waveforms (`32..126`), 7,200-entry pitch LUT, 5-stage loopable envelopes, dual LFOs, mod matrix, Split/Double modes, Arpeggiator, and `[ENTER]+[1..9]` routines. |
| NVRAM and Cartridge | 16 KB battery-backed NVRAM + virtual 16 KB RAM Cartridge | `$FFFF8000..$FFFFBFFF` and `$010000..$013FFF`. Bit-exact 116-field / 82-byte program packing (`$48F6` descriptor) with `$B808` checksum maintenance, 100 Internal Programs, and 32 User Waveforms (`0..31`) persisted in DAW state. Cold boots with a curated 32-patch vector bank and 32 User Waveforms when NVRAM is blank. |
| Digital oscillators | 4x Sequential I-625 chips (`$016000..$01607F`, `$E801..$EB01`) | 32 digital oscillators (8 voices x 4 oscillators A/B/C/D) clocked at 31,250 Hz (`8 MHz / 256`, 19-bit phase accumulator), live 12-bit signed Wave RAM upload ports, dual wave banks for Split/Double, 4 pre-decimated octave tables (1x/2x/4x/8x), and bit-3 LFSR noise mode (Wave #127). |
| Control DAC banks | 4x CEM5510 (32-ch) + 2x CEM5530 (30-ch) S&H DACs (`$E700..$E77A`) | All 62 analog CVs latched live from the 68000: 32 vector mix gains, 8 VCA CVs, 8 VCF Cutoff CVs, 8 Stereo Pan CVs, L/R Resonance, Dual BBD Chorus LFOs, and gain-compensated Master Volume/Balance. |
| Peripherals | MC6850 ACIA, HD44780 16x2 LCD/VFD, MC68B01 scanner, switch/LED latches, 8-ch ADC | Bidirectional MIDI In/Out and `.syx` at 31,250 bps (`$E001/$E003`); 5x7 dot-matrix LCD with live CGRAM glyphs (`$E101/$E103`); 7x8 front-panel switch matrix (`$E302..$E30F`); dual 7-seg + audio/chorus relays (`$E400`); 10 switch LEDs (`$E500`); 8-channel multiplexed ADC (`$E600..$E60E` / `$EF01`). |
| Analog voices and chorus | 8x Curtis CEM3379 VCF/VCA/Panner + Dual BBD Chorus (`dsp/`) | Switchable authentic 12-bit 31.25 kHz zero-order-hold DAC readout (through a 2-pole ~13.8 kHz post-CEM5510 filter) or hi-fi linear interpolation; 2x-oversampled ZDF/TPT 4-pole OTA ladder (`-24 dB/oct`) with differential-pair saturation and equal-power panning (`dsp/Cem3379Voice.h`); dual analog stereo BBD chorus (`dsp/VsChorus.h`) driven by the 68000's `$E400` relays and `$E774`/`$E776` LFO DACs with ~9.5 kHz anti-alias/reconstruction filters. |

## Front panel and DAW integration

![OpenAM-ProphetVS live CEM3379 Filter editing on the 5x7 dot-matrix display](docs/screenshots/filter_edit.png)

- Interactive 2D vector joystick stage (`A` Left, `B` Top, `C` Right, `D` Bottom) with four live 12-bit corner waveform displays read straight from Wave ROM/RAM, 5-stage Mix Envelope trajectory overlay, and active-voice vector indicators.
- All 46 physical Prophet VS panel buttons grouped by functional section (`Oscillators`, `CEM3379 Filter`, `5-Stage Envelopes`, `BBD Chorus`, `LFO & Mod Matrix`, `Voice & Output`, `Key Mode`, `Arpeggiator`, `MIDI & System`, `Programmer & Keypad`), plus quick buttons (`INIT`, `RAND PATCH`, `RESET MIX`, `SUSTAIN`).
- Playable 61-key C2-C7 keybed (mouse, DAW MIDI, QWERTY `A-;` with `Z`/`X` octave shift) with spring-return Pitch Wheel and Mod Wheel.
- Top bar provides **LOAD ROM**, **LOAD .SYX**, **SAVE .SYX**, **DAC mode toggle** (12-bit 31.25 kHz vs linear), **INIT**, and **PANIC**.

## Hardware verification

Measured at 48 kHz unless noted:

| Subsystem / metric | Measured result |
|---|---|
| A4 (MIDI 69) pitch accuracy (68000 + I-625 @ 31.25 kHz) | 440.011 Hz (+0.04 cents error) |
| CEM3379 4-pole slope (3.2 kHz -> 6.4 kHz) | -23.98 dB/oct @ 48 kHz (-24.10 @ 44.1 kHz, -23.48 @ 96 kHz) |
| CEM3379 passband invariance (44.1 / 48 / 96 kHz) | 0.000 dB variance (`0.1665` RMS across all 3 rates) |
| Dual BBD stereo chorus L/R balance | 0.000 dB over full LFO cycle (`0.2017` stereo width RMS) |
| CEM5510 4-corner vector weight sum | 65,535 / 65,535 across A, B, C, D corners |
| 32-patch curated vector bank sweep | 32 / 32 OK: 0 silent, 0 NaN, 0 clipping (`maxPeak = 0.6391`) |
| Full-load CPU (8 MHz 68000 + 32 I-625 + 8 CEM3379 + BBD) | 7.9% single-core (`12.7x` realtime @ 48 kHz) |

## Building from source

Requires CMake 3.22+ and a C11/C++17 compiler. Formats default to VST3 and Standalone, plus AU on macOS and LV2 on Linux (override via `-DPVS_FORMATS=...`). JUCE 8.0.9 is fetched from GitHub unless `-DPVS_JUCE_DIR=/path/to/JUCE` is set.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

On Windows with LLVM `clang-cl`, Ninja, and `xwin`:

```powershell
.\build.ps1
```

Outputs are written under `build/OpenAMProphetVS_artefacts/Release/` (`VST3/OpenAM-ProphetVS.vst3`, `AU/OpenAM-ProphetVS.component` on macOS, `LV2/OpenAM-ProphetVS.lv2` on Linux, and `Standalone/OpenAM-ProphetVS`).

### Running tests

```bash
./build/test_68k
./build/test_vs_hw
./build/test_vs_circuits
```

## License

Licensed under the [MIT License](LICENSE). Bundled UI fonts (`Michroma`, `Archivo`, `Jost`, `JetBrains Mono`) are licensed under the SIL Open Font License 1.1 (see `fonts/OFL-*.txt`).

Prophet VS and Sequential Circuits are trademarks of Sequential LLC and are used solely for factual reference.
