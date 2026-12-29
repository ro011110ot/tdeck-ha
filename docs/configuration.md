# Configuration

Copy `config.example.json` to `/tdeck-ha/config.json` on the SD card (FAT32) and fill it in.
The setup web page and the settings on the device change the same values.

| Field | Meaning | Default |
| --- | --- | --- |
| `wifi.ssid`, `wifi.password` | Network. Empty password: open network | required |
| `home_assistant.url` | Base URL. `http://` sends the token unencrypted | required |
| `home_assistant.token` | Long-lived access token | required |
| `home_assistant.dashboard` | URL path of the start dashboard, empty: default | empty |
| `home_assistant.ca_file` | PEM file of an own CA in the same folder, up to 3071 bytes | none |
| `home_assistant.ca_cert` | The same certificate as text | none |
| `device.name` | Name shown on the device | `T-Deck` |
| `device.pin` | 4 to 8 digits, protects the maintenance area | none |
| `device.timezone` | POSIX time zone | Central Europe |
| `device.language` | Code such as `de`, see [languages](languages.md). Empty: as in Home Assistant | empty |
| `device.brightness` | 1 to 16 | 12 |
| `device.display_timeout` | Seconds until the display turns off, 0: never | 60 |
| `maintenance.enabled` | Show the maintenance area | `false` |

Name, time zone and CA cannot be changed on the device, only with the file. The web page
can also change the CA. PIN and maintenance switch are in the settings and in the
maintenance area of the device. File and web page can set the first PIN, but they cannot
replace an existing one unless the access token changes too.

Missing fields keep their value. Unknown fields and wrong values are reported by name, and
then nothing is imported.

## File or stored settings: what counts?

1. The settings stored in the device (NVS) always count.
2. Without stored settings the device imports the file at the start, also after a reset.
3. If the file was changed since the last import, the device asks at the start whether to
   import it. If you decline, it asks again only after the next change.
4. After an import the device offers to remove password, token and PIN from the file.

"Reset all settings" on the device deletes only the settings of this firmware.

## Security

Password, token and PIN are stored **unencrypted** in the device
([ADR 0003](adr/0003-secrets.md)). If you lose it, delete the token in Home Assistant and
change the Wi-Fi password.
