# Maintenance

| Action | Admin | Parameters |
| --- | --- | --- |
| `homeassistant.check_config` | yes | |
| `homeassistant.reload_all` | yes | |
| `homeassistant.restart` | yes | |
| `backup.create_automatic` | yes | Needs configured automatic backups |
| `update.install` | **no** | `entity_id`, optional `version`, `backup` |
| `hassio.app_restart` | yes | `app`: slug |
| `hassio.host_reboot`, `hassio.host_shutdown` | yes | |

- `update.install` only needs control rights on the entity. A non-admin token can install
  updates, so the PIN protects the device menu, not the account.
- Older HA versions offer `hassio.addon_restart` with `addon` instead of `app_restart`.
  Read `get_services` at run time and hide what is missing.
- Run `check_config` before every restart and stop on errors.
- Every action needs a PIN and a confirmation that names the consequence. Host shutdown
  also warns that the T-Deck cannot turn the VM back on.

## Accounts

1. Normal user: dashboards and control. Maintenance mostly unavailable.
2. Separate admin user only for the T-Deck: with maintenance.

Each token can be revoked on its own in HA. Use a token of its own for the device.
