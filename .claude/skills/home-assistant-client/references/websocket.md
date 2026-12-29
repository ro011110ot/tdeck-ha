# WebSocket API

## Session

1. Server: `auth_required` with `ha_version`.
2. Client: `{"type": "auth", "access_token": "..."}` within 10 seconds.
3. Server: `auth_ok`, or `auth_invalid` and disconnect.
4. Every command has an integer `id`. IDs must **strictly increase** per connection;
   otherwise HA answers `id_reuse`.
5. The server sends WebSocket pings every 55 s. Additionally send `{"type": "ping"}`.

Do not enable `coalesce_messages`: it bundles messages into arrays and larger frames.

## Commands

| Command | Admin | Use |
| --- | --- | --- |
| `auth/current_user` | no | Is this an admin account? |
| `lovelace/dashboards/list` | no | Dashboard list, items carry `require_admin` |
| `lovelace/config` | no | Optional `url_path`; error `config_not_found` |
| `subscribe_entities` | no | `entity_ids` filter |
| `unsubscribe_events` | no | `subscription`: id of the subscribe command |
| `call_service` | per action | |
| `get_services`, `get_config` | no | Available actions, HA version |
| `config/area_registry/list` | no | Area view |
| `config/entity_registry/list_for_display` | no | Compact registry |
| `config/device_registry/list` | no | Device to area |
| `repairs/list_issues` | no | |
| `system_log/list` | yes | |
| `backup/info` | yes | |
| `supervisor/api` | yes | |

An empty `entity_ids` list means **all entities**. Never subscribe with an empty list.

## `subscribe_entities` events

- `a`: added, `{entity_id: {"s": state, "a": attributes, "c": context, "lc": ..., "lu": ...}}`
- `c`: changed, `{entity_id: {"+": {...}, "-": {"a": ["removed_attribute"]}}}`; `+` holds
  only changed fields, so merge attributes
- `r`: removed, list of entity IDs

`lu` is left out when it equals `lc`. `c` is a string or an object; ignore it. The first event is a full `a` snapshot; after a
reconnect, replace the old state with it.

## Language

Checked in core 2026.12.3 (`frontend/storage.py`, `frontend/__init__.py`):

- `frontend/get_user_data` with `key: language` returns `{"value": {"language": "de"}}`, or
  `null` if the user never chose one. Then use `language` from `get_config`.
- `frontend/get_translations` with `language`, `category: entity_component` and a list
  `integration` returns `{"resources": {"component.light.entity_component._.state.on": ...}}`.
  Instead of `_` there can be a device class. Always send `integration`.
