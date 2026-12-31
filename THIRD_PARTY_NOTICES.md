# Third-party inventory

No dependency binaries or complete upstream source trees are in this repository. The selected
native profile's exact correction patches are tracked. System tools are not redistributed.
The Windows ZIP of the desktop program (#2055) has 26 unchanged Qt 6.12.0 libraries and QML files under LGPL-3.0-only.
Its texts are in `deploy/windows/licences/`: `Qt-third-party.txt` names the kit, the source archives and the 45 parts
of other authors inside Qt.

| Component | Intended use | State |
| --- | --- | --- |
| Qt >=6.12 | Server/desktop, Qt Test/Quick Test | Required for product; optional environment probe and Qt SQL writer acceptance |
| GoogleTest >=1.17 | Native acceptance tests | System/local source, or opt-in v1.18.0 commit fetch |
| Drogon / Trantor | HTTP/webhooks/WebSockets | Reviewed corrected native profile and distinct SDK/consumer build; native acceptance and production host remain pending |
| Boost.Multiprecision | Exact arithmetic | Bounded numeric primitives use installed headers; local1.92.0 and pinned Ubuntu1.83.0 CI tested; Boost Software License1.0; no sources/binaries bundled |
| libglvnd (libgl-dev, libglx-dev, libopengl-dev, libegl1) | OpenGL/EGL link libraries for Qt Gui in the CI `qt` job | Pinned Ubuntu noble Release-pocket 1.7.0-1build1 CI tested; MIT (Ubuntu copyright file lists per-file exceptions); no sources/binaries bundled |
| libsodium | Passwords/credentials/backups | Selected; not integrated |
| Qt Network (qtbase) and system OpenSSL | Production Twitch `HttpPort` (TWITCH-001c, #1118): outbound HTTPS/1.1 to id.twitch.tv and api.twitch.tv | Module of the required Qt >=6.12 base (advisor decision 1118.1); TLS through Qt's OpenSSL backend plugin, which loads the system OpenSSL library; loopback-tested only (local OpenSSL 4.1.1 with Qt 6.12.1); no sources/binaries bundled |
| Qt WebSockets (add-on module) | Production outbound WebSocket client port for Twitch EventSub and StreamElements Astro (TWITCH-WS, #1347) | Owner decision DG = A, advisor decision 1347.1; CI uses the official Qt 6.12.0 qtwebsockets archive pinned by SHA-256 in the CI workflow, local qt6-websockets 6.12.1-1; TLS through the same Qt OpenSSL backend as the Qt Network row; LGPL-3.0 / GPL-2.0-or-later / GPL-3.0 as qtbase; loopback-tested only; no sources/binaries bundled |
| QtKeychain | Linux remembered login | Selected; not integrated |
| SQLite via Qt SQL | Durable state | SQLite ≥3.43.0 (`octet_length`, STORAGE-025); bounded Qt SQL writer/reader tested with disposable files; application schema/recovery remain pending |
| React/TypeScript/Vite | Browser management/viewer | Selected; manifests await frontend foundation task |
| TypeScript 7.0.2 / Vite 8.4.4 | Overlay page build (`web/overlay/`, #451) | Apache-2.0 / MIT; exact pins and sha512 integrity of every package in `web/overlay/package-lock.json`; build only, the pages contain only first-party code |
| Node.js 26.15.0 (LTS) | Overlay build and tests | MIT; official linux-x64 tarball checked against nodejs.org's SHASUMS256.txt; build and test only, not bundled, no production Node.js service |
| Vitest/Playwright | Browser tests | Overlay: Vitest 5.1.2 (MIT) and @playwright/test 1.66.0 (Apache-2.0), pinned in `web/overlay/package-lock.json`; tests only, not bundled. The Chromium headless shell is the build that the locked Playwright version names, downloaded in CI, not bundled. Playwright's install also fetches its ffmpeg build with Chromium; the tests do not use it and it is not bundled. Management/viewer: selected, manifests await frontend foundation task |
| Noto Sans Regular and Bold 2.015 | Built-in font of the desktop program (#2049) | Bundled unchanged in `assets/fonts/noto-sans/` and in the program under `:/fonts/`; SIL Open Font License 1.1, Copyright 2022 The Noto Project Authors (https://github.com/notofonts/latin-greek-cyrillic); origin and pins below |
| Caddy | Default deployment HTTPS | 2.10.2 official release binary admitted for the account edge (`deploy/caddy/`, pins below); Apache License 2.0; not bundled |
| Python 3 >=3.12 | Edge-host runtime of `deploy/caddy/launch` and `ready` | Standard library only; system interpreter, not bundled (owner PP = A) |

Noto Sans: every distribution of the program carries the readable copyright and licence, `assets/fonts/noto-sans/OFL.txt`
from https://github.com/notofonts/latin-greek-cyrillic at the tag `NotoSans-v2.015`. The two fonts are the files of the
system package `noto-fonts`; their Git blobs equal those in https://github.com/notofonts/notofonts.github.io at commit
`28b15b4b43b7bed62b5cf6e6b0b5ff5846270535`, folder `fonts/NotoSans/hinted/ttf`. The build checks size and SHA-256
(pins in `desktop/CMakeLists.txt`). These sums are our own, not the publisher's.

GoogleTest optional source pin: 063de7e9578f82b369302001269680b4b1553359 (v1.18.0).

Caddy account-edge admission (DEPLOYMENT-007): the official release asset
https://github.com/caddyserver/caddy/releases/download/v2.10.2/caddy_2.10.2_linux_amd64.tar.gz,
sha256 `5c218bc34c9197369263da7e9317a83acdbd80ef45d94dca5eff76e727c67cdd` (its sha512
matches upstream `caddy_2.10.2_checksums.txt`). The `caddy` binary inside has sha256
`4ef1f68c70219536b2711fd16547a79841a2dec2d6b4e56b1e3e5e9da76028e6`; its build info is
`go1.25.0`, `vcs.revision=551f793700fe1550845c824470b623fd1aa03d36`, `vcs.modified=false`.
The archive's `LICENSE` is the Apache License 2.0. Stock modules only. Any other version,
build, module or configuration needs a new admission.
Source: https://github.com/google/googletest/releases/tag/v1.18.0
A release license/source manifest is still required; this table is an initial inventory.

The historical PR108 native WebSocket baseline used clean Drogon1.9.14 source
`3aae769cc405cf5abb9d477675c6430924f02c7c` and Trantor
`78e480f5e138acdc05f76c55a2716718cd846364`, without patches. The existing
[builder](tools/setup_drogon.py) selects shared Release libraries, OpenSSL and a
C++20 consumer/Drogon build; pinned upstream Trantor explicitly compiles as C++14.
That baseline prefix retained Drogon's MIT `LICENSE`, Trantor's BSD three-clause
`License`, and compiled ORM utility/libpqxx `orm_lib/COPYING`, even with database
backends disabled. No source or binary is committed or redistributed.

API-012's [corrected profile](dependencies/native-websocket-profile/manifest.json)
keeps those source pins and build options with the exact ordered patches in that
directory. Corrected SDKs retain the full Drogon MIT, Trantor BSD three-clause and
compiled ORM MIT license files, project GPL-3.0-or-later text and correction/source
provenance. Earlier review receipts that called Trantor MIT mislabel that license;
the actual selected `trantor/License` bytes and the BSD notice above govern. A
corrected prefix is distinct from the pristine SDK and has independently reviewed
source identity; its configuration manifest is not ABI, native or distribution proof.

[Ubuntu baseline inputs](tools/native_websocket_ubuntu.json) record the exact eight
JsonCpp/OpenSSL/UUID/zlib development/runtime archives, hashes, declared dependencies
and full installed copyright-file hashes. The workflow verifies archives from a fixed
Ubuntu snapshot before installation and retains the package copyright files. The
runner's libc/compiler runtime remains a recorded host dependency. Local Arch loaded-library evidence and
Ubuntu CI are different proof levels; neither establishes release packaging,
all provider modules, complete ABI compatibility or license/source obligations for
future distribution.

Qt writer baseline CI selects official Qtbase 6.12.0 Linux x86-64 and its ICU73
runtime archives, and the Qt WebSockets 6.12.0 add-on archive of the same build, with SHA-256
verification in
[the CI workflow](.github/workflows/ci.yml). No Qt/ICU binary is committed or
redistributed by this repository. The downloaded archives retain their license
material; release packaging must provide the complete applicable Qt/ICU/SQLite
license and source/offer obligations before any distribution. The baseline uses
Core, Sql and Test, Network for the TWITCH-001c adapter suites (Qt's OpenSSL TLS backend
plugin ships with qtbase and loads the runner's system OpenSSL), and WebSockets for the TWITCH-WS
suite (#1347), without changing the product minimum of Qt6.12.

## Admitted isolated schema-validation developer dependencies

The existing artifact/license review and installed-library receipts remain historical
evidence; TESTCLEAN-001 reuses those exact dependencies without selecting new versions.
No wheel is committed or redistributed, and these are not server/client runtime
dependencies. Full admitted Linux x86-64 CPython3.10/3.12/3.14 wheel/license-file hashes
are in [the manifest](tools/schema_validation/wheels.json) and
[hash lock](tools/schema_validation/requirements.lock). Versions/licenses below are
wheel metadata declarations, not a release-compliance or security certification.

| Package | Pinned version | Declared license |
| --- | --- | --- |
| annotated-types | 0.8.0 | MIT |
| attrs | 26.1.0 | MIT |
| jsonschema | 4.26.0 | MIT |
| jsonschema-path | 0.5.0 | Apache-2.0 |
| jsonschema-specifications | 2025.9.1 | MIT |
| lazy-object-proxy | 1.12.0 | BSD-2-Clause |
| openapi-schema-validator | 0.9.0 | BSD-3-Clause |
| openapi-spec-validator | 0.9.0 | Apache-2.0 |
| pathable | 0.6.0 | Apache-2.0 |
| pydantic | 2.14.3 | MIT |
| pydantic-core | 2.50.4 | MIT |
| pydantic-settings | 2.15.0 | MIT |
| python-dotenv | 1.2.4 | BSD-3-Clause |
| PyYAML | 6.0.3 | MIT |
| referencing | 0.37.0 | MIT |
| rfc3339-validator | 0.1.4 | MIT |
| rpds-py | 0.30.0 | MIT |
| six | 1.17.0 | MIT |
| typing-extensions | 4.16.0 | PSF-2.0 |
| typing-inspection | 0.4.5 | MIT |

Future dependency redistribution must retain the actual bundled license material
and satisfy the full release manifest/source obligations. Existing standard-library
progress/repository tools keep their current independent dependency environment.
