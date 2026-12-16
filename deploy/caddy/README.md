# Bundled Caddy account edge (DEPLOYMENT-007)

The admitted public HTTPS edge for account and reference requests: the pinned official
Caddy 2.10.2 release binary (see `THIRD_PARTY_NOTICES.md`) with the JSON profile
`caddy.json`, started by `launch` and declared ready only by `ready`. Contracts:
`docs/contracts/session-transport-v1.md` R2 §1.1–§1.3 (ST) and
`docs/contracts/account-ingress-v1.md` r2 (AI). Tests: `tests/deployment_007/`.

## Files

| File | Role |
| --- | --- |
| `caddy.json` | Admitted template. Ordered refusal routes (ST §1.2), then one forwarding route for the configured authority, then a catch-all refusal. H1 only, finite budgets, all logging discarded, admin API closed. Its sha256 is pinned in `edge_admission.py`; any change is a new admission. |
| `launch` | `launch CADDY CONFIG`. Admits CONFIG by content, writes the private copy, sets the limits and execs Caddy. |
| `ready` | `ready PID`, with Caddy's pingback connection on stdin. Exit 0 is ready, 1 refused. |
| `edge_admission.py` | Shared logic of both (Python 3 standard library). |

## Host requirement

The edge host needs Python 3.12 or newer (Ubuntu 24.04's `python3`) at `/usr/bin/python3`
for `launch` and `ready` (owner decision PP = A, advisor 593.20). They use the standard library only, with no
third-party package, and no syntax or standard-library API newer than 3.12.

## Edge user (owner RR = B, C593-1)

Caddy, `launch` and `ready` run under their own dedicated system user, with no login, used by no
other program. That edge uid is trusted: the readiness gate holds against every other user, not
against root or the edge uid itself.

## Declared inputs

The launcher and the gate get the same environment. It may hold only the names below
plus `PATH`, `LANG`, `LC_ALL`, `LC_CTYPE`, `TMPDIR`, `HOME`, `XDG_DATA_HOME` and
`XDG_CONFIG_HOME`; any other name (for example `GODEBUG`, `GOMAXPROCS` or a proxy
variable) refuses. Every declared input is required and validated; absent or malformed
keeps readiness closed (ST l.255).

| Variable | Value |
| --- | --- |
| `SUBATHON_EDGE_BIND`, `SUBATHON_EDGE_PORT` | Public listen address (IPv4 literal) and port |
| `SUBATHON_EDGE_AUTHORITY` | Canonical public host, lowercase ASCII DNS name; the effective port is 443 |
| `SUBATHON_EDGE_CERT`, `SUBATHON_EDGE_KEY` | Absolute paths of the certificate and key (loaded files only, no ACME) |
| `SUBATHON_EDGE_UPSTREAM` | The application's internal HTTP listener, `IPv4:port` |
| `SUBATHON_EDGE_PINGBACK` | `127.0.0.1:port` where the consumer listens for Caddy's pingback |
| `SUBATHON_EDGE_PRIVATE` | Owned private directory; absent or empty, made mode 0700. The path must be canonical (no symlink in it), and every ancestor directory up to `/` must be owned by root or the edge user and writable by no group or other unless sticky (for example `/run`, or the sticky `/tmp`) |
| `SUBATHON_EDGE_NOFILE` | `RLIMIT_NOFILE` the launcher applies, at least 256: the inbound connection cap (Caddy 2.10.2 has no stock one) next to the 64 upstream connections |
| `SUBATHON_EDGE_MEMORY_MAX`, `SUBATHON_EDGE_THREADS_MAX` | Hard memory and CPU/thread caps the deployment owner enforces (cgroup) and declares (593.3). The edge does not infer them. |

## Start and readiness (G8-a, mechanism C+)

1. `launch` refuses before exec, with one fixed line on its stderr and exit 2, unless:
   the environment is as above; CADDY is an absolute path to a protected file (below) whose
   bytes hash to the pinned binary; CONFIG, rendered with
   the declared inputs, equals the admitted template rendered the same way, and its
   certificate storage lies inside PRIVATE; PRIVATE and its ancestors are as above.
   Rendering parses strict JSON, replaces each `{env.NAME}` and serializes canonically, so
   no placeholder reaches Caddy.
2. It writes the rendering as `PRIVATE/edge.json` (0400) and the copy's identity and
   sha256 as `PRIVATE/record.json`, sets `RLIMIT_NOFILE` and `RLIMIT_CORE=0`, points
   fds 0–2 at `/dev/null` and execs exactly
   `CADDY run --config PRIVATE/edge.json --pingback PINGBACK`. Fd 2 must be open at launch:
   if it is closed, the launcher refuses with `failed` before the redirect, and the line is
   lost. With fd 2 open, a closed fd 1 is still pointed at `/dev/null`, but a closed fd 0
   stays closed through exec, and so does fd 1 when fd 0 is closed too; the pinned Caddy
   reopens them itself (#1176). It execs the file through the
   descriptor it checked and hashed, never the path again, so bytes swapped in at CADDY after
   the check do not run. Caddy's environment is the
   declared inputs plus `HOME=PRIVATE/home`, `XDG_DATA_HOME=PRIVATE/data`,
   `XDG_CONFIG_HOME=PRIVATE/config`, `TMPDIR=PRIVATE/tmp` and `PATH=/usr/bin:/bin`, whatever
   the caller passed; `LANG` and `LC_*` are not passed. If the redirect or the exec fails,
   the launcher still prints `launch: refused: exec-failed` on its original stderr.
3. Caddy pings after loading the copy and opening its listener, and keeps that
   connection open. The listener can serve before the ping, so the consumer holds
   readiness until `ready PID` exits 0.
4. `ready` checks that: the pingback's other end is an established socket of PID (SC 1);
   `/proc/PID/exe` is the pinned binary (SC 2); the cmdline is exactly the argv above
   (SC 3); the private dir is 0700 and the copy is the same 0400 inode with the recorded
   size, mtime, ctime and sha256 (SC 4); the copy equals the admitted template rendered
   now (SC 5); `/proc/PID/environ` is the Caddy environment the launcher derives from the gate's own (SC 6); the open-files
   and core limits and the null stdout/stderr hold; and the loaded copy carries every Q5
   fact and the closed admin and logging profile, and only admitted upstream transport
   members (C12, below).

### Upstream transport (C12, #1206)

`docs/contracts/bundled-edge-upstream-v1.md` (D1) fixes the upstream transport: no
`read_timeout` member, so a pooled connection's idle read arms no deadline that a later
request inherits, `response_header_timeout` 16 s (1 s above the server `write_timeout`),
`write_timeout` 15 s, and no `keep_alive` member (Caddy's default keep-alive). C12 in `ready`
(`_facts` in `edge_admission.py`) holds only when, for every `reverse_proxy` handler anywhere
in the loaded copy, every key of its `transport` object is one of the ten `UPSTREAM_KEYS`:
`protocol`, `versions`, `compression`, `dial_timeout`, `response_header_timeout`,
`read_buffer_size`, `write_buffer_size`, `max_conns_per_host`, `write_timeout`,
`max_response_header_size`.

- Keys compare as whole JSON strings: exact code points, no case folding, no trimming.
  `Read_Timeout`, `read_timeout ` or `read-timeout` refuse like any other unknown key.
- C12 reads keys only. Any value of an admitted key, and any subset of the set, passes C12;
  a missing `max_conns_per_host` is C6's refusal. A `read_timeout` or `keep_alive` member
  refuses whatever its value (`"0s"`, `0`, `{"enabled": false}`).
- `protocol` is one key among the ten, and its value is never read, so a transport with a
  non-HTTP `protocol` and an extra key still refuses: the subset test in the `'C12'` entry
  of `_facts` covers every proxy, whatever its transport says.
- A missing `transport` counts as no keys. With no `reverse_proxy` handler C12 holds, and C6
  alone refuses.

### Fixed lines

`launch` prints exactly one `launch: refused: CODE` line and exits 2. CODE is one of `usage`,
`environ-malformed`, `environ-unknown`, `declared-missing`, `declared-malformed`,
`artifact-unadmitted`, `config-unparsed`, `config-constant`, `config-duplicate-key`,
`config-placeholder`, `template-unadmitted`, `config-unadmitted`, `config-storage`,
`private-ancestor`, `private-not-empty`, `private-unowned`, `exec-failed` or `failed`.

Protected binary (precondition for `artifact-unadmitted`): CADDY must be a regular file, owned
by root or the edge user, and writable by no group or other user. The launcher checks this on
the same descriptor it hashes and execs. A copy that fails it is refused with
`artifact-unadmitted` even when its bytes are the pinned release.

`ready` prints `ready: refused: …` and exits 1. Before the checks it prints one of `usage`,
`environ-malformed`, `environ-unknown`, `declared-missing`, `declared-malformed` or `failed`.
Otherwise it prints the failed check names, comma-joined in this order: `K1`, `A1`, `K2`, `K3`, `K5`, `K6`,
`V1`, `L1`, `L2`, `L3`, `K4`, `C10`, `C9`, `C8`, `C6`, `C7`, `C12`, `servers`, `C1-C5`, `C11`, `h1`.

No reload path is open: the admin API is disabled and nothing persists, there is no
remote admin, config loader, `--watch` or `--resume`, and signals do not reload.
A configuration change is a stop, a fresh private dir and a new launch.

## Two internal upstreams (CC71487-A4)

The application runs two internal listeners under one public origin
(`docs/contracts/api-host-listeners-v1.md` l.41–46, l.397–398): ordinary HTTP and the
native WebSocket listener. This profile forwards only to the HTTP listener
(`SUBATHON_EDGE_UPSTREAM`). It refuses every `Upgrade`, so the WebSocket listener is not
reachable through it; its edge profile is separately owned (ST l.236–237) and is not
admitted here.

## Cleanup before restart

The supervisor removes `SUBATHON_EDGE_PRIVATE` after Caddy stops and before the next
launch; the launcher refuses a non-empty one. The application's scratch child likewise
needs a dedicated owned parent (or a `PrivateTmp`) that the supervisor clears before a
restart: a child left in the default temp directory after a terminal failure is not
bounded across restarts (`api-host-listeners-v1.md` l.216–225).
