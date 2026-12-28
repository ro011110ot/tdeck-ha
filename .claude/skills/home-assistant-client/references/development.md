# Development

## Mock server (planned, phase 4)

Python with `uv`, line length 88. Scenarios: wrong token, dropped connection, large config,
unknown card, `config_not_found`, HA restart. Maintenance calls are recorded, not executed.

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
