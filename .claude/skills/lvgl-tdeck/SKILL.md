---
name: lvgl-tdeck
description: LVGL 9.6.1 user interface work for the 320x240 T-Deck Plus. Use when writing or reviewing screens, widgets, styles, fonts, icons, focus and input handling, draw buffers or LVGL locking, or when building the PC simulator and its screenshots.
---

# LVGL 9.6.1 on the T-Deck Plus

Verified 2026-12-28 against `lvgl/lvgl` 9.6.1 and `espressif/esp_lvgl_port` 2.9.3
sources. Setup, dashboards, control pages, graphs, languages, the layout file and the
maintenance pages were device tested 2026-12-29.

## Rules

- Write v9 API only. `include/lvgl/api_map/lv_api_map_v8.h` hides old names; do not use it.
  See [references/api-and-config.md](references/api-and-config.md).
- Outside the LVGL task, wrap every LVGL call in `lvgl_port_lock(0)` and
  `lvgl_port_unlock()`. LVGL event callbacks already hold the lock. Never block in them.
- UI code includes no ESP-IDF headers, so the same files build in the simulator.
- Everything must work by touch **and** by trackball and keyboard. Create
  everything that can be activated with `ui_target()`. Targets marked with
  `ui_make_adjustable()` get left and right as `LV_EVENT_KEY`; Enter types the value.
- Write UI strings in English inside `tr("...")`, or `N_("...")` in tables, and add the
  German text to `components/ui/languages/de.json`. `tools/check_languages.py` finds gaps.
  Never translate names from HA. States come translated from HA (`ui_translate_state()`).
- Colours and tile sizes come from `ui_layout.c` (`layout.json`), never use constants.
- Delete screens that are left; keep only the visible view alive.

## References

- [references/api-and-config.md](references/api-and-config.md): v8 to v9 names, Kconfig,
  buffers, port setup
- [references/ui.md](references/ui.md): layout, input groups, fonts, icons, simulator
