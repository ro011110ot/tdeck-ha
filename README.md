# TDeck-HA

Standalone firmware for the LilyGO T-Deck Plus to show and control Home Assistant.

**Status:** version 0.1.1. Setup, live dashboards, control pages, graphs, languages, the
layout file, the maintenance overview and restarting Home Assistant were tested on a
T-Deck Plus. The other maintenance actions were tested in a simulator only.

## Install

Each [release](https://github.com/ro011110ot/tdeck-ha/releases) has two files with the same
firmware:

| Your T-Deck Plus | File |
| --- | --- |
| **with** the [bmorcelli Launcher](https://github.com/bmorcelli/Launcher) (recommended) | `tdeck-ha-VERSION-launcher.bin` |
| **without** the Launcher | `tdeck-ha-VERSION-standalone.bin` |

**Launcher version:** keeps your other firmware. Copy the file to the SD card or upload it in
the web page of the Launcher, and install it there. It needs a partition of 1664 KB. If an
update does not fit into the old partition, delete only `tdeckh` in the Launcher and install
again. The settings stay.

**Standalone version:** this **replaces the Launcher and its partition table and deletes all
stored settings**, also when you update, so other firmware on the device is lost. It was not
tried on a device yet, only its start in an emulator.

```bash
esptool --chip esp32s3 write-flash 0x0 tdeck-ha-VERSION-standalone.bin
```

## Access token

In Home Assistant open your profile > Security > Long-lived access tokens and create one for
the device alone. A normal user is enough for the dashboards, see
[Maintenance](#maintenance) for the rights.

## Setup

On the first start the device offers three ways, all with the same values:

1. **Phone or PC:** the device opens its own Wi-Fi with a random password and shows a QR
   code. Open `http://192.168.4.1` and fill in the form.
2. **On the device:** choose the Wi-Fi and Home Assistant, type password and token.
3. **SD card:** copy [`docs/config.example.json`](docs/config.example.json) to
   `/tdeck-ha/config.json` and fill it in.

All fields, precedence and security notes: [`docs/configuration.md`](docs/configuration.md).
Change or delete the settings later in the menu under Settings.

Dashboards, views and cards are read from Home Assistant, nothing is built into the code.
The language follows Home Assistant ([languages](docs/languages.md)). Columns, colours,
menu and hidden cards can be changed with a file ([layout](docs/layout.md)).

| Input | Action |
| --- | --- |
| Trackball, Enter | Move, activate |
| Left, right on a value | Decrease, increase. Enter types the value |
| Hold the trackball, `h` | Hold action or details |
| Backspace | Back |
| `m`, `n`, `p` | Menu, next view, previous view |

## Maintenance

Off by default. Turn it on under Menu > Settings and choose a PIN with 4 to 8 digits. After
three wrong attempts the next one has to wait 30 seconds, then twice as long each time, up
to one hour. The area locks itself after two minutes without input. A forgotten PIN can only
be removed with "Reset all settings".

It shows version, updates, repairs and the last errors, and can check the configuration,
reload YAML, create a backup, install updates, and restart apps, Home Assistant or the host.
Only actions that your installation offers are shown. Everything that changes something asks
first. The device **cannot turn a host on again** after shutting it down.

| Token of | Dashboards | Overview | Errors and actions |
| --- | --- | --- | --- |
| a normal user (recommended) | yes | yes | no |
| an administrator | yes | yes | yes |

For maintenance create a separate administrator for the T-Deck, so that you can revoke its
token alone. The PIN protects the menu, not the token: it is stored unencrypted, see
[docs/adr/0003-secrets.md](docs/adr/0003-secrets.md).

## Known limits

- The token is stored unencrypted, see [ADR 0003](docs/adr/0003-secrets.md).
- Certificates are checked against known authorities or your own CA, but not for expiry.
- Graphs need long-term statistics, so only sensors with a `state_class` have lines.
  At most 8 graphs per view and 4 lines per graph.
- English and German are built in, see [languages](docs/languages.md) for others.
- Unsupported cards, such as maps and cameras, appear as a simple tile with type and entity.
- A message of Home Assistant may have 512 KB, a view 200 items.

## Build

Needs ESP-IDF v6.1.1, see `tools/idf.sh` for the expected paths.

```bash
tools/idf.sh idf.py -C firmware build   # for development
tools/release.sh                        # both images in dist/, from committed source
```

A pushed tag such as `v0.1.0` lets GitHub build, test and publish a release
(`.github/workflows/release.yml`). It must match the version in `firmware/CMakeLists.txt`.

Do not use `idf.py flash` on a device with the Launcher: it replaces the Launcher too.

## Layout

| Path | Content |
| --- | --- |
| `firmware/` | ESP-IDF project |
| `firmware/components/` | `board` hardware, `config` settings, `ha` client, `net` network, `ui` screens |
| `sim/` | PC simulator and unit tests |
| `tools/mock_ha/` | Mock server and end-to-end tests |
| `tools/fonts/` | Generator for fonts and icons |
| `tools/ha_probe/` | Read-only survey of the dashboards of an instance |
| `docs/adr/` | Decisions |

## Tests

```bash
cmake -S sim -B sim/build -G Ninja      # after the first firmware build
ninja -C sim/build && sim/build/test_ha
sim/build/test_config docs/config.example.json
cd tools/mock_ha && uv run pytest -n 3
```

## License

MIT, see [LICENSE](LICENSE).

## Third-party material

Montserrat (SIL Open Font License 1.1) and Material Design Icons (Apache License 2.0) are
included as generated bitmap fonts. The images contain ESP-IDF, mDNS, the WebSocket client
and `esp_lvgl_port` (Apache License 2.0), LVGL and cJSON (MIT), and other libraries that come
with ESP-IDF.
