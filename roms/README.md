# Prophet VS Firmware ROMs

Original Sequential Circuits Prophet VS EPROM binaries are **not** distributed in this repository.

Place your own legally dumped Prophet VS v1.2 High (MSB / U23) and Low (LSB / U24) 27256 EPROM images (32 KB each) or a pre-interleaved 64 KB ROM image into this folder (or `<Documents>/OpenAM-ProphetVS/roms/`), or load them at runtime via the **LOAD ROM** button:

| File | Description | Size |
|---|---|---|
| `PROPHET VS 12 [Most Significant Bit].BIN` (or `*high*.bin` / `*msb*.bin` / `*even*.bin`) | Even-byte (MSB) MC68000 EPROM | 32 KB |
| `PROPHET VS 12 [Least Significant Bit].BIN` (or `*low*.bin` / `*lsb*.bin` / `*odd*.bin`) | Odd-byte (LSB) MC68000 EPROM | 32 KB |
| `prophet_vs_v12.bin` *(alternative)* | Pre-interleaved 16-bit big-endian 68000 ROM image | 64 KB |
| `*.syx` *(optional)* | Prophet VS Program / Bank / User Wave MIDI SysEx dump | Variable |
