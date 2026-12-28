# Hardware

Sources: `Xinyuan-LilyGO/T-Deck` (`examples/UnitTest/utilities.h`, `boards/T-Deck.json`,
`examples/Keyboard_ESP32C3`) and `bmorcelli/Launcher` commit d08b8a3
(`boards/lilygo-t-deck`), read 2026-12-28.

ESP32-S3, 240 MHz, 16 MB flash, 8 MB octal PSRAM.

| Function | GPIO |
| --- | --- |
| Peripheral power | 10, HIGH first |
| Shared SPI | SCK 40, MOSI 41, MISO 38 |
| Display ST7789 320x240 | CS 12, DC 11, backlight 42, no reset pin |
| SD card | CS 39 |
| LoRa SX1262 (unused) | CS 9, BUSY 13, RST 17, DIO1 45 |
| I2C | SDA 18, SCL 8 |
| Touch GT911 | INT 16, address 0x5D or 0x14: scan |
| Keyboard | I2C 0x55, INT 46 |
| Trackball | 3, 2, 15, 1; click 0 |
| Battery ADC | 4 |
| GPS (unused) | 43, 44 |

GPIO 26 to 37 belong to flash and octal PSRAM. Do not use them.

## Power-up order

1. GPIO 10 HIGH.
2. CS 12, 39 and 9 HIGH, before the SPI bus is initialised.
3. Display can start; wait about 500 ms before talking to the keyboard.

Display, SD and LoRa share one bus. Attach display and SD to the same `spi_master` host;
the driver arbitrates between its devices. Never drive the bus from outside the driver.

## Display and backlight

- Landscape: `swap_xy` and `mirror_x`. Touch reports portrait: `x = raw_y`,
  `y = 239 - raw_x` (Launcher and LilyGO use the same mapping on the Plus).
- GPIO 42 drives a chip with 16 brightness steps that counts pulses. Use
  `board_backlight_set()`, not PWM: a low phase over about 3 ms switches it off.

## SD card

Mount it before the display starts: a card that is not yet in SPI mode can answer other
traffic. `board_sd_poll()` tries 20 MHz, then 4 MHz, and never formats. ESP-IDF reads
FAT32, not exFAT.

## Battery

GPIO 4 through a 1:1 divider, calibrated ADC. There is no charge status signal.
Device tested: 4.05 V on battery, 4.47 V with USB. A lithium cell never exceeds about
4.25 V, so a higher reading means that USB power is connected.

## Keyboard (own ESP32-C3)

- Read 1 byte: ASCII of the pressed key, 0 for none. Device tested: 0x08 backspace, 0x0D enter,
  0x20 space. There are no umlaut keys.
- `0x01 <duty>`: backlight, 0 to 255. `0x02 <duty>`: Alt+B default, must exceed 30.
- `0x03` raw matrix mode, `0x04` key mode. Older keyboard firmware may lack these.
- Never send 0x20 to 0x23: they drive the keyboard's firmware update.

## Trackball

Falling-edge pulses, pull-ups on. **Device tested:** GPIO 3 up, 15 down, 1 left, 2 right.
GPIO 0 is also the boot strap pin: held during reset, it enters download mode.
