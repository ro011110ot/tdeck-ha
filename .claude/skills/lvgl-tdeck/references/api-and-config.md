# API and configuration

## v8 names to avoid (from `lv_api_map_v8.h`)

| v8 | v9 |
| --- | --- |
| `lv_scr_act` | `lv_screen_active` |
| `lv_scr_load` | `lv_screen_load` |
| `lv_obj_del` | `lv_obj_delete` |
| `lv_obj_clear_flag` | `lv_obj_remove_flag` |
| `lv_obj_clear_state` | `lv_obj_remove_state` |
| `lv_disp_*` | `lv_display_*` |
| `lv_btn_create` | `lv_button_create` |

Deprecated in 9.6: `lv_obj_add_flag` and `lv_obj_remove_flag`. Use setters such as
`lv_obj_set_hidden()`, `lv_obj_set_scrollable()` and `lv_obj_set_clickable()`.

## Kconfig

- `CONFIG_LV_COLOR_FORMAT_RGB565=y`; `LV_COLOR_DEPTH` is deprecated
- Default heap is LVGL's own pool. `CONFIG_LV_USE_CLIB_MALLOC=y` uses the ESP-IDF heap and
  can reach PSRAM; decide by measurement.
- `LV_USE_OS` stays `LV_OS_NONE`: `esp_lvgl_port` provides the lock.
- `CONFIG_LV_USE_GRIDNAV` and `CONFIG_LV_USE_OBSERVER` are useful for tiles and state.

## Port and buffers

- `ESP_LVGL_PORT_INIT_CONFIG()`: priority 4, stack 7168, no core affinity, tick 5 ms. Set
  `task_affinity = 1`.
- Partial rendering, two buffers of 320 x 24 pixels (15,360 bytes each), `buff_dma = true`.
  `buffer_size` is in **pixels**.
- `swap_bytes = true` for RGB565 over SPI.
- Landscape: `swap_xy` and one mirror flag in `rotation`. The spike uses `mirror_x`;
  confirm on the device.
- `lvgl_port_lock(0)` waits forever; any other value is a timeout in ms.
