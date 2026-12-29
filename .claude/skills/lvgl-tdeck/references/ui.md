# UI

## Code

`firmware/components/ui`: `ui.c` (status bar, pages, focus, dialogs), `ui_view.c` (items of
a dashboard view), `ui_setup.c` (setup assistant, settings, text input), `ui_format.c`
(states to text, icon and colour), `ui_details.c` (page of an entity), `ui_chart.c`
(graphs), `ui_layout.c` (`layout.json`), `ui_language.c` (texts), `ui_maintenance.c` (PIN,
overview, actions, progress). It knows only LVGL, `ha` and `config`.

- `ui_platform_t` is what the screens want from the device. Its functions run with the UI
  lock and must return at once; answers come back through `ui_networks_found()` and so on.
  `firmware/main/main.c` and `sim/platform.c` implement it.
- Setup edits a draft. It is saved only after a successful connection and the choice of a
  dashboard; closing the setup restores the connection with the saved settings.

- `ui_client_changed()` only sets flags; a 30 ms timer does the work. Until then the items
  of the old view may be freed: callbacks check `ui_view_is_outdated()` first.
- Pages are a stack. Delete them with `ui_pop_page()`, which is safe inside their own events.
- Labels with `LV_LABEL_LONG_MODE_DOTS` return the **shortened** text from
  `lv_label_get_text()`. Never read a name back from a label.

- `ui_ask()` for every action with consequences; "Cancel" has the focus.
- The simulator shortens the PIN delay and the automatic lock, see `sim/CMakeLists.txt`.

## Layout for 320x240

- Status bar 22 px, tiles in two columns (46 px high), full-width rows (34 px), gap 6 px.
- Names use 14 px and fall back to 12 px in tiles. Badges end with a new flex line.
- Values from before a connection loss get a dark veil, not layered opacity: that would
  need extra draw memory on the device.

## Input

- `ui_target()` creates everything that can be focused and activated. Touch and keys use
  the same events: `LV_EVENT_SHORT_CLICKED` and `LV_EVENT_LONG_PRESSED`.
- Trackball and keyboard call `ui_key()`. The focus moves to the closest target in the
  wanted direction, so there are no LVGL groups.
- Keyboard characters go to `ui_character()`: text input first, then shortcuts.
- Default for a tap: toggle for light, switch, input_boolean, fan and humidifier, details
  for everything else. Locks always ask first.

## Fonts and icons

- `uv run --no-project tools/fonts/build_fonts.py` generates Montserrat with umlauts and
  the icons listed in `tools/fonts/icons.txt`. Unknown icons show `shape`.
- LVGL's built-in fonts have no umlauts.

## Simulator

`sim/` builds the `ha` and `ui` components for the PC with strict warnings and sanitizers.
Build the firmware first, because it downloads LVGL and cJSON.

```bash
cmake -S sim -B sim/build -G Ninja -DCMAKE_C_COMPILER_LAUNCHER=ccache
ninja -C sim/build && sim/build/test_ha
cd tools/mock_ha && uv run pytest -n 3     # screenshots in sim/build/shots
```

Always look at the screenshots. For a window, start `uv run mock_ha.py` in
`tools/mock_ha`, then `sim/build/tdeck_sim http://127.0.0.1:8123` or `tdeck_sim setup`. Keys:
arrows, enter, backspace, `m` menu, `h` hold, `n`/`p` view. The window mode is built, but
was not tried yet.
