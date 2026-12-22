# Continuous integration

One workflow, [`.github/workflows/ci.yml`](../.github/workflows/ci.yml), runs on every
PR to `main`, every push to `main` and on manual dispatch. It uses the same CMake
presets as local checks. A passing job establishes only its bounded scope; inspect the
latest PR head before merge.

## Jobs

| Job | Scope | Presets |
| --- | --- | --- |
| `scaffold` | Infrastructure build, Python tooling tests and repository checks. Not product acceptance | `scaffold-debug` |
| `schema-validation (ubuntu-22.04)`, `schema-validation (ubuntu-24.04)` | Real repository schemas and examples with the pinned validators on CPython 3.10 and 3.12 | `schema-validation-debug` |
| `changes` | Classifies a PR as docs-only for `core`, `qt`, `native` and `web`. Not a required check | none |
| `core` | Every pure GoogleTest suite in one build: time credit, exact numeric, timer lifecycle, pause policy, time debt, timer editorial, milestone progression, effective permissions, rate snapshots, receipt intake, contribution evidence and application plans. Pinned Boost 1.83 | `core-acceptance-debug` |
| `qt` | Qt 6.12 suites with one shared toolchain setup: all real-SQLite storage suites (including permission graphs and current reference authority) and the application service, password hashing and session resolution against the selected libsodium, translation catalogs, and the development walking skeleton (not the production host) | `sqlite-reference-capture-debug` (including `dev-server`), `password-hashing-debug`, `session-resolution-debug`, `translation-catalog-debug` |
| `native` | Successor Drogon SDK: all 34 bounded HTTP foundation methods and 44 unchanged native WebSocket methods behind separate consumer gates, then the host lifecycle baseline build/registration check | `bounded-http-foundation-debug`, `api-host-native-debug` |
| `web` | Browser overlay pages (#451) in `web/overlay/`: type check, the Vitest rows, a build that must equal the tracked `output/` pages byte for byte, then the Playwright rows in the Chromium headless shell. Node.js is a build and test tool only | none (npm scripts) |

The single-suite presets (`exact-numeric-debug`, `time-debt-debug` and so on) remain
for focused local runs; `core-acceptance-debug` selects the same suites together.

## Rules

- After each build tree is built and before its tests run, the `core` and `qt`
  jobs run `tools/binary_closure.py`. It compares the loader-resolved library
  closure of every registered command and every ELF program built in the tree with
  `tools/binary_closures/<build tree>.json` and fails on any difference
  ([ADR-0013](decisions/0013-ci-test-program-admission.md)). CTest's discovery may
  list GoogleTest cases first. Update the list in the PR that changes a program's
  libraries or a prefix. On failure the gate logs only a `git apply` patch containing
  the missing or changed entries; differences no list edit can fix log `error:` lines
  first. The job uploads the patch as the `closure-patches-core` or
  `closure-patches-qt` artifact (CI-004) and still fails.
- Never use `WILL_FAIL`, continue-on-error, skips or failure inversion to hide a
  failure. Every stable suite fails on empty discovery. The `core` job checks that
  each of its twelve suites is discovered with its labels and timeouts intact.
- Host lifecycle baselines stay enabled as intentional red: the `native` job compiles
  and inspects their registration but does not run them.
- The `native` job first gates and executes candidate4/native44 with the original
  native source and unchanged main command shape. It builds the bounded HTTP
  successor SDK once. It independently
  gates native44 and foundation consumers and runs both with ordinary success
  semantics before Qt/Boost installation changes the host package state. The host baseline
  retains its separately prepared API-012 candidate4 SDK and unchanged loader. A
  step afterwards rehashes that candidate4 SDK against its seal to prove the host
  build only read it.
- The `native` job runs the 35700 API-013 cases with one test per thread of the machine,
  one process per case; cases whose checks rest on wall-clock windows carry
  `RUN_SERIAL` and run alone. The tooling check (`^scaffold$`) does not run in
  `native`; it runs in `scaffold`, in both `schema-validation` jobs and in `core` (#1300).
- A docs-only PR skips `core`, `qt`, `native` and `web` through a job-level `if:`, so their
  required checks report "skipped" (#1300). The `changes` job lists the PR's own
  changed paths, from the merge base of the PR base and head to the PR head
  (`git diff -z --no-renames --name-only base...head`, so a rename lists both paths).
  Under advisor ruling 1300.1, the PR is docs-only when that list is not empty and
  every path in it is either under `docs/` and ends in `.md`, `.rst`, `.adoc`, `.txt`,
  `.png`, `.jpg`, `.jpeg`, `.gif`, `.svg`, `.webp` or `.pdf`, or a `.md` file anywhere
  outside `tools/` and `.github/`. CMake files never qualify: `CMakeLists.txt`, the
  one CMake name with a listed ending, is excluded at any depth. Any other path, such
  as code, CMake or a script under `docs/`, keeps the full run. The step fails closed:
  it publishes docs-only only after every path was read and classified, and any error
  (diff, read, an incomplete list) fails it before it publishes anything. The four
  jobs skip only when `changes` succeeds and reports docs-only; if `changes` fails for
  any reason, they run. Pushes to `main` and manual runs never skip.
- In `qt` and `native`, `cmake --build` and the libsodium builds use the machine's
  thread count (4 on GitHub). So do all `qt` tests via `CTEST_PARALLEL_LEVEL`
  (#1300) and the `native` tests that use `ctest -j`. Other `native` tests run
  serially. Other jobs pass `--parallel 4` to `cmake --build`. The sealed recipe
  in `tools/native_websocket_ci.py` keeps `--parallel 2`.
- Actions and dependencies stay pinned: the checkout action by commit, Qt 6.12.0
  (qtbase, qttools, qtdeclarative and the qtwebsockets add-on of the same build, #1347), ICU
  and libsodium archives and the Node.js 26.15.0 tarball by SHA-256, the `web` job's
  npm packages by `web/overlay/package-lock.json` (the Chromium headless shell is the
  build that the locked Playwright version names), Boost 1.83 headers by package version, and the
  `qt` job's libglvnd packages (libgl-dev, libglx-dev, libopengl-dev, libegl1) by
  package version 1.7.0-1build1 from the noble Release pocket. Qt 6.12
  is required; Ubuntu's older system Qt is not substituted. SQLite comes with that Qt
  archive's SQL plugin; the writer requires SQLite 3.43.0 or later (STORAGE-025), and
  the `storage-025-large-value` check prints the version CI observes.
- Nothing is cached between runs. Add caching only with a reviewed design, because
  the native recipe seals every SDK file before use.
- Add a suite to the matching job when its module lands. Add Windows/MSVC, Qt/QML,
  browser/OBS, deployment and performance jobs as their harnesses exist. Generic CI
  cannot substitute live provider, actual OBS or compositor evidence.

## Own runners for `qt` and `native` (#1535)

When the repository variable `OWN_RUNNER` is `on`, `qt` and `native` use the
owner's own runners for pushes, manual runs and pull requests whose
`head.repo.full_name` matches `github.repository`. Every other case uses GitHub's
`ubuntu-24.04`, including a pull request whose source repository was deleted.
GitHub compares strings without regard to case, so `ON` also counts as `on`.

A pull request from a copy of the repository brings its own workflow file and
can change this condition. Keep the switch off unless both the approval setting
for outside pull requests and the guard on the runners are in place.

If the owner's own runners do not respond, the coordinator may set `OWN_RUNNER`
to `off` and report the change. Setting it to `off` or removing it sends all
subsequent runs to GitHub. Cancel and restart any run already waiting for the
owner's own runners. Switching on requires the owner's approval.

The trial lasts two weeks from the merge of this change. The owner then decides
whether to continue based on the measured run times.

## Required checks

The API-016 successor is prepared/sealed by `tools/native_websocket_ci.py`
(`--profile bounded-http-foundation`). Both consumers use the same SDK, each with
its own passive ELF/ABI closure before loading, controlled identity and loaded-map
comparison, with unchanged seals. Foundation also binds loader-cache data when
present. The `native` job verifies both ordinary suite registrations and the
34-method foundation inventory, then runs native44 and foundation independently.
No required job is renamed or removed; foundation's intentional-red label is gone.
The subsequent host baseline build uses its separately sealed candidate4 prefix
(`native-ws-candidate4/sdk`), with the same registration/loader as main, then
rechecks the candidate4 seal. Neither host preset is migrated to the successor.

Local `--local-development` records actual Arch packages and is development
evidence, not the pinned Ubuntu lane. Local runs are never binaries admitted by
review. Acceptance remains gated CI on the reviewed head and tier A review of the
source, artifact, allocation inventory, recipe/gate and final R4 interface. The
frozen receipt's `review_receipt` field links the execution ruling, not a review
approving an individual binary.

Ruleset 26170263 protects `main`: PRs with resolved threads, no bypass actors and
required status checks. The required contexts are the job names above except
`changes`, plus
`GitGuardian Security Checks`:

```text
GitGuardian Security Checks
scaffold
schema-validation (ubuntu-22.04)
schema-validation (ubuntu-24.04)
core
qt
native
web
```

Until 2026-11-14 the ruleset required 21 contexts, one per former workflow file. The
change that introduced `ci.yml` must update the ruleset to the seven contexts above
after its own PR shows them passing and before it merges; otherwise PRs wait forever
for the retired contexts. Renaming, adding or removing a required job needs the same
update in the same change. The earlier procedure and receipts are in the
[CI-002 contract](contracts/ci-setup-gates-v1.md). The PR that adds `web` (#451) merges
only after the owner has added `web` to the ruleset (advisor decision 451.1, Q7c).

## Ubuntu package preparation

On GitHub's runners, `core`, `qt` and `native` run `tools/prepare_ubuntu_apt.py`.
It requires Ubuntu 24.04, `GITHUB_ACTIONS=true` and `RUNNER_ENVIRONMENT=github-hosted`,
and refuses unknown `ubuntu.sources` layouts before commands or writes. It refuses
local and self-hosted invocation. The SQL fixture reproduction check runs after
checkout and before package preparation.

On the owner's own runners, packages are installed beforehand. The `qt` and
`native` jobs skip only this preparation step. The later installation steps and
pin checks still run.

After the existing host guards and single source read, preparation emits a bounded
`CI_APT_V1` runner record using the already-read OS data and the two named image
environment values. A refused layout emits a fixed-label `source_refused` record
before raising, without printing the source or starting any command. Unknown values
stay unknown. Record-emission or source-decoding failure stops preparation; a
runner record does not admit an unfamiliar layout. The exact format, failure
semantics and evidence limits are in the [CI-002 contract](contracts/ci-setup-gates-v1.md).

The [CI-003 profile](contracts/ci-noble-security-source-v1.md) also recognizes an
exact two-stanza Noble archive/security layout. It checks all five required fields
in both stanzas, the suites, components and Ubuntu keyring, and the original decoded
line grammar. Only a complete match emits the fixed `source_admitted` record with
profile `noble_split_security_v1`, before any command or write. This record confirms
profile validation; later acquisition can still fail. Other layouts use the existing
validation and refusal rules. The contract defines the exact literal URI allowlist,
column-zero comments and empty separators.

Best-effort resolver status, the original mirror list and four IPv4 hostname lookups
are logged with command status and captured output, each with a ten-second deadline.
These are diagnostics only. Preparation uses GitHub's runner-provided mirror list as
supplied. The Azure entry uses plain HTTP, and package trust continues to rest on the
Ubuntu archive signing key. Exact package versions and SDK admission checks still apply.
The helper treats resolver, proxy and source configuration as read-only.
For the split profile, the security pocket is fetched directly from its validated
`security.ubuntu.com` URI, outside that mirror list. An outage there fails the strict
update; preparation adds no fallback rewrite or process retry.

One checked network-settings write sets APT's native `Acquire::Retries "1"`, 15-second
HTTP/HTTPS timeouts and strict update errors. A checked `apt-get update` has a 300-second
process deadline. Write/update failures stop the job. Other configured repositories remain
enabled and their update failures also fail preparation. No additional process retry
or update-output capture is added. Existing job timeouts bound
the whole run. Mocked tooling tests establish control flow; authenticated acquisition
and the selected-host jobs still require actual current-head CI.
Hosted evidence must say whether the new admission record appeared. A green run
without it establishes only "profile not platform-observed". Any failed required
lane blocks merge; a remaining source refusal needs a separately reviewed refinement.
Local passes or a green run do not show that the originally refused PR126 host
matched this profile; its unobserved values remain unknown. Rerunning for luck or
guessing hidden source values does not establish compatibility.

The `native` job then acquires its eight pinned SDK archives with
[`tools/ubuntu_pins.py`](../tools/ubuntu_pins.py), not from the runner sources. `acquire`
reads the `snapshot` ID in [the pin manifest](../tools/native_websocket_ubuntu.json) and
writes one private deb822 `snapshot.sources` file for `https://snapshot.ubuntu.com/ubuntu/<ID>`
(noble, noble-updates and noble-security `main`, amd64, signed by the Ubuntu archive keyring)
into a fresh private apt directory. It runs `apt-get update` and `apt-get download` once each,
both with `-o Acquire::Retries=0` and the update with `--error-on=any`, and checks each pin's
index stanza before the download. `admit` checks the archives and installed copyright files as
before. If either apt-get call exits nonzero, for example on an HTTP 503 from the snapshot
service, the same step instead fetches the eight files once from this repository's
`ubuntu-pins-<ID>` pre-release, checks each file's size, sha256 and `dpkg-deb` fields, and hands
only those files to `admit`. Any other failure, or a failed fallback, fails the job with no
retry; both sources failing is an owner item. The contract is
[ci-setup-gates-v1 §7 and §7.1](contracts/ci-setup-gates-v1.md#71-fallback-the-release-mirror-1163).

The step itself never retries, but a failed `native` job may be re-run by hand (owner
decision 1125.8, on every PR and `main` push) only when its log shows a 5xx from
`snapshot.ubuntu.com` in the snapshot acquisition step. Each head SHA gets at most three
manual re-runs, each started at least 30 minutes after the previous attempt ended. Post every
re-run on its PR with the run ID, the start time and the log lines that show the 5xx. A
third failed attempt on the same head SHA goes to the advisor before any further re-run. Any
other failure is not re-run.

Refresh the snapshot only when a pin must change: choose a new ID, take each pin's version,
size and sha256 from that snapshot's Packages indexes, update the copyright hashes from the
installed packages, and have the new values checked independently (as in #1141) before
merge. `python3 tools/check_project.py` validates the manifest.

## Repository-schema checks

The separately reviewed TESTCLEAN-001 boundary replaces the generic arbitrary-package
API and native/library-fact harness with real project schema/example validation. Its
replacement workflow must install the unchanged 20 hash-locked wheels in an isolated
venv, retain exact dependency metadata admission, then unconditionally run every
actual schema/declared example and independent valid/invalid component case. The
progress editor schema is a separate structural check, not runtime DAG/review proof.
No native artifact, kernel owner, assembly audit or fault child is a current check.

Changed tests/oracles/source need separate review and actual hosted execution;
record those results in the focused task PR. Old SDK/native/public results remain valid historical proof
of their original surface; they are not renamed replacement passes. Missing libraries,
skips, empty discovery, fake validators or unsupported reference retrieval cannot
produce a green schema result. All runtime/provider/platform/release gates remain.
