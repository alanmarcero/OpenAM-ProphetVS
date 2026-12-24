# Prophet VS SysEx, Scaled NRPN & Bundled Preset Archive

## 1. OS r1.2 SysEx Wire Format (`sysex/ProphetVsSysex.h/.cpp`)

Verified against Prophet VS OS r1.2 (`loc_4BF6`, `sub_57E2`, `loc_4B7A`). All packed binary bytes are transmitted as **two 4-bit nibbles, MSB nibble FIRST** (`(b >> 4) & 0x0F`, then `b & 0x0F`).

| Message | Exact Length | Wire Framing | Memory Target |
|---|---|---|---|
| Single Program Dump | `169` bytes | `F0 01 0A <prog 0x00..0x63> <164 nibbles = 82 B> F7` | Internal NVRAM (`$FF8000 + prog*82`) or Cartridge (`$010000 + prog*82`) depending on `Cartridge` LED |
| All-100 Program Bank Dump | `16,405` bytes | `F0 01 0A 64 <16,400 nibbles = 8,200 B> F7` | `$FF8000..$FFA007` (Internal) or `$010000..$012007` (Cartridge), followed by `$B808` word-sum checksum update |
| All-32 User Waves Dump | `12,293` bytes | `F0 01 0A 7F <12,288 nibbles = 6,144 B (32 x 192 B)> F7` | `$FFA008..$FFB807` (Internal) or `$012008..$013807` (Cartridge) |
| Dump Request | `5` bytes | `F0 01 00 <00..63 \| 64 \| 7F> F7` | Requests Single Program, All-100 Programs, or All-32 Waves |
| Enable All MIDI Parameters | `4` bytes | `F0 01 7E F7` | Sets `$B817`, `$B819`, `$B81B`, `$B81D`, and volatile `$FFCCC3 = 3` (TX+RX enabled) |

### NVRAM Checksum (`$B808`)

OS r1.2 verifies Internal NVRAM at boot (`$035E`) by summing all `4,100` big-endian 16-bit words across `$8000..$A007` (`8,200` bytes = 100 packed programs) into a 16-bit unsigned sum stored big-endian at `$B808..$B809` (`nvram_[0x3808..0x3809]`).

## 2. OS r1.2 Reversed-Order Scaled NRPN (`src/ProphetVsParams.h`)

Prophet VS OS r1.2 expects MIDI NRPN controllers in **reversed Data Entry order**:

1. `CC 98` (NRPN LSB)
2. `CC 99` (NRPN MSB)
3. `CC 38` (Data Entry LSB: `(d2 & 1) << 6`)
4. `CC 6` (Data Entry MSB: `(d2 >> 1) & 0x7F`)

### Safety & Encoding Rules

- **Mandatory Bounds Guard:** When `MSB == 0x00`, `LSB` MUST be clamped to `<= 0x65`. Stock OS r1.2 (`$5132`) masks `&$7F` with no `< 0x66` bounds check and jumps into invalid pointers past `$3720` if given `0x66..0x7F`.
- **Mix Envelope X/Y (`0x002F..0x0038`, `-64..+63`):** `d2 = ((val << 1) & 0xFF) ^ 0x80` (OS r1.2 decodes `(int8_t)(d2 ^ 0x80) >> 1`).
- **Continuous / Enum Parameters (cardinality `N`):** For signed ranges (`-63..+63` `N=127`, `-99..+99` `N=199`), shift `u = val + (N / 2)`; otherwise `u = val`. Encode `d2 = clamp((256 * u + N - 1) / N, 0, 255)` (exact inverse of OS r1.2 `floor((d2 * N) / 256)`).
- **Mod Matrix Routing Bits (`0x0100..0x0162`):** `CC 98 = (source << 4) | bit`, `CC 99 = 0x01`, `CC 38 = 0x00`, `CC 6 = enabled ? 0x7F : 0x00`. All 7 sources are supported, including 15-bit Pressure (`0..14`).
- **Oscillator Waves (`0x0000..0x0003`):** Sending NRPN immediately invokes OS r1.2 `$34A0 -> sub_43A6 + sub_4342` to reload live I-625 Wave RAM and bit-3 Noise mode.
- **Stock OS r1.2 No-Ops:** `0x003C` (Split Point) and `0x0056` (Arp Rate) jump to `locret_21A6` on stock OS r1.2; OpenAM-ProphetVS mirrors them safely in the edit buffer without assuming NRPN writes take effect in ROM.

