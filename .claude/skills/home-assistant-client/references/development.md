# Development

## Code and tests

- `firmware/components/ha`: `ha_client.c` (session, requests, reconnect), `ha_dashboard.c`
  (cards to items, visibility), `ha_areas.c` (area view), `ha_entities.c` (states),
  `ha_translations.c` (states in the user's language), `ha_maintenance.c` (overview and
  jobs; uses the client through `ha_client_private.h`). No
  ESP-IDF, no LVGL. The caller provides transport and lock, see `ha_client.h`.
- `sim/tests/test_ha.c`: unit tests with a fake transport.
- `tools/mock_ha`: mock server with invented fixtures and end-to-end tests; `test_maintenance.py` for the maintenance area. Covered: wrong
  token, lost connection, restart, large config, unknown card, `config_not_found`,
  rejected action. The mock fails if a client subscribes with an empty `entity_ids`.
- Limits: 512 KB per message, 200 items per view.
- While Home Assistant starts, `lovelace/config` may answer `unknown_command`: retry.

## MCP

- For development only. Read with it; ask before any tool that writes.
- `ha-mcp` 10.0.0 is connected as `ha-local`. On 2026-12-28 Read Only Mode was **off**, so
  the server itself does not stop writes. The user decided to keep using it as it is
  (no separate read-only entry), so the approval rule is the only safeguard.
- Its URL contains a secret path. Never print or commit it.

## Custom integration (only if ADR 0002 requires one)

- One integration per repository in `custom_components/<domain>/`.
- `manifest.json` needs `domain`, `name`, `version`, `documentation`, `issue_tracker` and
  `codeowners` for HACS; `version` is mandatory for custom integrations.
- `hacs.json` in the repository root and brand assets with at least `icon.png`.
- Config Flow and tests are required by this project. The firmware must work without it.
