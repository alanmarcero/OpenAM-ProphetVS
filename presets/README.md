# Pre-Bundled Prophet VS Preset & User-Wave Banks

This directory contains verified Prophet VS SysEx (`.syx`) program banks (`16,405` bytes = 100 programs) and paired 32-wave user waveform banks (`12,293` bytes = 32 x 12-bit 128-sample waveforms), compiled into `PvsPresetData` via JUCE `BinaryData`.

**No EPROM firmware binaries are included or distributed here.** OpenAM-ProphetVS strictly follows a Bring-Your-Own-ROM (BYOR) policy.

## Licensing & Attribution

- Source code in this repository, the built-in `OpenAM Curated` vector bank (`emu/ProphetVsBoard.cpp`), and the conversion script/output for `akwf_cc0_waves.syx` are available under the MIT License (and CC0 1.0 Public Domain for Adventure Kid Waveforms `AKWF-FREE` by Kristoffer Ekstrand).
- Third-party historical and community `.syx` patch/wave banks listed below are **excluded from the MIT source code grant** and remain the property of their respective original creators / preservation archives. They are included solely for non-commercial preservation and interoperability with Prophet VS emulators and hardware.

## Bundled Banks

| Bank | Program Bank (16,405 B) | Paired 32-Wave Bank (12,293 B) | User-Wave Deps | Upstream Source & Attribution |
|---|---|---|---|---|
| **Alan M Bank A** *(Default Internal NVRAM)* | `Alan_M_ProphetVS_Bank_A.syx` | `Alan_M_ProphetVS_Waves_A.syx` | `57 / 100` | 100 programs and 32 user waves translated from Alan Marcero's JP-08, Prophet '08, Slim Phatty, and NL2X banks. |
| **VS Factory Internal (SET 1)** *(Default Virtual RAM Cart)* | `sci_factory_set1_patches.syx` | `sci_factory_set1_waves.syx` | `0 / 100` | 1986 factory internal bank (`Set1.mid` from Philip Pilgrim / Vintage Synth Explorer `allphil.zip`, identical to `VS Factory Bank - SET 1.syx`; paired with `Factory_Patch__wave_data.syx` from `juvation/vectorsurgeon/patches/Yahoo_Group_25_Banks/`). Clean uncorrupted dump (slot `#31` = `ELFIN`, slot `#33` `CHIFF 1` Osc B = `32`). |
| **VS Factory ROM Cartridge (SET 2)** | `sci_factory_rom_cart_patches.syx` | `sci_factory_rom_cart_waves.syx` | `9 / 100` | 1986 Factory ROM Cartridge (`rom-cart-patches.syx` + `rom-cart-waves.syx` from `juvation/vectorsurgeon/patches/`, identical to `Set2.mid` in `allphil.zip`). |
| **VS Factory Cart #1** | `sci_factory_cart1_patches.syx` | *(ROM waves only)* | `0 / 100` | Factory Cart #1 (`VS Factory - CART #1.syx` from `juvation/vectorsurgeon/patches/Yahoo_Group_EdLib_Banks/`). |
| **VS MIDI Set #5** | `sci_midi_set5_patches.syx` | `sci_midi_set3_5_waves.syx` | `20 / 100` | Philip Pilgrim / Vintage Synth Explorer `allphil.zip` (`Vs4wav.mid` programs + `Vs4.mid` waves; historically swapped filenames in archive). |
| **VS MIDI Set #3** | `sci_midi_set3_patches.syx` | `sci_midi_set3_5_waves.syx` | `30 / 100` | Philip Pilgrim / Vintage Synth Explorer `allphil.zip` (`Set3.mid` programs + `Vs5wav.mid` waves, byte-identical to `Vs4.mid`). |
| **Cary Collection** | `cary_collection_patches.syx` | `cary_collection_waves.syx` | `37 / 100` | Community bank (`CaryVSPrograms.syx` + `CaryVSWaves.syx` from `juvation/vectorsurgeon/patches/`). |
| **VS Keyboard Library** | `vs_keyboard_library_patches.syx` | `vs_keyboard_library_waves.syx` | `8 / 100` | Community bank (`vs_keyboard_patches.syx` + `vs_keyboard_waves.syx` from `juvation/vectorsurgeon/patches/`). |
| **Christian Internal** | `christian_internal_patches.syx` | `christian_internal_waves.syx` | `3 / 100` | Community bank (`patches_from_christian.zip`: `Patches_Internal.syx` + `Waves_Internal.syx` from `juvation/vectorsurgeon/patches/`). |
| **John Moser Collection** | `john_moser_patches.syx` | `john_moser_waves.syx` | `1 / 100` | John Moser community bank (`john-moser-patches.syx` + `john-moser-waves.syx` from `juvation/vectorsurgeon/patches/`). |
| **AKWF CC0 Custom Waves** | *(Wave bank only)* | `akwf_cc0_waves.syx` | `32 waves` | 32 curated single-cycle waveforms from Kristoffer Ekstrand's Adventure Kid Waveforms (`AKWF-FREE`, CC0 1.0 Public Domain), bandlimited-resampled to 12-bit 128-sample Prophet VS user waves. |

See `docs/SYSEX.md` for full SHA-256 checksums, download URLs, and OS r1.2 SysEx/NRPN wire specifications.
