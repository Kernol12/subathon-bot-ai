# Native Linux layout

Target platform is Ubuntu 24.04 LTS on x86-64 with systemd, unified cgroups,
procfs and Python 3.12 or newer at `/usr/bin/python3` (standard library only).
**Keep public access closed.** The [server command](../README.md#linux-startup-example)
omits `--deployment FILE`, so network sign-in is disabled.
The component tests exercise the edge with a loopback stub. They do not verify
systemd startup, host isolation, the application or a release installation.

## Provision the site while stopped

Use dedicated non-login users `subathon-server` and `subathon-edge`, each with a
private group of the same name and no other groups. Reserve each UID for its
service. [layout.json](layout.json) lists the required owner, group and octal mode
for each path. `server` and `edge` abbreviate those account and group names.

1. Put the host-enabled server and pinned official Linux amd64 Caddy 2.10.2 in
   `/opt/subathon/bin/` as `subathon-server` and `caddy`. Install the unchanged
   [edge profile](../caddy/README.md) in `/opt/subathon/caddy/` and
   `preflight.py`, `edge_start.py` and `layout.json` in `/opt/subathon/native/`.
   Keep this release tree read-only to both services, root:root, directories and
   executables 0755 (including `launch` and `ready`), other files 0644.
2. Install the target and both services in `/etc/systemd/system/` as root:root
   0644. Set a stable installation ID in place of `example` in a root-owned
   server drop-in (directory 0755, file 0644). Clear `ExecStart=` before repeating
   the complete command with that one change. Preserve the ID across releases.
3. Mount persistent local storage at `/var/lib/subathon`. Provision its `assets/`
   and `state/` directories for the server. **Only for a fresh site**, provision
   an empty `state/store.sqlite` once. A missing store on restart requires
   recovery. Never recreate it to get past preflight. Keep ordinary files 0600.
4. Prepare [server.json](../README.md#server-file) outside the release. Mount
   `/etc/subathon/keys` separately and read-only. Provision `credential.key`
   once per [the storage contract](../../docs/contracts/server-credential-storage-v1.md#linux-provisioning-and-restart).
   Keep its 52-byte key record stable and immutable. Verify the server's
   `LimitMEMLOCK` against peak simultaneous locked allocations, including page
   rounding and allocator overhead, before allowing service. Keep the backup
   recovery key separately with the owner. Never put secrets in unit files,
   arguments, environment, logs, web content or the repository.
5. Copy [edge.example.json](edge.example.json) to `/etc/subathon/edge/edge.json`.
   Replace the example DNS authority and loopback bind address with the site's
   lowercase DNS name and assigned IPv4 address. Keep HTTPS on 443. Supply a
   matching valid chain and private key under `tls/` as listed in the manifest.
   Only the edge gets low-port bind capability. Its settings must match the unit
   limits of 4096 open files, 1 GiB and 128 tasks. The CPU quota is one CPU.
   The helper checks the service and parent slice in `system.slice`.

Use real directories and single-link regular files. Keep ancestors protected,
mounts stable and data outside the release, including through bind mounts.
Preflight checks each role's visible metadata and write access before execution.
On refusal it reports the first failed check and any affected path, without file contents.
The server validates key contents. Neither helper creates missing site data.

## Isolation and readiness

The operator must verify exclusive access to a dedicated network namespace
before publishing its handle at `/run/subathon.netns` under root control. Both
units join it and check their namespace against that handle. This check alone
cannot prove exclusivity. Verify that no untrusted process can connect to or
impersonate the backend, even while it is down. Reserve `127.0.0.1:18080` for
private HTTP, distinct from the private WebSocket listener and edge pingback.
The [bundled profile](../caddy/README.md) forwards only ordinary HTTP. Keep
evidence of isolation and binding rights current throughout the launch.

Start and stop the pair through `subathon.target`. The edge helper opens a
loopback pingback listener, runs `launch` and hands the accepted socket to
`ready PID`. Only a successful gate with a live child publishes
`/run/subathon-edge/caddy.pid` to systemd. A refusal, early exit or timeout
ends the attempt. The server starts only after edge admission. Caddy can listen
before admission, and a running unit cannot establish public readiness. Require
positive application readiness and a current trusted binding to this edge,
origin, listener and isolation policy before opening traffic.

On loss of either service or of trusted admission, close access immediately
and stop the target. Allow the server to drain on SIGTERM. Both units have
independent restarts disabled. After stop, systemd clears the two private
runtime directories, including the console, scratch and rendered Caddy copy.
Require fresh checks on every start.

## Certificate renewal

Track expiry and obtain the new pair externally. The edge uses loaded files
without ACME or live reload. Close public access, stop the pair, stage and
verify the complete replacement in a protected directory, then switch the TLS
directory while stopped. Retain a protected rollback pair. Restart through
both gates and verify the served replacement, chain and hostname before
reopening. On failure keep access closed and restore a valid pair before
retrying. Preserve the TLS directory across restarts and release updates.
