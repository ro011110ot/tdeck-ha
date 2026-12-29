# bmorcelli Launcher

Source: `bmorcelli/Launcher` commit d08b8a3 (after 3.1.0). An installed older version may
differ, so check the version on the device.

## Images

| File | Purpose | First byte at |
| --- | --- | --- |
| `build/<project>.bin` | App only, for the Launcher | 0xE9 at 0x0 |
| `build/merged.bin` | Bootloader, table and app, direct flash to 0x0 | table 0xAA50 at 0x8000 |

The Launcher looks for a partition table at 0x8000 in the file. Without one it treats the
file as an app, measures the image, creates or reuses an app partition, verifies the image
and selects it as boot partition. Prefer the app-only file: SD card or Launcher WebUI.

`merged.bin` written to 0x0 replaces the Launcher, its table and the list of installed
firmware. Only for users without a Launcher.

## Installing next to other firmware

- Enough free flash: the Launcher adds a partition and changes nothing else.
- Not enough: it shows a menu that starts with `Need ...`. Entries `Use <name> partition`
  and `Remove ...` delete that firmware or data.
- Exception: if no other firmware is installed but old data partitions are, it may remove
  those (FAT or SPIFFS) without asking.
- The Launcher sizes the partition for the image, rounded up to 64 KB (seen: 1603 KB image,
  1664 KB partition). A later image that is larger needs a new partition: delete `tdeckh`
  in the Launcher and install again. The settings are in NVS and survive that.
- A larger image can get a new partition next to the old one with the same name. The log
  line `tdeck-ha ... in partition` shows which one runs.
- After a restart the last installed firmware starts, unless Enter or the trackball is
  pressed on the Launcher start screen.

## Default 16 MB table (`support_files/custom_16Mb.csv`)

| Name | Offset | Size |
| --- | --- | --- |
| nvs | 0x9000 | 0x5000 (20 KB) |
| otadata | 0xE000 | 0x2000 |
| app0 (Launcher, subtype test) | 0x10000 | 0x180000 |
| coredump | 0x190000 | 0x10000 |

Other partitions are created at run time. Therefore:

- Find partitions with `esp_partition_find_first()`. Never assume offsets or a data
  partition of our own; the SD card is the only file storage.
- Use one NVS namespace of our own and store little. Erase only keys in that namespace.
  It is `tdeck_ha`: `config` (JSON blob), `file_crc` (last seen file on the SD card),
  `language` (last one used) and `pin_failures` (wrong PINs since the last right one).
- Call `esp_wifi_set_storage(WIFI_STORAGE_RAM)` so the Wi-Fi driver does not write its
  shared namespace. `CONFIG_ESP_WIFI_NVS_ENABLED` and
  `CONFIG_ESP_PHY_CALIBRATION_AND_DATA_STORAGE` are off for the same reason.
