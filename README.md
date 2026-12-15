# OpenAM-ProphetVS

A 1:1 hardware-level VST3 and Standalone (.exe) emulator of the **1986 Sequential Circuits Prophet VS** 8-voice hybrid vector synthesizer.

Instead of approximating the synth's sound and behavior in high-level code, **OpenAM-ProphetVS** executes the original **Motorola MC68000** firmware ROM (`OS r1.2`) live at **8.000 MHz** and drives a component-level model of the 4 custom **Sequential I-625** 12-bit digital oscillator chips, 4× **CEM5510** + 2× **CEM5530** sample-and-hold DAC banks, 8× **Curtis CEM3379** analog filter/VCA/pan voice chips, and dual analog **BBD stereo chorus** directly from the 68000's live bus writes.

*Unofficial open-source preservation project: not made, endorsed, or supported by Sequential Circuits / Sequential LLC.*

![OpenAM-ProphetVS Front Panel running Program 00 VECTOR 1](docs/screenshots/preview.png)

## Hardware Architecture Emulated

### Digital Control Board (1:1 Emulated Silicon)
- **Motorola MC68000 CPU @ 8.000 MHz** (`emu/Cpu68k.h/.cpp`):
  - Complete MC68000 instruction set, exact `X/N/Z/V/C` condition codes, supervisor/user stacks, exception vectors, and 3-level autovectored interrupts (`IRQ1` @ **976.5625 Hz** = `8 MHz / 8192` feeding the `244.14 Hz` modulation/envelope engine, `IRQ2` MC68B01 keyboard scanner, `IRQ3` MC6850 MIDI ACIA).
  - Executes the original interleaved 64 KB **Prophet VS OS r1.2** EPROMs (`U23` MSB + `U24` LSB) with zero illegal instructions, including all 95 factory 12-bit ROM waveforms (`32..126`), 7,200-entry pitch LUT (`$8000`), 5-stage loopable Amp/Filter/Mix envelopes, dual LFOs, modulation matrix, Split/Double voice assignment, Arpeggiator, and hidden `[ENTER]+[1..9]` routines.
- **16 KB Battery-Backed NVRAM (`$FFFF8000..$FFFFBFFF`) & Virtual 16 KB RAM Cartridge (`$010000..$013FFF`)**:
  - Bit-exact 116-field / 82-byte program packing (`$48F6` descriptor) with automatic `$B808` checksum maintenance, 100 Internal Programs + 32 User Waveforms (`0..31`), persisted automatically in DAW plugin state. Cold boots with a curated 32-patch vector bank & 32 User Waveforms when NVRAM is blank.
