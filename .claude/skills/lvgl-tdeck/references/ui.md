# UI

## Layout for 320x240

Project conventions, to be refined in the simulator:

- Status bar 20 px; content 320 x 220, vertical scrolling only.
- Tiles in two columns, at least 44 px high. Lists use full-width rows.
- Long names: `LV_LABEL_LONG_MODE_DOTS`, not wrapping.

## Input

- One `lv_group_t` per screen; assign it with `lv_indev_set_group()`.
- The trackball becomes a keypad input device: directions send `LV_KEY_*`, click sends
  `LV_KEY_ENTER`. `lv_gridnav_add()` moves the focus in two dimensions inside a container.
- The keyboard is a second keypad device in the same group.
- A dialog gets its own group; restore the old one when it closes.

## Fonts and icons

- Built-in Montserrat fonts contain only 0x20-0x7F, the degree sign and the bullet, plus
  symbols. **They have no umlauts.**
- Generate fonts with `lv_font_conv` (npm, run through `npx`). It is not installed yet and
  the call below is untested:

```bash
npx lv_font_conv --bpp 4 --size 14 --font Montserrat-Medium.ttf -r 0x20-0x7F,0xA0-0xFF,0x20AC --format lvgl --no-compress -o font_14.c
```

- HA icons are `mdi:*` names. Build one font from Material Design Icons with a fixed
  subset, a name-to-code table and a fallback icon.

## Simulator

`sim/` builds UI sources for the PC with a fake board. It uses the LVGL sources of the
firmware build, so build the firmware first. `bringup_shot` renders without a window into
memory, sends simulated input, checks the result and saves an image:

```bash
cmake -S sim -B sim/build -G Ninja -DCMAKE_C_COMPILER_LAUNCHER=ccache
ninja -C sim/build
sim/build/bringup_shot ok out.ppm
```

Always look at the image. An interactive window with `LV_USE_SDL` and a mock Home
Assistant follow in phase 4, step 2.
