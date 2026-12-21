# Deploy module

Docker Compose, Podman Quadlet and native Ubuntu Linux x86-64/Caddy. Preserve state and credential/backup key boundaries. Windows installation-free ZIP, Linux bundled archive/Arch PKGBUILD. No production deployment scripts are supplied as proven. Packaging/restore tests require actual target environments.

The bundled Caddy edge needs Python 3.12 or newer at `/usr/bin/python3`, standard library only; see [caddy/README.md](caddy/README.md). It runs under its own dedicated system user, with no login, used by no other program.

## Server file

The server reads one owner-edited JSON server file at start; its format is the contract in `server/include/subathon/server/server_file_configuration.hpp`. Use revision 2 (`"revision": 2`) and enter both of these keys **before the first Start**:

- `providers.streamelements.channel_id`: the StreamElements channel id;
- `providers.twitch.installation_callback_url`: the Twitch callback URL (`https://...`).

Once a subathon has started, the server binds the exact file it was started with. Adding or changing either key, or any other byte of the file, after the first Start leaves the application unavailable with the reason `configuration.changed-after-start`. That reason maps to the operator message id `configuration.changed_after_start` (`localization/messages.json`), which says the same thing.

## Linux startup example

Copy [server.example.json](server.example.json) to `server.json` and edit it for your event. All values are examples, including EUR, one hour of Main time, two minutes of fresh grace, milestones at 100 and 250.5 points, and a minute added for a tier `1000` subscription or a cheer of at least 100 bits. The sample omits the two optional provider keys above. Each missing key leaves its own provider setup unavailable. Keep credentials out of this file.

The [native systemd layout](native/README.md) uses the host-enabled
`subathon_server` target. Its service passes this argument list directly to the
executable. The credential option names a protected file. Never pass the key itself.

```text
/opt/subathon/bin/subathon-server
  --configuration /etc/subathon/server/server.json
  --database /var/lib/subathon/state/store.sqlite
  --installation example
  --runtime-directory /run/subathon-server
  --credential-key /etc/subathon/keys/credential.key
```

This is the deployment contract. The four-option parser at #1464 rejects the
fifth pair pending #1469. Keep the pair in the unit. The #1467 host uses ephemeral
loopback ports with network authentication disabled until the deployment inputs
and assembled server are available (#1497, #1306). The build without a host can
write a Freeze checkpoint, reports `host.unavailable` after successful startup,
drains the writer and exits unsuccessfully.

Reuse the same installation ID and database on restart. An empty database is initialized without creating an owner or starting a timer. If initialization was interrupted after migration and the identity is missing, startup refuses with `installation.missing`. It never recreates the identity on restart.