- **4 × Custom Sequential I-625 Digital Oscillator Chips (`$016000..$01607F` + `$E801..$EB01`)**:
  - 32 simultaneous digital oscillators (8 voices × 4 oscillators A/B/C/D) clocked at the authentic **31,250 Hz** per-voice rate (`8 MHz / 256`, 19-bit phase accumulator: 7-bit wavetable index + 12-bit fractional phase).
  - Live 12-bit signed Wave RAM upload ports (`$E801`, `$E901`, `$EA01`, `$EB01`), dual wave banks (Voices 0–3 vs 4–7 for Split/Double modes), 4 pre-decimated octave tables (1×, 2×, 4×, 8× step), and bit-3 LFSR digital noise mode (Wave #127).
- **4 × CEM5510 (32-ch) + 2 × CEM5530 (30-ch) Sample-and-Hold DAC Banks (`$E700..$E77A`)**:
  - All 62 analog CVs latched live from the 68000: 32 vector oscillator mix gains (`$E700..$E73E`), 8 CEM3379 VCA CVs (`$E740..$E74E`), 8 VCF Cutoff CVs (`$E750..$E75E`), 8 Stereo Pan CVs (`$E760..$E76E`), Left/Right Resonance (`$E770/$E772`), Dual BBD Chorus LFOs (`$E774/$E776`), and auto-gain-compensated Master Volume/Balance (`$E778/$E77A`).
- **Peripherals**:
  - **MC6850 MIDI ACIA (`$E001/$E003`, IRQ3 @ 31,250 bps)** — full bidirectional MIDI Notes, Pitch Bend, Mod Wheel, Aftertouch, Sustain CC64, Program Change, Clock, and native `.syx` import/export.
  - **Hitachi HD44780 16×2 Backlit LCD/VFD (`$E101/$E103`)** — true 5×7 dot-matrix rendering including live 68000 CGRAM custom glyphs.
  - **MC68B01 Keyboard Scanner (`$E201`, IRQ2)**, **7×8 Front-Panel Switch Matrix (`$E302..$E30F`)**, **Dual 7-Segment LED + Audio/Chorus Relays (`$E400`)**, **10 Front-Panel Switch LEDs (`$E500`)**, and **8-Channel Multiplexed ADC (`$E600..$E60E` / `$EF01`)**.

### Hybrid Digital / Analog Voice & Chorus Engine (`dsp/`)
- **Authentic 12-bit 31.25 kHz DAC Mode + Optional Hi-Fi Linear Mode**: Authentic zero-order-hold 12-bit I-625 wavetable readout through a 2-pole ~13.8 kHz post-CEM5510 analog reconstruction filter, or switchable linear interpolation directly from the top bar.
- **8 × Curtis CEM3379 4-Pole Resonant VCF + VCA + Stereo Panner (`dsp/Cem3379Voice.h`)**: 2×-oversampled ZDF/TPT 4-pole OTA ladder (`-24 dB/oct`) with differential-pair OTA saturation (exact unity DC gain across sample rates), musical self-oscillation at high resonance, and equal-power voltage-controlled stereo panning.
- **Dual Analog Stereo BBD Chorus (`dsp/VsChorus.h`)**: Driven live by the 68000's `$E400` Left/Right chorus relays and `$E774`/`$E776` LFO DACs, with 2-pole ~9.5 kHz BBD anti-alias & reconstruction filters.

## Live Parameter Editing & Front Panel

![OpenAM-ProphetVS live CEM3379 Filter editing on the 5x7 dot-matrix display](docs/screenshots/filter_edit.png)

- **Interactive 2D Vector Joystick Stage**: Sculpted 3D diamond joystick (`A` Left, `B` Top, `C` Right, `D` Bottom) with 4 live 12-bit corner waveform tiles read straight from the 68000's Wave ROM/RAM, live 5-stage Mix Envelope trajectory overlay, and animated active-voice vector cloud dots.
- **All 46 Physical Prophet VS Buttons**: Grouped into color-coded architectural hardware modules (`Oscillators`, `CEM3379 Filter`, `5-Stage Envelopes`, `BBD Chorus`, `LFO & Mod Matrix`, `Voice & Output`, `Key Mode`, `Arpeggiator`, `MIDI & System`, and `Programmer & Keypad`) plus quick combo buttons (`INIT`, `RAND PATCH`, `RESET MIX`, `SUSTAIN`).
- **Playable 61-Key C2–C7 Keybed & Wheels**: Mouse, DAW MIDI, and QWERTY (`A–;` with `Z/X` octave shift), plus spring-return Pitch Wheel and Mod Wheel.

## Measured Hardware & Circuit Verification (48 kHz)

| Subsystem / Metric | Measured Result |
|---|---|
| A4 (MIDI 69) Pitch Accuracy (Real 68000 + I-625 @ 31.25 kHz) | **440.011 Hz** (**+0.04 cents** error) |
| CEM3379 4-Pole Slope (`3.2 kHz → 6.4 kHz`) | **-23.98 dB/oct** @ 48 kHz (**-24.10** @ 44.1 kHz, **-23.48** @ 96 kHz) |
| CEM3379 Multi-Sample-Rate Passband Invariance (44.1 / 48 / 96 kHz) | **0.000 dB** variance (`0.1665` RMS identical across all 3 rates) |
| Dual BBD Stereo Chorus L/R Balance | **0.000 dB** over full LFO cycle (`0.2017` stereo width RMS) |
| CEM5510 4-Corner Vector Weight Conservation | Exact **65,535 / 65,535** sum across A, B, C, D corners |
| 32-Patch Curated Vector Bank Verification | **32 / 32 OK** — 0 silent, 0 NaN, 0 clipping (`maxPeak = 0.6391`) |
| Full-Load CPU (8 MHz 68000 + 32 I-625 Oscs + 8 CEM3379 + BBD) | **7.9% single-core** (**12.7× realtime** @ 48 kHz) |

## ROM Files

Original Sequential Circuits Prophet VS EPROM binaries are **not** included in this repository. Place your own legally dumped Prophet VS v1.2 High/Low EPROMs (or the `.zip` containing them) in `roms/` or `<Documents>/OpenAM-ProphetVS/roms/`, or click **LOAD ROM** in the top bar:

| File | Description | Size |
|---|---|---|
| `PROPHET VS 12 [Most Significant Bit].BIN` (or `*high*` / `*msb*`) | Even-byte (MSB) 27256 EPROM | 32 KB |
| `PROPHET VS 12 [Least Significant Bit].BIN` (or `*low*` / `*lsb*`) | Odd-byte (LSB) 27256 EPROM | 32 KB |
| `prophet_vs_v12.bin` *(alternative)* | Pre-interleaved 16-bit big-endian 68000 ROM | 64 KB |

## Building from Source

Requires CMake 3.22+ and a C++17 compiler (JUCE 8.0.9 is fetched automatically if `-DPVS_JUCE_DIR` is not provided).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

On Windows with LLVM `clang-cl` + Ninja + `xwin`:

```powershell
.\build.ps1
```

Build outputs:
- **Standalone EXE**: `build/OpenAMProphetVS_artefacts/Release/Standalone/OpenAM-ProphetVS.exe`
- **VST3 (VSTi)**: `build/OpenAMProphetVS_artefacts/Release/VST3/OpenAM-ProphetVS.vst3`

### Running Verification Tests

```powershell
.\build\test_68k.exe
.\build\test_vs_hw.exe
.\build\test_vs_circuits.exe
```

## License

MIT License — see [LICENSE](LICENSE). Bundled UI fonts (`Michroma`, `Archivo`, `Jost`, `JetBrains Mono`) are licensed under the SIL Open Font License 1.1 (see `fonts/`).
