# TDeck-HA

Standalone firmware for the LilyGO T-Deck Plus to show and control Home Assistant.

**Status:** in development. A hardware test screen passed on a T-Deck Plus. The dashboard
screens work in the simulator against a mock server; the firmware does not use them yet.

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
| `firmware/components/` | `board` hardware, `ha` client, `ui` screens |
| `sim/` | PC simulator and unit tests |
| `tools/mock_ha/` | Mock server and end-to-end tests |
| `tools/fonts/` | Generator for fonts and icons |
| `tools/ha_probe/` | Read-only survey of the dashboards of an instance |
| `docs/adr/` | Decisions |

## Tests

```bash
cmake -S sim -B sim/build -G Ninja      # after the first firmware build
ninja -C sim/build && sim/build/test_ha
cd tools/mock_ha && uv run pytest -n 3
```

## Third-party material

Montserrat (SIL Open Font License 1.1) and Material Design Icons (Apache License 2.0) are
included as generated bitmap fonts.
