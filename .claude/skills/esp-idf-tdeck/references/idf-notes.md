# ESP-IDF v6.1.1 notes

Source: local documentation in `$IDF_PATH/docs/en` and the spikes in this repository.

## Changes that break older examples

- The `json` component is gone: add `espressif/cjson` to `idf_component.yml`.
- `driver/i2c.h` is end of life, removal planned for v7.0: use `driver/i2c_master.h`.
- Depend on `esp_driver_gpio`, `esp_driver_spi`, `esp_driver_i2c` and so on, not `driver`.
- `idf_build_set_property(MINIMAL_BUILD ON)` before `project()` skips unused components.

## Memory

- Octal PSRAM: `CONFIG_SPIRAM=y`, `CONFIG_SPIRAM_MODE_OCT=y`, `CONFIG_SPIRAM_SPEED_80M=y`.
- `malloc()` may use PSRAM. Allocations up to `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL`
  (16384) prefer internal RAM.
- Large JSON: `heap_caps_malloc(size, MALLOC_CAP_SPIRAM)` with an explicit limit.
- Draw buffers: internal, `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL`.

## Tasks (project plan, not yet measured)

Wi-Fi and networking on core 0, the LVGL task pinned to core 1. Network code hands data to
the UI through a queue and never calls LVGL.

## Known errors

| Symptom | Cause |
| --- | --- |
| `Tool doesn't match supported version` | Another Xtensa GCC on `PATH`, often from `export-esp.sh` |
| Clang used in the cross build | `CC=clang` from the shell; `tools/idf.sh` unsets it |
| No activation script for v6.1.1 | Installer did not create it; use `tools/idf.sh` |
| Boot loop after a flash mode change | Reported in earlier T-Deck work with octal flash mode; keep the default DIO/QIO |

## Console

`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y` uses the built-in USB port. If a firmware breaks
USB, hold the trackball (GPIO 0) during reset to enter download mode.
