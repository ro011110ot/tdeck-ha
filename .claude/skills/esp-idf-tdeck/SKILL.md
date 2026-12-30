---
name: esp-idf-tdeck
description: ESP-IDF v6.1.1 work for the LilyGO T-Deck Plus. Use when building, flashing or monitoring the firmware, changing sdkconfig, partitions, NVS, tasks or PSRAM use, writing drivers (display, touch, keyboard, trackball, SD, battery), or preparing images for the bmorcelli Launcher.
---

# ESP-IDF on the T-Deck Plus

Verified 2026-12-28 with ESP-IDF v6.1.1, GCC esp-15.2.0_20251204 and esptool 5.7.0.
Device tested 2026-12-28 by the user, installed through the Launcher: display colours and
orientation, touch, backlight, keyboard, trackball directions, SD hot plug, battery voltage.
Second test 2026-12-29: Wi-Fi, TLS with the certificate bundle, setup page, import from the
SD card, NVS, trackball click, display timeout, reconnect after Wi-Fi loss, live values and
switching. Third test the same day: long press, control pages, graphs, scrolling. After 5
minutes 159 KB internal RAM (lowest 124) and 7.5 MB PSRAM were free. The compile time in
the boot log was not updated by incremental builds, compare the ELF hash. A run of 7.5 hours
(version `4fada57`, 27,062 s) kept these values constant. Version
`23bf083` confirmed removing secrets from the file, German and English, and reconnecting
after Wi-Fi loss. Version `41bd4bd` confirmed the layout file, the PIN with its delay and
lock, the maintenance overview and the configuration check with an admin token; after 16
minutes 158 KB internal RAM (lowest 124) and 7.5 MB PSRAM were free. Version 0.1.0
restarted the real Home Assistant from the maintenance area and was connected again by
itself after 42 seconds.

Not confirmed on the device: mDNS search, setup by keyboard, a normal user's token, all
maintenance actions except the check and the restart of Home Assistant, the standalone
image (`merged.bin`). Its bootloader, table and app start were seen in Espressif's QEMU
(version 0.1.0), which then hangs in the ADC calibration.
Update this after each hardware test.

`esp_websocket_client` 1.9.0 leaves the TLS fields of `WEBSOCKET_EVENT_ERROR` uninitialised.
Read them in `DISCONNECTED` or `CLOSED`, and only for `WEBSOCKET_ERROR_TYPE_TCP_TRANSPORT`.
Before this was fixed, certificate messages could be wrong.

## Hard rules

- Never burn eFuses and never enable flash encryption or secure boot without the user's
  explicit approval. It is irreversible and can break the Launcher and other firmware.
- Never call `nvs_flash_erase()`, `idf.py erase-flash` or `esptool erase-flash`. NVS is
  shared with the Launcher and other firmware. If `nvs_flash_init()` fails, show an error.
- Before the first flash, explain how the Launcher and other firmware survive, then wait.
- Say "built", "simulator tested" or "device tested". Never imply more than was done.

## Commands

`tools/idf.sh` sets up the environment; run it from `firmware/`:

```bash
../tools/idf.sh idf.py set-target esp32s3
../tools/idf.sh idf.py build
../tools/idf.sh idf.py size
../tools/idf.sh idf.py merge-bin -o merged.bin
../tools/idf.sh idf.py -p /dev/ttyACM0 monitor
```

`idf.py flash` writes bootloader, partition table and app: it replaces the Launcher.
Do not use it on a device that runs the Launcher. See
[references/launcher.md](references/launcher.md).

`firmware/components/board` holds all hardware access. Its `board.h` has no ESP-IDF
types, so UI code also builds on the PC. `components/net` holds Wi-Fi, WebSocket, setup
page and mDNS; `main/` connects everything (tasks, NVS, SD file, inputs).

## Release

`tools/release.sh` builds committed source in `firmware/build/release` with
`sdkconfig.defaults` only and writes the images and checksums to `dist/`. The first run
takes over ten minutes, later ones use ccache. The build is reproducible, so there is no
compile time in the image. The version is in `firmware/CMakeLists.txt`.
A pushed tag `v<version>` runs the same script in `.github/workflows/release.yml`, then all
tests, and publishes both images: `-launcher.bin` (app only) and `-standalone.bin` (merged,
for 0x0). The release text is `.github/release-notes.md`. Start the workflow by hand to test without release.

## References

- [references/hardware.md](references/hardware.md): pins, power-up order, shared SPI bus,
  keyboard protocol, trackball
- [references/launcher.md](references/launcher.md): images, partitions, NVS, install paths
- [references/idf-notes.md](references/idf-notes.md): v6 API changes, PSRAM, tasks, errors
