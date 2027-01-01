# Native Linux layout

Target platform is Ubuntu 24.04 LTS on x86-64 with systemd, unified cgroups,
procfs and Python 3.12 or newer at `/usr/bin/python3` (standard library only).
**Keep public access closed.** The [server command](../README.md#linux-startup-example)
uses a protected deployment record to listen on the edge's private HTTP destination.
Complete the record and verify isolation, edge admission and application
readiness before opening traffic.

## Builder handoff

Get `subathon-server`, the `deployment.release` beside it and the matching
runtime libraries from the builder of **one Ubuntu 24.04 Host build**.
There is no release download yet. Installation on a clean machine has not
been verified. Keep the original template protected from both services.

Install these directories while stopped, preserving library links and plugin
subdirectories. Both services must have read-only access to the release tree.

| Destination | Contents from the builder |
| --- | --- |
| `/opt/subathon/lib` | Selected SDK runtime libraries, including Drogon 1.9.14 and Trantor 1.5.29 |
| `/opt/subathon/qt` | Qt 6.12.0 libraries (Core, SQL, Network and WebSockets) and matching ICU libraries |
| `/opt/subathon/plugins` | Matching Qt plugins, including `sqldrivers/libqsqlite.so` and the OpenSSL backend under `tls/` |

Provide the Ubuntu runtime packages `libc6`, `libgcc-s1`, `libstdc++6`,
`libjsoncpp25`, `libssl3t64`, `libuuid1`, `zlib1g`, `libglib2.0-0t64`,
`libzstd1`, `libgssapi-krb5-2` and `libbrotli1`. Have the builder check the
full dependency list for the supplied build, including the plugins.

For the [console commands](../README.md#initial-owner-setup-with-the-native-host)
run these exports as the server user in the same shell before issuing a setup
code or overlay link. The service drop-in applies only to systemd.

```sh
export LD_LIBRARY_PATH=/opt/subathon/lib:/opt/subathon/qt
export QT_PLUGIN_PATH=/opt/subathon/plugins
```

## Provision the site while stopped

For an existing site, close access and run `systemctl stop subathon.target`.
Wait for both services to become inactive before changing files.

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
   0644. Create `/etc/systemd/system/subathon-server.service.d/` as root:root
   0755. Install [runtime.conf](runtime.conf) there unchanged and add a separate
   `installation.conf`, both root:root 0644. In its `[Service]` section clear
   `ExecStart=`, then repeat the full `ExecStart` line with a stable installation
   ID in place of `example`. For a new site you can use its initial DNS name.
   Preserve the ID across releases and DNS changes. Run `systemctl daemon-reload`.
3. Mount persistent local storage at `/var/lib/subathon`. Provision its `assets/`
   and `state/` directories for the server. **Only for a fresh site**, provision
   an empty `state/store.sqlite` once. A missing store on restart requires
   recovery. Never recreate it to get past preflight. Keep ordinary files 0600.
   `store.sqlite-wal` and `store.sqlite-shm` belong to the database. Whenever you
   copy, move or back up `store.sqlite`, copy both files with it if present and
   never delete them separately. Such a copy is not encrypted. For a complete
   encrypted backup use [make-backup](../README.md#make-a-backup-by-hand).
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
6. Prepare the [deployment record](#deployment-record) while stopped. Install
   it at `/etc/subathon/server/deployment/record`. Set the directory to 0700
   and the file to 0400, both owned by `subathon-server:subathon-server`.
   The unit keeps this directory read-only even for the server.

Use real directories and single-link regular files. Keep ancestors protected,
mounts stable and data outside the release, including through bind mounts.
Preflight checks each role's visible metadata and write access before execution.
On refusal it reports the first failed check and any affected path, without file contents.
The server checks credential key contents only with a configured provider.
Neither helper creates missing site data.

## Deployment record

[deployment.example](deployment.example) is **format only**. While both
services are stopped, make a separate working copy of `deployment.release`
from the same build as the server. Keep the 19 lines in order, each ending
with LF, and the file at most 12,288 bytes. The build fills `artifact_sha256`
and `profile_sha256`. The server checks both against its compiled values.

Replace all three `<required>` markers. Preflight refuses any left in the file.

- `installation_ref` is the lowercase hex encoding of the exact UTF-8 bytes of
  the unit's `--installation` value. For example, set `ID` to that value and run
  `python3 -c 'import sys; print(sys.argv[1].encode("utf-8").hex())' "$ID"`.
  The separate numeric `installation` identifies the single local slot.
- `authority` is the lowercase DNS name in `edge.json`. Keep the upstream
  `127.0.0.1:18080` in both files and `peer=127.0.0.1` in the record.
- Enter `isolation=10001` only after verifying exclusive access as described
  in [Isolation and readiness](#isolation-and-readiness).

### Number assignments

The project assigns the numbers below. As operator, verify what they name
before adopting them for your installation. Never reuse a number for something
else. Never substitute synthetic test values. Keep numeric fields as positive
decimal integers without leading zeros. Only the site revision is yours to
advance.

| Field | First value | What it identifies | When to change |
| --- | --- | --- | --- |
| `foundation` | 2001 | Admitted bounded HTTP foundation implementation | When the admitted implementation changes |
| `native_abi` | 3001 | Native request capture interface | When that interface changes |
| `native_artifact` | 4001 | This build's HTTP artifact slot, bound to `artifact_sha256` | Fixed slot within each build |
| `profile` | 5001 | This build's HTTP profile slot, bound to `profile_sha256` | Fixed slot within each build |
| `edge_artifact` | 6001 | Official Caddy 2.10.2 Linux amd64 binary, SHA-256 `4ef1f68c70219536b2711fd16547a79841a2dec2d6b4e56b1e3e5e9da76028e6` | When the pinned binary changes |
| `edge_config` | 7001 | Admitted D1 [Caddy template](../caddy/caddy.json), SHA-256 `e0f06e6e1d0a49bb9bc1564d576063ebf91a7f91c7a1a5f0c82ac19a3188fcad` | When the admitted template changes |
| `forwarding_grammar` | 8001 | Stock single-hop Caddy forwarding rules for HTTPS and authority (#888) | When those rules change |
| `logging` | 9001 | Discarded edge logs and fixed server diagnostic codes and counts | When the admitted logging policy changes |
| `isolation` | 10001 | Exclusive private channel between the edge and server | When the prescribed isolation policy changes |
| `normalization` | 11001 | [Permitted edge transformations of HTTP requests](../../docs/contracts/session-transport-v1.md) | When the admitted transformations change |
| `installation` | 1 | Sole local installation slot bound to this store | Fixed for this installation |
| `configuration` | `site-1` | Effective site transport configuration | Advance on every effective site change |

Before installing the record in step 6, check the delivered Caddy binary and
unmodified template against both pins. Compare every line other than the three
site fields with the shipped `deployment.release`. **Preflight and the server
both accept a wrong but well-formed number.** Comparison with the shipped
template is the only control against such edits. Keep the site stopped on
any unexplained difference.

On subsequent deployments check `configuration` against the last installed
revision. Keep it on an identical restart. Raise it to `site-2`, `site-3` and so
on for every effective change, including an endpoint, TLS certificate, trust
policy or release mapping change. Account for this revision when comparing
with the original `site-1` line. Never reset it on upgrade.

## Isolation and readiness

The operator must verify exclusive access to a dedicated network namespace
before publishing its handle at `/run/subathon.netns` under root control. Both
units join it and check their namespace against that handle. This check alone
cannot prove exclusivity. Verify that no untrusted process can connect to or
impersonate the backend, even while it is down. Reserve `127.0.0.1:18080` for
private HTTP, distinct from the private WebSocket listener and edge pingback.
The [bundled profile](../caddy/README.md) forwards only ordinary HTTP. Keep
evidence of isolation and binding rights current throughout the launch.

After the checks above, run `systemctl start subathon.target`. The edge helper
opens a loopback pingback listener, runs `launch` and hands the accepted socket to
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

## Restore a backup

This has not been rehearsed on a real installation yet. Practise it with a copy first. Follow [the
steps](../README.md#restore-a-backup) in this way:

1. Run `systemctl stop subathon.target` and wait for both services to become inactive.
2. As `subathon-server`, with the [exports](#builder-handoff), restore into
   `/var/lib/subathon/state`. Keep the preflight, the mounts and all original files as they are.
3. If the new folder has a `credential.key`, exactly its bytes must be in the separate read-only
   mount at `/etc/subathon/keys/credential.key`. Keep an older key elsewhere. If it has none, the
   copy has no saved credentials. Keep the site's own key and option, because preflight needs it.
4. In the full `ExecStart` of `installation.conf` select the `store.sqlite` and `server.json` of the
   new folder. Run `systemctl daemon-reload` and start only `subathon.target`.

Never recreate a store that is only missing. **A new computer or a new, empty disk** is a fresh
site. Before step 2 [provision it](#provision-the-site-while-stopped) as in its steps 3 and 4, with
the empty `state/store.sqlite` but without a new credential key, and do not start the service. In
step 3 provision exactly the key of the new folder, or a new one if it has none. In step 4 also
enter the installation ID as below, and write the [deployment
record](#deployment-record) only now, with the same ID. The empty store stays unused.

**The ID in `ExecStart`:** from an old `ExecStart` copy the value of `--installation` exactly as it is
written there, with all its signs and quotes. Without one, run the command below and put the printed
text after `--installation`, unchanged and without quotes. If nothing is printed, stop. The command
needs `$HEX`. From an old deployment record set it with `HEX=` and the value of `installation_ref`.
Without a record [step 7](../README.md#restore-a-backup) reads `$HEX` from the new folder, also if the
restore printed an ID without a `?`. A new record gets `$HEX` as its `installation_ref`.
```sh
python3 -c 'import sys; print("".join("\\x%02x" % c for c in bytes.fromhex(sys.argv[1]).replace(b"%", b"%%").replace(b"$", b"$$")))' "$HEX"
```

## Certificate renewal

Track expiry and obtain the new pair externally. The edge uses loaded files
without ACME or live reload. Close public access, stop the pair, stage and
verify the complete replacement in a protected directory, then switch the TLS
directory while stopped. Advance the [site revision](#number-assignments)
and retain a protected rollback pair. Restart through both gates and verify
the served replacement, chain and hostname before reopening. On failure keep
access closed, stop the pair and restore a valid pair before retrying. Preserve
the TLS directory across restarts and release updates.
