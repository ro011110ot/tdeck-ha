# ADR 0001: Firmware platform

- Status: proposed, waiting for approval
- Date: 2026-12-28

## Decision

Native ESP-IDF v6.1.1 in C, with LVGL 9.6.1, `esp_lvgl_port` 2.9.3 and
`esp_websocket_client` 1.9.0.

## Evidence

Both spikes show one button with one label on the ST7789. They were **built only**.
Nothing has been run on the T-Deck Plus or in a simulator.

| Spike | Toolchain | Result | App image |
| --- | --- | --- | --- |
| C, plus linked Wi-Fi and TLS WebSocket client | ESP-IDF 5.5.7 | built, first attempt | 1,190,832 bytes |
| Same C source | ESP-IDF 6.1.1 | built, first attempt | 1,221,472 bytes |
| Rust, `lvgl-rust` 0.5.1, UI only | ESP-IDF 5.5.7 | built, seventh run | 729,008 bytes |

The image sizes are not comparable: the Rust spike has no networking.

### What stopped the Rust runs

1. Global Cargo linker `clang` resolved to the ESP-IDF clang, which lacks `libxml2.so.2`.
2. `esp-idf-sys` rejected the `idf.py` shim of the Espressif installer.
3. Wrong GCC first on `PATH` (order of the two environment scripts).
4. `CC=clang` from the shell, missing Xtensa compiler variables, stale CMake cache.
5. `esp-idf-sys` 0.39.0 does not build with `libc` 0.2.192 (esp-rs/esp-idf #673, fix
   unreleased). Worked around by pinning `libc` 0.2.191.
6. Missing trait import in the spike itself.

Runs 1 to 4 and 6 were local setup or spike mistakes. Only number 5 is an upstream
defect. None was a defect in `lvgl-rust`, so Rust did not fail the feasibility test.

## Comparison

| Criterion | ESP-IDF (C) | PlatformIO | Rust (`lvgl-rust` + `esp-idf-svc`) |
| --- | --- | --- | --- |
| LVGL 9, DMA, PSRAM | Official component and Espressif port | Same under `espidf` | Builds; own flush/DMA glue; Xtensa not in upstream CI |
| WebSocket, TLS, large JSON | `esp_websocket_client`, chunked events | Same | Wrapper around the same client, chunked too |
| Drivers | ST7789 in IDF, GT911 component; keyboard and trackball are ours | Same, plus Arduino libraries | C drivers through FFI, or own drivers |
| PC simulator | LVGL with SDL, same C UI source | Same, separate build | `lvgl-rust` runs on the host |
| bmorcelli Launcher | App-only image | App-only image | App-only image |
| Maintenance | Vendor supported | Extra layer over ESP-IDF | One main author, first release Oct 2026 |

The simulator row is based on documentation, the Launcher row on its source code.

PlatformIO: `platform-espressif32` 9.0.0 ships ESP-IDF 6.1.1 and Arduino 4.0.0, so it is
current. It adds a layer without a benefit for a pure ESP-IDF project.

## Reasons

- Reliability outranks language preference. The C path uses vendor-maintained parts for
  display, touch, network and TLS.
- `lvgl-rust` is promising, but young, and nobody builds Xtensa in its CI. We would be
  the ones finding target-specific bugs.
- ESP-IDF 5.5 (July 2025) left its 12-month service period; Espressif recommends an
  in-service release for new projects. 6.1 (August 2026) is supported for 30 months.

## Consequences

- C has no memory safety: strict warnings, host unit tests with sanitizers, and bounded
  parsers are mandatory.
- Parser, data model and UI stay free of ESP-IDF calls so they build on the PC.
- The Launcher's default table has a 20 KB NVS partition shared with other firmware.
  Keep data small, keep Wi-Fi credentials out of the default Wi-Fi namespace
  (`WIFI_STORAGE_RAM`), and never erase NVS as an init fallback.
- Revisit Rust once `lvgl-rust` tests Xtensa.
