# TDeck-HA

Standalone firmware for the LilyGO T-Deck Plus to show and control Home Assistant.

**Status:** hardware bring-up. The firmware only contains a hardware test screen. It has
been built and checked on the PC, but not yet run on a device.

## Build

Needs ESP-IDF v6.1.1, see `tools/idf.sh` for the expected paths.

```bash
cd firmware
../tools/idf.sh idf.py build
../tools/idf.sh idf.py merge-bin -o merged.bin
```

| File in `firmware/build` | Use |
| --- | --- |
| `tdeck_ha.bin` | Install with the bmorcelli Launcher |
| `merged.bin` | Direct flash to 0x0. **Replaces the Launcher and all other firmware** |

Do not use `idf.py flash` on a device with the Launcher: it replaces the Launcher too.

## Layout

| Path | Content |
| --- | --- |
| `firmware/` | ESP-IDF project |
| `sim/` | PC build of the user interface |
| `tools/ha_probe/` | Read-only survey of the dashboards of an instance |
| `docs/adr/` | Decisions |
