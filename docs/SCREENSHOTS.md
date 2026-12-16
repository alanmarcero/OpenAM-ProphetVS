# OpenAM-ProphetVS Screenshots

All screenshots in `docs/screenshots/` are rendered deterministically via the headless `OpenAmPvsShot` renderer (`tools/snapshot.cpp`) with metering/oscilloscope frozen for bit-identical PNG output.

## Collapsed 1986 61-Key Hardware Clone (`1440 x 688`)
![Collapsed 1986 Prophet VS Hardware Clone](screenshots/preview.png)

## Expanded Full Parameter Editor Deck (`1440 x 1244`)
![Expanded 143-Parameter Prophet VS Editor Deck](screenshots/editor_expanded.png)

## Live CEM3379 Filter Edit & Keybed Highlight (`1440 x 688`)
![Live Filter Edit State](screenshots/filter_edit.png)

## Reproducing Locally

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target OpenAmPvsShot
./build/OpenAmPvsShot_artefacts/Release/OpenAmPvsShot --demo --norom --out docs/screenshots/preview.png
./build/OpenAmPvsShot_artefacts/Release/OpenAmPvsShot --demo --norom --expanded --out docs/screenshots/editor_expanded.png
./build/OpenAmPvsShot_artefacts/Release/OpenAmPvsShot --demo --norom --filter --out docs/screenshots/filter_edit.png
```
