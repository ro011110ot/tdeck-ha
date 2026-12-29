# ADR 0003: Secrets are stored unencrypted

- Status: accepted (2026-12-28)
- Date: 2026-12-28

## Decision

Wi-Fi password, access token and PIN are stored unencrypted in NVS, in the namespace
`tdeck_ha`.

## Options

| Option | Protection after a loss | Disadvantage |
| --- | --- | --- |
| Unencrypted NVS (chosen) | none, USB access is enough to read it | - |
| Encrypted with the PIN | low, a short PIN is quickly guessed | PIN at every start |
| NVS or flash encryption | good | burns eFuses, cannot be undone, can break the Launcher and other firmware |

## Consequences

- The documentation recommends the token of a normal user without admin rights, and says
  what to do after a loss. The token can be revoked on its own.
- NVS is shared with the Launcher and other firmware. Any of them can read the values. The
  Launcher can show and edit NVS in its web interface.
- Secrets are never written to the log.
