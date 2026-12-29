---
name: home-assistant-client
description: Home Assistant WebSocket client for the T-Deck firmware. Use when working on authentication, dashboards (lovelace/config), entity subscriptions, card mapping, service calls, maintenance actions, permissions, the mock server, or when reading the real Home Assistant instance through scripts or MCP.
---

# Home Assistant client

Verified 2026-12-28 against `home-assistant/core` dev commit e88c07c (2027.1 dev) and
`home-assistant/frontend` dev. The survey in `tools/ha_probe`
ran read-only against the user's instance (2026.12.3). The C client was tested against the
mock, and by the user on the device against that instance: dashboards, switching,
maintenance overview, configuration check and restart.

## Rules

- The firmware speaks the WebSocket API at `/api/websocket`. It never speaks MCP.
- Real instance: reading is allowed. Anything that changes state (switching, restart,
  backup, update, install) needs the user's approval each time, by script or by MCP.
- Maintenance actions are tested against the mock only.
- Tokens and Wi-Fi passwords never enter git, logs, fixtures or chat. Fixtures from the
  real instance are anonymised first.
- `lovelace/config` and `subscribe_entities` are undocumented. Keep them in one module and
  handle every error.
- `auth_invalid` is final: stop and ask for a new token. HA counts failed logins and may
  ban the address, so never retry with the same token. `ha_client_set_enabled()` clears
  this state: call it only after new settings or on the user's request, not when Wi-Fi
  returns.

## References

- [references/websocket.md](references/websocket.md): session, commands, permissions,
  compressed states
- [references/dashboards.md](references/dashboards.md): schema, cards, actions
- [references/maintenance.md](references/maintenance.md): actions, parameters, accounts
- [references/development.md](references/development.md): mock, MCP, custom integration
