# Languages

The device uses the language of the Home Assistant user, or of the system if the user never
chose one. Settings, Language on the device or `device.language` in `config.json` override
it.

| Text | Source |
| --- | --- |
| States such as "Open" or "Heating" | Home Assistant, in all of its languages |
| Names of dashboards, entities and options | Home Assistant, as you entered them |
| Texts of this firmware | English and German built in, others from the SD card |

## Add a language

```bash
uv run --no-project tools/check_languages.py --template > fr.json
uv run --no-project tools/check_languages.py fr.json
```

Fill in the right side of each line, keep placeholders such as `%s` in the same order, and
copy the file to `/tdeck-ha/languages/fr.json`. The name is the language code of Home
Assistant. Empty or missing texts stay English; entries with other placeholders are ignored.
`_decimal` is the decimal separator, `.` or `,`. Files are limited to 32 KB. The card must
stay in the device, it is read at every start. A file named `de.json` changes German texts.

The fonts contain Latin and Cyrillic letters. Greek, Arabic, Hebrew and Asian languages
need another font. Weekdays and dates have the order day, month, year in all languages.

States of integrations with own translations (`translation_key`) are shown as identifiers.
