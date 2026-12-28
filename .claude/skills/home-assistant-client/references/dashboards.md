# Dashboards

## Structure

`{"views": [...]}` or `{"strategy": {...}}`. A view has `cards`, or `sections` whose items
have `cards`, or its own `strategy`; also `title`, `path`, `icon`, `subview`, `visible`,
`badges`, `header`. Sections can nest further `sections`.

- `strategy` at dashboard, view or section level: the browser computes the cards. Show the
  area view instead.
- `config_not_found`: automatically generated dashboard. Show the area view.
- `custom:light-entity-card` maps to `light`, and
  `custom:better-thermostat-normal-climate-card` to `thermostat`.
- Other `custom:*` or unknown types: placeholder tile with type and entity, never an error.
- Honour `visibility` and `disabled` on cards and sections. Conditions that cannot be
  evaluated: show the card.

## Cards

| Type | Key fields |
| --- | --- |
| `tile` | `entity`, `primary`, `secondary`, `icon`, `color`, `features` |
| `button` | `entity` optional, `name`, `icon`, `show_state` |
| `entities` | `entities`: strings or row objects, `title` |
| `glance` | `entities`, `columns` |
| `light`, `thermostat`, `sensor` | `entity`, `name` |
| `gauge` | `entity`, `attribute`, `min`, `max`, `severity`, `segments` |
| `history-graph` | `entities`, `hours_to_show`, `title` |
| `heading` | `heading`, `heading_style`, `icon`, `badges` |
| `grid`, `vertical-stack`, `horizontal-stack` | `cards`: flatten |

Priorities and the real usage counts: `docs/adr/0002-ha-integration.md`. The most common
row in `entities` is `input_datetime`. Write it with `input_datetime.set_datetime`; the
attributes `has_date` and `has_time` tell which parts it has.

Graphs (`history-graph`, tile feature `trend-graph`): use
`recorder/statistics_during_period` with `period: 5minute` and `types: ["mean"]`. Raw
history reached 1.1 MB for one card. No result for an entity: show the value without a line.

`name` may be a string, an object or a list. On `tile`, `name`, `hide_state` and
`state_content` are deprecated but still occur.

## Actions

`tap_action`, `hold_action`: `toggle`, `perform-action`, `more-info`, `navigate`, `url`,
`assist`, `none`, `fire-dom-event`.

- Accept old `call-service` with `service` and `service_data` as well as `perform_action`
  and `data`.
- `confirmation` is an object with optional `text`, `title`, `confirm_text` and
  `dismiss_text`. Its presence means: ask first.
- `url`, `assist` and `fire-dom-event` cannot run on the device: show a short notice.