## 3. Verified Bundled Preset Archive & SHA-256 Inventory

Every bundled `.syx` file in `presets/` was downloaded, validated (`F0 01 0A` header, exact length, `0x00..0x0F` nibbles, `$48F6` 116-field unpack, user-wave dependency check), and round-trip tested in `test_vs_sysex`.

| File | Size | SHA-256 | Source URL | Notes |
|---|---|---|---|---|
| `Alan_M_ProphetVS_Bank_A.syx` | 16,405 B | `d47cca6501b0a428d6cb4842624295ad749292eec879623db08add7591ccc93e` | Original bank in this repository | Default Internal NVRAM (`57/100` user waves). |
| `Alan_M_ProphetVS_Waves_A.syx` | 12,293 B | `438d6cf136822ee36d3aa647455e9dc371cac92cfacb1ea935b89cf4f9ff26ef` | Original bank in this repository | Paired Default Internal User Waves (`30/32` unique). |
| `sci_factory_set1_patches.syx` | 16,405 B | `3760a24f0021d50f4c23e7845afb46f566519985abe5b74ff8d332faf9e5d221` | `https://www.vintagesynth.com/sites/default/files/2017-05/allphil.zip` (`Set1.mid`) / `juvation/vectorsurgeon/patches/Yahoo_Group_EdLib_Banks/VS Factory Bank - SET 1.syx` | Default Virtual RAM Cartridge (`0/100` user waves). Clean dump: `#31 ELFIN`, `#33 CHIFF 1` Osc B=`32`. Contains 8 original `>99` legacy bytes across slots `12, 42, 93, 98, 99` (decoded safely). |
| `sci_factory_set1_waves.syx` | 12,293 B | `8e020c442b1d2c7d5c10738bb9b539373843c2bfbff1ebe3317b3a6457fe457f` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/Yahoo_Group_25_Banks/Factory_Patch__wave_data.syx` | Paired Default Virtual RAM Cartridge Waves (`31/32` unique). |
| `sci_factory_rom_cart_patches.syx` | 16,405 B | `78cd6a59874ac7a5dd6b1007dd03a075fa25e7e0c1bac326b8f6711ab30e6b95` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/rom-cart-patches.syx` (identical to `allphil.zip` `Set2.mid`) | `9/100` user waves. |
| `sci_factory_rom_cart_waves.syx` | 12,293 B | `0ca4375f5bd33febd1b2bcfafe6c98ad74ae0c3349b69eb1c626e30d5ec8d45f` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/rom-cart-waves.syx` | Paired 32-wave bank (`29/32` unique). |
| `sci_factory_cart1_patches.syx` | 16,405 B | `d5f38a799ac27b6804866eceb422681a7a1927069b65f80a72ae91eeda3f0ea9` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/Yahoo_Group_EdLib_Banks/VS%20Factory%20-%20CART%20%231.syx` | Self-contained (`0/100` user waves). |
| `sci_midi_set5_patches.syx` | 16,405 B | `46c8c6964b49c760d0c6932a6f8fb13c19843a306e18a68b2dae45095e32b6b3` | `https://www.vintagesynth.com/sites/default/files/2017-05/allphil.zip` (`Vs4wav.mid`) | `20/100` user waves; paired with `sci_midi_set3_5_waves.syx`. |
| `sci_midi_set3_patches.syx` | 16,405 B | `8714cf7843161260c59db1f1a8058ec61cdac9c9f4e6ff11963fce693adb58c1` | `https://www.vintagesynth.com/sites/default/files/2017-05/allphil.zip` (`Set3.mid`) | `30/100` user waves; paired with `sci_midi_set3_5_waves.syx`. |
| `sci_midi_set3_5_waves.syx` | 12,293 B | `94def9af5985d630927b3d781d11e9dbc6149eeca2ece366a304c25d9ab71928` | `https://www.vintagesynth.com/sites/default/files/2017-05/allphil.zip` (`Vs4.mid` / `Vs5wav.mid`) | Byte-identical 32-wave bank shared by MIDI Set #3 and Set #5. |
| `cary_collection_patches.syx` | 16,405 B | `fe76ed9f433061c77d6770e7ae6a556aa139e0b50a48d369474d925fbd0362d5` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/CaryVSPrograms.syx` | `37/100` user waves; paired with `cary_collection_waves.syx`. |
| `cary_collection_waves.syx` | 12,293 B | `1f77455355346ca8037bc8e98ddab9858a9ee3279535e202b2760f2e95b85d38` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/CaryVSWaves.syx` | Paired 32-wave bank (`32/32` unique). |
| `vs_keyboard_library_patches.syx` | 16,405 B | `0f5c5be1b79dfa22121adcf80f3d88d5746028666a1e5502296364ca3b709eda` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/vs_keyboard_patches.syx` | `8/100` user waves; paired with `vs_keyboard_library_waves.syx`. |
| `vs_keyboard_library_waves.syx` | 12,293 B | `c3ab54249dc7bccfef940a596c729663e908f9528af9b235d0ad688ce51c1f21` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/vs_keyboard_waves.syx` | Paired 32-wave bank. |
| `christian_internal_patches.syx` | 16,405 B | `febcc4fbb5b676b705fc7902075355b5fac95f2706bf6fc6ededc311d89833d6` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/patches_from_christian.zip` (`Patches_Internal.syx`) | `3/100` user waves; paired with `christian_internal_waves.syx`. |
| `christian_internal_waves.syx` | 12,293 B | `30900a6edba972a9fd041a63c7de63bf6ce535afbb6df4db425369b0bf62e783` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/patches_from_christian.zip` (`Waves_Internal.syx`) | Paired 32-wave bank (`32/32` unique). |
| `john_moser_patches.syx` | 16,405 B | `f025ddf01b1957bac10dd102705ab33a406b8ed826826bb825667940400edeb1` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/john-moser-patches.syx` | `1/100` user waves; paired with `john_moser_waves.syx`. |
| `john_moser_waves.syx` | 12,293 B | `0c25f3adb2f2426dca15c05ff4c744163c473aa2ef2763d00750a1e286276148` | `https://raw.githubusercontent.com/juvation/vectorsurgeon/master/patches/john-moser-waves.syx` | Paired 32-wave bank (`32/32` unique). |
| `akwf_cc0_waves.syx` | 12,293 B | `5759ea6ebe267e5c994bbd73f615e28be3a76b19cadc348edd45d2651ca7e8f7` | `https://github.com/KristofferKarlAxelEkstrand/AKWF-FREE` (32 curated single-cycle `.wav`s across `eorgan`, `epiano`, `fmsynth`, `hvoice`, `stringbox`, `overtone`, `sinharm`, `bitreduced`) | CC0 1.0 Public Domain 32-wave bank, bandlimited DFT-resampled to 12-bit 128-sample Prophet VS user waves. |

### Excluded Traps

- `Factory_Patches__patch_data.syx` / `vs_preset_patches.syx` (`6f1017ae3f08...`) — excluded due to 18 bit-corrupted patches (`ELFIP`, `CHIFF 1` Osc B = `96`).
- `Patches_Cartridge1.syx`, `Patches_Cartridge2.syx`, and unpaired `VS#10..15C` banks — excluded because their matching 32-wave banks do not exist on the open web.
- All EPROM binaries (`.bin` / `.rom`) — strictly excluded per BYOR policy.
