# ADR 0002: No Home Assistant plugin

- Status: accepted (2026-12-28)
- Date: 2026-12-28

## Decision

The firmware uses the WebSocket API of Home Assistant directly. There is no custom
integration, because the survey found no gap that needs one.

## Evidence

Read-only survey of the real instance (Home Assistant 2026.12.3) with `tools/ha_probe`,
plus one-off read-only scripts for card details, state snapshots and graph data. The
token belonged to an admin. That the commands below work **without** admin rights was
only read in the Home Assistant source, not tested.

| Dashboard | Config | Views | Entities | Content |
| --- | --- | --- | --- | --- |
| Rooms | 8,688 bytes | 2 | 52 | tiles, lists, 1 graph, 2 custom cards |
| Weekly schedule | 5,935 bytes | 2 | 38 | lists of times and switches |
| Systems | 4,220 bytes | 1 | 19 | gauges, tiles, graphs |
| Map | 76 bytes | 0 | 0 | strategy `map` |
| Default | none | - | - | `config_not_found` |

74 cards in total, 2 of them custom. All views have the type `sections`.

| Response | Size |
| --- | --- |
| Largest first snapshot of `subscribe_entities` for one view (38 entities) | 9,175 bytes |
| `config/area_registry/list` (3 areas) | 733 bytes |
| `config/device_registry/list` (30 devices) | 23,500 bytes |
| `config/entity_registry/list_for_display` (186 entities) | 26,902 bytes |
| `get_services` (68 domains) | 68,389 bytes |
| Largest graph, `history/history_during_period` | 1,111,187 bytes |
| Same graph, `recorder/statistics_during_period`, 5 minute mean | 58,903 bytes |

## Gaps and how the device closes them

| Gap | Solution without a plugin |
| --- | --- |
| Default dashboard without stored config | Area view from the registries |
| `map` strategy | Notice and area view. A map is out of scope |
| `custom:light-entity-card` | Treat as `light`, it has a normal `entity` |
| `custom:better-thermostat-normal-climate-card` | Treat as `thermostat`, same reason |
| Other custom or unknown cards | Placeholder tile with type and entity |
| Raw history too large for a graph | Statistics, about 288 points per day and line |

Statistics exist only for sensors with a `state_class`. All sensors in the surveyed graphs
returned data. A sensor without statistics shows its current value and no line.

## Card types by priority

| Priority | Card | Used | Notes |
| --- | --- | --- | --- |
| 1 | `sections` view, `grid` section, `heading` | 22 headings | one with an entity badge |
| 1 | `tile` | 20 | features `toggle`, `light-brightness`, `light-color-temp` |
| 1 | `entities` | 16 | 76 rows: 48 `input_datetime`, 28 `input_boolean` |
| 1 | `gauge` | 9 | all with `needle` and `severity` |
| 1 | the two custom cards | 2 | mapped to `light` and `thermostat` |
| 2 | `history-graph` | 5 | 1 to 24 hours, up to 4 lines |
| 2 | tile feature `trend-graph` | 5 | 1 hour |
| 2 | view `badges` | 13 | compact row at the top |
| 3 | `button`, `glance`, `sensor`, stacks | 0 | required by the specification |

`light` and `thermostat` as standard cards are not used either, but the custom cards need
the same detail screens. Actions in use: `more-info`, `toggle` and `perform-action`
(`script.toggle`). `visibility` with a `state` condition occurs once. `confirmation`,
`navigate` and `url` do not occur, but stay supported as specified.

## Consequences

- Editing `input_datetime` becomes a main function. The original specification does not
  list it.
- `history-graph` and `trend-graph` are added to the scope, after priority 1.
- Undocumented commands stay in one module, because Home Assistant can change them.
- JSON goes to PSRAM with a size limit. `get_services` is the largest response in regular
  use, so it is filtered while it is parsed or read only for the maintenance area.
- Reconsider a plugin only for a concrete card that matters and has no `entity` to map.
