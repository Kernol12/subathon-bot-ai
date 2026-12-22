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
  --deployment /etc/subathon/server/deployment/record
```

The protected [deployment record](native/README.md#deployment-record) binds the installation
to the HTTPS origin and the edge's private HTTP destination, `127.0.0.1:18080`.
Without `--deployment FILE` the native Host uses ephemeral loopback ports and
disables network sign-in and remote owner setup.

Use the `deployment.release` file that the Host build places beside `subathon-server`.
[deployment.example](native/deployment.example) is **format only**. Install the
[matching runtime libraries and drop-in](native/README.md#builder-handoff)
and fill the three site fields while stopped. **Keep public access closed**
until you complete the [record, isolation and readiness checks](native/README.md#deployment-record).

Reuse the same installation ID and database on restart. An empty database is initialized without creating an owner or starting a timer. If initialization was interrupted after migration and the identity is missing, startup refuses with `installation.missing`. It never recreates the identity on restart.

### Initial owner setup with the native Host

While the server is running, use the same system account and replace `DIR` with
the runtime directory passed to that server. Before issuing a setup code or
an overlay link, set the [library and plugin paths](native/README.md#builder-handoff).

```sh
/opt/subathon/bin/subathon-server issue-setup-code --runtime-directory DIR
```

The command reads no password. On success it prints the single-use setup code and its UTC expiry to standard output and exits with status 0. The code expires after 15 minutes. Issuing another code invalidates the previous one. A refusal prints `owner exists`, `busy` or `unavailable`. The command exits with a nonzero status if it cannot issue a code.

### OBS overlay links

With a verified HTTPS deployment, run either command as the server user with the same runtime directory. You can issue links before setting up the owner.

```sh
/opt/subathon/bin/subathon-server issue-overlay-link timer --runtime-directory DIR
/opt/subathon/bin/subathon-server issue-overlay-link progress --runtime-directory DIR
```

Keep the entire link secret. Copy the one line printed on success into the corresponding OBS browser source. Issuing a new link replaces the old link for that overlay immediately. The other overlay keeps its link. If delivery fails, the replacement may already have committed. Issue another link explicitly if you need one.

### Build without the native Host

This build can write to the database, including a Freeze checkpoint on restart. It has no HTTP host or signal handling yet (#1467). After successful local startup it reports `host.unavailable`, drains and closes the writer, and exits with a nonzero status.
