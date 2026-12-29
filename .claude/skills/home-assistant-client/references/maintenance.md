# Maintenance

| Action | Admin | Parameters |
| --- | --- | --- |
| `homeassistant.check_config` | yes | |
| `homeassistant.reload_all` | yes | |
| `homeassistant.restart` | yes | |
| `backup.create_automatic` | yes | Needs configured automatic backups |
| `update.install` | yes | `entity_id`, optional `version`, `backup` |
| `hassio.app_restart` | yes | `app`: slug |
| `hassio.host_reboot`, `hassio.host_shutdown` | yes | |

- Admin rights and errors were checked in the source of core 2026.12.3. Older versions
  allowed `update.install` for normal users. The PIN protects the device menu, not the
  account: who has the token can do everything the user may do.
- `check_config`, `reload_all` and `restart` check the configuration themselves. An error
  is a failed service call with the reason in `error.message`.
- `update.install`: feature 1 is INSTALL, 4 PROGRESS, 8 BACKUP. `backup: true` without
  feature 8 is an error.
- `backup.create_automatic` answers only after the backup is finished.
- Older HA versions offer `hassio.addon_restart` with `addon` instead of `app_restart`.
  Read `get_services` at run time and hide what is missing.
- Run `check_config` before a restart of Home Assistant or the host and stop on errors.
- After a restart poll `get_config` until `state` is `RUNNING`.
- Every action needs a PIN and a confirmation that names the consequence. Host shutdown
  also warns that the T-Deck cannot turn the VM back on.

## Code

`ha_maintenance.c` loads the overview one request at a time (`ha_load_step_t`) and runs one
job at a time (`ha_phase_t`). A lost connection is part of restart, shutdown, update and app
restart; for other jobs the result is unknown. Jobs are never repeated after a reconnect.
`ui_maintenance.c` has PIN, pages, questions and progress.

| Data | Command | Admin |
| --- | --- | --- |
| Rights | `auth/current_user` | no |
| Updates | `config/entity_registry/list_for_display`, `subscribe_entities` | no |
| Actions | `get_services` (large; over 512 KB the actions stay hidden) | no |
| Repairs | `repairs/list_issues` | no |
| Errors | `system_log/list` | yes |
| Apps | `supervisor/api` with `/addons` | yes |

## Accounts

1. Normal user: dashboards and control. Maintenance mostly unavailable.
2. Separate admin user only for the T-Deck: with maintenance.

Each token can be revoked on its own in HA. Use a token of its own for the device.
