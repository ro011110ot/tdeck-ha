# Layout

What is shown comes from the dashboards in Home Assistant. The optional file
`/tdeck-ha/layout.json` on the SD card changes how it looks. Start with
[`layout.example.json`](layout.example.json); every field is optional.

| Field | Meaning | Default |
| --- | --- | --- |
| `columns` | Tiles next to each other, 1 to 3 | 2 |
| `tile_height` | 40 to 100 pixels | 46 |
| `badges` | Show the badges at the top of a view | `true` |
| `colors` | `#RRGGBB` for `background`, `surface`, `pressed`, `text`, `dim`, `focus`, `active`, `good`, `warning`, `error` | dark |
| `menu` | URL paths of the dashboards in the menu, in this order | all |
| `dashboards.PATH.columns` | Columns of one dashboard | `columns` |
| `dashboards.PATH.hide` | Entity IDs, card types or headings that are not shown | none |

`PATH` is the URL path of the dashboard, `lovelace` for the default one. The file is read at
the start, so the card must stay in the device. A mistake is shown with the name of the
field, and then the default layout is used. With 3 columns tiles have no trend line.
