# OpenAM-ProphetVS Screenshots

All screenshots in `docs/screenshots/` are rendered deterministically via the headless `OpenAmPvsShot` renderer (`tools/snapshot.cpp`) with metering/oscilloscope frozen for bit-identical PNG output.

## Collapsed 1986 61-Key Hardware Clone (`1440 x 688`)
![Collapsed 1986 Prophet VS Hardware Clone](screenshots/preview.png)

## Expanded Full Parameter Editor Deck (`1440 x 1244`)
![Expanded 143-Parameter Prophet VS Editor Deck](screenshots/editor_expanded.png)

## Live CEM3379 Filter Edit & Keybed Highlight (`1440 x 688`)
![Live Filter Edit State](screenshots/filter_edit.png)

## Reproducing Locally

The images are rendered with the OS r1.2 ROM loaded, so the status pill reads `ROM OK`. Put your own ROM in one of the folders the README lists, for example `<Documents>/OpenAM-ProphetVS/roms/`, before you run these commands. With `--norom`, or with no ROM found, the pill reads `NO ROM`.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target OpenAmPvsShot
./build/OpenAmPvsShot_artefacts/Release/OpenAmPvsShot --demo --out docs/screenshots/preview.png
./build/OpenAmPvsShot_artefacts/Release/OpenAmPvsShot --demo --expanded --out docs/screenshots/editor_expanded.png
./build/OpenAmPvsShot_artefacts/Release/OpenAmPvsShot --demo --filter --out docs/screenshots/filter_edit.png
```
