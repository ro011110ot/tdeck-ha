## Which file do I need?

| Your T-Deck Plus | Download | Install |
| --- | --- | --- |
| **With** the [bmorcelli Launcher](https://github.com/bmorcelli/Launcher) | `tdeck-ha-@VERSION@-launcher.bin` | In the Launcher, from the SD card or its web page. Other firmware and settings stay. |
| **Without** the Launcher | `tdeck-ha-@VERSION@-standalone.bin` | By USB to address `0x0`. **Deletes the Launcher, other firmware and all settings on the device.** |

Both files contain the same firmware. Do not mix them up: the Launcher file does not start
when it is written to `0x0`, and the standalone file is not meant for the Launcher.

### Launcher version

Copy the file to the SD card or upload it in the web page of the Launcher, and install it
there. If an update does not fit, delete only `tdeckh` in the Launcher and install again.

### Standalone version

```bash
esptool --chip esp32s3 write-flash 0x0 tdeck-ha-@VERSION@-standalone.bin
```

Every installation this way, also an update, deletes the settings. The standalone version
was **not tested on a real device yet**, only its start in an emulator.

`SHA256SUMS` contains the checksums of both files. Setup and access token:
[README](https://github.com/ro011110ot/tdeck-ha/blob/v@VERSION@/README.md).
Wi-Fi password, access token and PIN are stored **unencrypted** on the device.
