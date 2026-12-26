# Current test strategy

Tests establish bounded component behavior. They do not establish full v0.45 product
or release readiness. [GitHub tasks](https://github.com/Kernol12/subathon-bot-ai/issues) records task status;
each task's PR states its proof level and remaining gates. The former
[evidence summary](https://github.com/Kernol12/subathon-bot-ai/blob/312d48705cc07b8455e72f680d977bc9b8c5bc57/docs/evidence/README.md) is kept in the Git history.
Detailed commands, reviewed revisions and historical red runs belong in PRs and the
[published archive](https://github.com/Kernol12/subathon-bot-ai/tree/evidence-archive-2026-11/docs/evidence).
This document describes current coverage and how to extend it, without a task ledger.

## Framework ownership

| Framework | Primary responsibility and current coverage |
| --- | --- |
| GoogleTest | Pure arithmetic, lifecycle/policy/progression proposals, framework-free accounting services with fake stores, permissions and selected-libsodium components |
| GoogleMock | Meaningful adapter/service interactions; dedicated coverage remains planned |
| Qt Test | Event-loop/thread ownership and disposable real SQLite stores/application composition; selected Qt build/catalog checks |
| Qt Quick Test | Offscreen desktop shell, appearance, sign-in, initial-owner setup and timer controls |
| Python unittest | Proof/repository consistency, independent fixture reproduction and translation-generator behavior; tooling checks do not count as server/product acceptance |
| CTest | Runs native, Qt and explicitly registered Python suites; runner success says only which selected checks passed |
| Vitest | Browser unit/component behavior: the overlay pages' rows in `web/overlay/test/unit` (#451, CI job `web`); management/viewer planned |
| Playwright | Browser workflows: the overlay pages' real-browser rows in `web/overlay/test/e2e` on the Chromium headless shell (#451, CI job `web`); management/viewer planned; actual OBS/compositor checks still separate |

## Passing component suites

Counts below describe the current owning suite, not unique release requirements or
coverage percentages. The [acceptance map](../tests/acceptance-map.json) tracks
specification decisions and scenarios. Related presets may include earlier suites. A passing fake-store
service is simulation evidence; disposable Qt SQL checks exercise real SQLite while
still using synthetic data and supplied policy/authority facts.

| Preset | Focused CTest selection | Current behavior/proof |
| --- | --- | --- |
| `acceptance-debug` | `-L '^acceptance$'` | 23 cap-limited credit cases in the owning suite: pure numeric planning, not full product proof |
| `core-acceptance-debug` | whole preset | Ordinary passing pure GoogleTest suites in one build, also used by the CI `core` job |
| `core-acceptance-debug` | `-L '^modifier-stacking$'` | 52 exact stacking and captured-proposal cases using supplied policies and selected revisions |
| `core-acceptance-debug` | `-L '^modifier-clock$'` | 39 independent modifier-clock cases, including the 28 frozen MODIFIERTEST-002 cases |
| `exact-numeric-debug` | `-L '^exact-numeric$'` | 33 exact decimal/half-even conversion cases and 26 historical display conversion cases (RATES-008) |
| `timer-lifecycle-debug` | `-L '^timer-lifecycle$'` | 39 Main/Grace transition proposals |
| `pause-policy-debug` | `-L '^pause-policy$'` | 37 independent pause-reason/delay proposals |
| `time-debt-debug` | `-L '^time-debt$'` | 32 debt/reversal and debt-first addition proposals |
| `timer-editorial-debug` | `-L '^timer-editorial$'` | 27 methods/44 examples for correction, cap, deadline and first-Start proposals |
| `milestone-progression-debug` | `-L '^milestone-progression$'` | 53 pure sequential milestone progression cases |
| `core-acceptance-debug` | `-L '^milestone-target-edit$'` | 6 pure target-edit planner cases |
| Required Qt CI | `-L '^sqlite-milestone-target-edits$'` and `-L '^sqlite-milestone-target-edit-catalog$'` | 17 target-edit writer and 16 v18 catalog invocations |
| `receipt-intake-debug` | `-L '^receipt-intake$'` | 15 receipt identity/retry cases using primitive-store simulation |
| `contribution-evidence-debug` | `-L '^contribution-evidence$'` | 21 eligibility/linkage cases using primitive-store simulation |
| `application-plan-debug` | `-L '^application-plan$'` | 22 owned captured-plan transformations |
| `effective-permissions-debug` | `-L '^effective-permissions$'` | 32 pure evaluator cases; supplied facts convey no execution authority |
| `effective-permissions-debug` | `-L '^delegated-permissions$'` | 55 pure delegation/edit-impact/dual-channel cases (53 original + 2 supplemental); supplied facts convey no execution authority |
| `password-hashing-debug` | `-L '^password-hashing$'` | 37 methods against selected libsodium, including secret-lifetime/failure checks |
| `session-resolution-debug` | `-L '^session-resolution$'` | 39 token preparation/current-fact resolution cases; no actual login/session issuance |
| Required Qt CI (`session-resolution-debug`) | `-L '^session-resolution$'` | SESSION-003 (#264) pure rows, built with `SUBATHON_BUILD_SESSION_003_TESTS` into the same executable: 28 rows (`session_egress_tests.cpp`), the closed auth failure replies of session-transport-v1 and BF correction 23 (status, header order, challenge and reauthenticate lines, body) and the execution-time access step (a changed policy answers 503 `unavailable`). The label then counts 114 (86 + 28). |
| `sqlite-writer-debug` | `-L '^sqlite-writer$'` | 25 controlled writer/ownership cases using real Qt SQL |
| `sqlite-work-debug` | `-L '^sqlite-work$'` | 24 caller-owned synchronous transaction/work cases |
| `sqlite-migrations-debug` | `-L '^sqlite-migrations$'` | 24 catalog/identity/prefix-transaction cases |
| `sqlite-retained-debug` | `-L '^sqlite-retained$'` | 16 immutable configuration/context cases |
| `sqlite-receipt-debug` | `-L '^sqlite-receipt$'` | 22 identified-receipt storage cases |
| `sqlite-contribution-debug` | `-L '^sqlite-contribution$'` | 24 contribution evidence storage cases |
| `sqlite-plan-debug` | `-L '^sqlite-plan$'` | 29 captured-plan storage cases |
| `sqlite-bundle-debug` | `-L '^sqlite-bundle$'` | 35 atomic bundle storage cases |
| `sqlite-original-claim-debug` | `-L '^sqlite-original-claim$'` | 18 typed original-claim query cases |
| `sqlite-hold-debug` | `-L '^sqlite-hold$'` | 35 methods/270 scenarios for durable application-review holds |
| `application-service-debug` | `-L '^application-service$'` | 43 methods/233 scenarios composing actual SQLite bundles/holds with supplied ports |
| Required Qt CI | `-L '^sqlite-rate-override-catalog$'` and `-L '^sqlite-rate-override-writer$'` | 12 catalog and 82 writer invocations for v17 installation, current pair authority, exact evidence, CAS and recovery on disposable SQLite |
| Required Qt CI | `-L '^frankfurter-rates$'` | 39 fake-HTTP GoogleTest cases for exact quotes, historical dates, provider waits, freshness and cache proposals |
| `sqlite-reference-capture-debug` | `-L '^reference-capture-values$'` / `-L '^sqlite-reference-capture$'` | 34 structural codec methods/46 invocations and 38 real-SQL methods/67 scenarios |
| `dev-server-debug` | `-L '^dev-server$'` | Development walking skeleton: eight examples and invalid command lines over the reference intake/application path with real SQLite; not the production host |
| `sqlite-account-sessions-debug` | `-L '^sqlite-account-sessions$'` | 44 real-SQL methods for physical current facts, full conditional writes and compiled-prefix/frame equality; host login/authority remains separate |
| `sqlite-permission-graph-debug` | `-L '^sqlite-permission-graph$'` | 44 reviewed Qt methods / 94 invocations; real-SQL graph/CAS acceptance; authenticated saves remain separate |
| `sqlite-reference-authority-debug` | `-L '^sqlite-reference-authority$'` | 59 reviewed Qt methods / 214 invocations; real-SQL current original-author/capability/graph authority and selected historical reads; host/API consumers remain separate |
| Required Qt CI | `-L '^contribution-review$'` | 41 real-SQL component invocations for preview, bounded serial execution, authority, replay, Silent choices and v19. Host command composition and reply eligibility remain #294. |
| Required Qt CI | `-L '^storage-027$'` | 316 real-SQL invocations across catalog (16), commands (203), and readers (97), plus two Qt hooks per suite. Covers v21 migration, durable milestone interruption, replay, playback evidence, and successor readers. The opted-in test profile is disposable. Timeline and host composition remain #238 and #294. |
| Required Qt CI | `-L '^storage-025$'` | STORAGE-025 guarded shared readers: 23 writer invocations (SQLite 3.43.0 floor, guard observation, retained and row-reader bounds, value-equivalent charge), the floor's functional check on CI's Qt SQLite plugin (prints its version), the `hard_heap_limit` memory witnesses (retained read; late-playback handoff, both predicate branches), 18 financial refund invocations (journal, reference and `bytes(8)` bounds, the `:1361` crossing path, the C10b lossy key), 9 milestone invocations (C7 presence of predecessor, prefix links and hold history, the bonus job slot, the reference and edit-result constants, guarded widths) and 22 interruption invocations on the STORAGE-027 populated store (C7 replacement evidence and its allowance edge, the review cell reserve, bonus-slot and conditional playback presence, N/N+1 per family, the automation and bonus-payload constants, guarded widths), 19 clock invocations on the #834 W2-W5 store (seed readback pending presence, slot and root document N/N+1, pending controls, the fenced replay, over-allowance, the clock document constant, guarded widths, the plan `component` bound) and 4 intake receipt invocations (the 9-byte contribution id, over-allowance, guarded widths), each plus two Qt hooks. No storage-025 suite carries `intentional-red` |
| Required Qt CI | `-L '^rate-credentials$'` | 20 synthetic invocations plus 2 Qt hooks for guarded FX credentials, exact scope and revision, revocation, uncertain writer settlement and reply evidence on disposable SQLite. Live keyed composition and rotation qualification remain separate. |
| Required Qt CI | `-L '^modifier-capture$'` | 34 real-SQL invocations plus 2 hooks for captured arrival, exact historical selection, audited overrides and display projection. Live intake composition and persisted names (#777) remain separate. |
| Required Qt CI | `-L '^session-installation-epoch$'` | 50 session/reference and 16 rate cases for acknowledged epoch rotation, queued work, and unchanged authority controls using disposable SQLite. Held transport replies and composed production rate commands remain separate. |
| Required Qt CI | `-L '^app-access$'` | 13 access-check invocations and 2 disclosure invocations (API-037) with real SQLite: permission, reference, service and source inability escape and roll back (503), while denial and unknown permission stay denied (403). HTTP route mapping remains #292. |
| Required Qt CI | `-L '^api-038$'` | 27 disclosure invocations plus 2 hooks (API-038, revised by API-039) with real SQLite: a thrown authority missing/unavailable or permission facts_unavailable in either disclosure read is unknown permission and a thrown denied is denial (disclose_denied, or active_hold without details), while inability escapes and rolls back. |
| Required Qt CI | `-L '^api-039$'` | 126 disclosure and execution parity invocations plus 2 hooks (API-039) with real SQLite: for the same cause, both disclosure reads map exactly as the execution check (reference-authority-v1 Correction 3). Missing retained SRX1/SRA1, unavailable configuration and thrown denied/missing/unavailable/facts_unavailable answer false; other non-limit codes are invalid_data; inability, including an allocator exception from the borrowed authority source, escapes unchanged and rolls back. |
| Required Qt CI and native CI (`api-host-native-debug`) | `-L '^api-004$'` / `-L '^api-004-host$'` | API-004 (#284, #451): 27 pure rows on the negotiation library (N01–N23 negotiation, S01–S03 overlay pages, S06 the built pages equal the tracked `web/overlay/output`) and 4 host rows (H01, H04, S04, S05) on the real Drogon transport over loopback; the pure rows run as two complete Qt runners (2 ctest entries, CI checks 23 and 4 methods), the host rows as one ctest entry per row |
| CI job `web` | `npm run test:unit` / `npm run test:e2e` in `web/overlay/` | #451, #455, #1661: the two overlay pages. 75 Vitest cases for rows T01–T10, P01–P09 and C01–C09 (strict wire parsing, exact H:MM:SS, half-to-even percent and points, the 1 s poll, stale and failed polls, the fragment credential, the tracked pages); 35 Playwright cases on the Chromium headless shell for T02, P01, C01, C02, C03 (redirect), C06, C08, K01–K07 (a changed fragment stops the poll and reloads the page, so reads follow a replaced credential) and V01–V06 (the slim bar at 1920 × 1080: every state, place and size, reduced motion, long values, contrast) against the tracked pages, with fake answers on a synthetic origin |
| Required Qt CI | `-L '^twitch-001$' -LE '^intentional-red$'` | TWITCH-001 (#333) suites turned green so far, each with its two Qt hooks: controls (2), the TWA1 codec (27 records invocations), the writer-outcome mapping (39 store-outcome invocations, C333-WB/-ADM/-FENCE) and the #270-backed `SqliteGrantStore` on real SQLite (2 controls and 176 sqlite-store invocations, C333-ADAPTER/-ORDER/-AEAD/-PUT and the #963 `AU_` rows of the management audit writer, relation and v29 step, with a synthetic #270 key), and the service's setup, authorize URL and probe (44 setup invocations against fake ports, C333-REG/-CB/-STAGE/-STATE/-WB/-ADM/-UNREAD/-DUP/-UNLOADED), grant callbacks (35 callback invocations, C333-EMPTY and the #1657 rows CALLER01, CALLER02 and ATTEMPT01), management against stored grants (42 management invocations, with the I333-RETRY rows and the #963 audit rows of `twitch-management-audit-v1.md`: one durable row per management unit in the same transaction, on the v29 relation), the 333.43 erasure gate (12 erasure invocations: a replaced global allocator scans freed and live heap blocks, with negative and positive controls), leasing and grant refresh (30 refresh invocations) and validation, health, disconnect and store failures (77 health invocations). Synthetic values only. Every twitch-001 suite runs here since I5; live Twitch behaviour remains gate G-3. |
| Required Qt CI | `-L '^twitch-001c$'` | 40 TWITCH-001c (#1118) rows, one run each: the production Twitch `HttpPort` adapter (Qt Network, first-party HTTP/1.1 codec) against an in-process TLS loopback peer whose certificates a CTest fixture generates with the openssl CLI. 30 adapter rows (exact request bytes, response framing and bounds, `not_sent` before the first request byte including the ALPN offer of exactly `http/1.1`, `outcome_unknown` after it, the OpenSSL backend) and 10 erasure rows on the 333.48 heap-scan pattern (7 rows, 3 controls). Loopback only: no request reaches Twitch; live checks are G-3 (#342) |
| Required Qt CI | `-L '^twitch-ws$'` | 23 TWITCH-WS (#1347) rows, one run each: the outbound WebSocket client port's Qt WebSockets adapter against one in-process TLS loopback peer that answers the RFC 6455 upgrade itself and writes well-formed frames only, with certificates a CTest fixture generates with the openssl CLI. Messages, fragmentation, pings and pongs, close codes, the 1 MiB bound, open failures and the 10 s open deadline, refused URLs, the URL never logged, the OpenSSL backend. Loopback only: live Twitch and Astro endpoints are #342 and #375 |
| Required Qt CI | `-L '^twitch-005b$'` | 30 TWITCH-005b (#1348) rows in the api-006 step, one QtTest function each: the Twitch EventSub `StartupProfile` (positionless first-connect cut, no live frontier), the type-bound disjointness validator, the #335 Event -> Item mapping, and the shipped intake owner on real SQLite through the api_006 fixture (activation, live admission, replay, and the refusals of CheckpointFirst, OpenGap, import and pre-activation items). Examples: `tests/qt/api_006/TWITCH_INTAKE_EXAMPLES.md`. Durable gap rows (#1351), the composer (#1306) and live Twitch behaviour (#342) are separate. |
| Required Qt CI | `-L '^streamelements-intake$'` | 12 #1078 rows (16 QtTest invocations: L1 has five data rows) in the api-006 step: the StreamElements Astro `StartupProfile` (positionless first-connect cut; other purposes and pages `temporarily_unavailable`; no live frontier), the #369 Attempt -> Item mapping with an empty disjointness proof and no activity, and the shipped intake owner on real SQLite through the api_006 fixture (activation next to the Twitch lane, the #374 `HistoryRefusal` blocking it, CheckpointFirst, and live tips held audit only, also with an equal transactionId, amount, username or createdAt). Fail closed: no StreamElements tip is credited until the owner decides the 1078.1 specification gap. Examples: `tests/qt/api_006/STREAMELEMENTS_INTAKE_EXAMPLES.md`. Live Astro behaviour is #375. |
| Required Qt CI | `-L '^streamelements-hold$'` | 27 STREAMELEMENTS-002b (#1392) cases in the api-006 step. Synthetic Astro frames exercise the production `HoldOwner` on real SQLite, including synchronous handoff, owner-thread completion, audit capture, numeric overflow holds, replay, conflicts and refusals. Ordinary tips remain audit-only. Separate eligible synthetic inputs verify repeated-payment holds and read back the contribution’s `settlement_admission` with the settlement gate unresolved. Live Astro behaviour is #375. |
| Required Qt CI | `-L '^se-setup-1375$'` | #1375, the StreamElements JWT console (rows S1–S9 in `server/src/streamelements_console.hpp`): 21 rows K01–K21 in 36 QtTest invocations (data rows for the refusal sweeps, a whole-token control and both hooks) on a real disposable provider-credentials store with the synthetic #270 key. Peer-uid and folder checks, the request and JWT byte rules, the 65,536-byte bound, `busy`, a prior record that does not authenticate, rollback and unknown outcome, no JWT in any Qt message or reply, a disconnect after the commit, no key, the audit port in the write and without one (#1688: K19–K21), and the CLI (stdin line, echo off on a pseudo-terminal, local bound). No request to StreamElements; validation is #374/#375. |
| Required Qt CI | `-L '^twitch-console-977$'` | #977, the Twitch console (rows T1–T9 in `server/src/twitch_console.hpp`; state-v1 §3 "Console authority", §7 "Console-begun attempts"): 28 rows W01–W28 in 53 QtTest invocations (data rows for the refusal sweeps and the CLI, a whole-token control) and both hooks, on the TWITCH-001 fake ports and a real local socket. Peer-uid and folder checks, the four commands and their byte rules and bounds, the console authority (no `AuthorityPort` call, no unit authority, the fixed audit references), a session-begun attempt keeping its check, a session completing no console-begun attempt (W28, #1657), the cut lines, `busy`, the deadline, a disconnect during the call, no secret or code in any reply, Qt message or audit fact, and the CLI (stdin lines, echo off on a pseudo-terminal, local bounds, reply checks). No request to Twitch. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.login`, `desktop-client.transport`, `desktop-client.quick`) | #412 DESKTOP-001, the narrowed MVP desktop shell and local login (`http-api-login-v1`, `http-api-v1` revision 9): case table D01–D36. Login suite: 38 QtTest invocations and both hooks on the fake server (login outcomes and labels, `api.login.v1` gating, the in-memory token, the composition). Transport suite: 10 cases and both hooks against an in-process loopback `QTcpServer` on 127.0.0.1:0 (request envelopes, no cookie replay, no redirect, the 10 s timeout, a closed port, the composed login); a sandbox without loopback cannot run it. Quick suite: the `DesktopLogin` case adds 13 Qt Quick invocations and its hooks (states, address check, Twitch unavailable, labels in en and de, password clearing, retranslation). No live server. |
| Required Qt CI | `-L '^desktop-client$'` (suite `desktop-client.owner-setup`, plus rows in `desktop-client.transport` and `desktop-client.quick`) | #1187 DESKTOP-001B, initial-owner setup next to local sign-in (`http-api-owner-setup-v1`, `http-api-login-v1` l.68, capability `api.owner-setup.v1`): case table D01–D10. Owner-setup suite: 37 QtTest invocations and both hooks on the fake server (capability gating with the near-miss identifier, no owner query, the exact three-member body, 8 codes shown until acknowledged, 17 one-defect malformed results, every 503 the one label, 403/400/404/413 failures, no answer without retry, no secret kept in any model property or log message, codes wiped when the connection leaves Connected). Transport suite: 2 more cases on the loopback peer (`X-Subathon-CSRF: 1` without Origin on setup, and login after setup with both absent), 14 with the hooks. Quick suite: the `DesktopOwnerSetup` case adds 7 Qt Quick invocations and its hooks (hidden without the capability, offered next to sign-in, the codes once, the label in en and de, fields cleared), 45 in all. Synthetic values built at run time. No live server. |
| Required Qt CI | `-L '^desktop-timer$'` | #414 DESKTOP-002 adds 18 Qt Test cases (T01–T18) to the 67 existing cases, plus two suite hooks. A fake clock and transport exercise one-second polling, local countdown and expiry, strict snapshot decoding, independent pauses, command outcomes, explicit retry, session loss and late replies. |
| Required Qt CI | `-L '^desktop-client$'` | #414 DESKTOP-002 adds one loopback case (T19) for authenticated timer requests and one offscreen Qt Quick case (T20) for Start, Pause, Resume, Retry, English/German labels and dark appearance. The five suites run 231 cases and 18 hooks in total. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-milestone$'` | #422 DESKTOP-006 adds 34 Qt Test cases (M01–M19, G1–G2, G4–G9 and V1–V7) for the protected progress read, the committed prefix, exact point and percentage display, session changes, polling and expiry. The two suites run 80 cases and four hooks, including the unchanged #1179 fixtures. |
| Required Qt CI | `-L '^desktop-client$'` | #422 DESKTOP-006 adds one loopback case (G3) for the authenticated GET and two offscreen Qt Quick cases (U1–U2) for the read-only shell panel, English and German labels and live appearance changes. The five suites run 231 cases and 18 hooks. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suite `desktop-client.overlay_links`, plus rows in `desktop-client.transport` and `desktop-client.quick`) | #1654, the links for OBS in the desktop program (`http-api-overlay-links-v1`): case table M01–M09, L01 and U01–U04. A scripted peer gives every answer to a read, an issue and a revoke, among them lost and late ones. The rows check that no command is sent twice, what the owner is told, that a new link is held only while it may be shown, and that no property, message, title or file contains it. The Quick rows use the shipped window by keyboard, in both languages and themes. Every link is synthetic. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.quick` and `desktop-client.quick-main`) | #1663, the menu at the side and its pages: case table P01–P15 in `tst_pages.qml` (P11 in `tst_overlay_links.qml`). The shipped window at 940 × 600 with scripted answers: which pages there are and what stands on each, mouse, keyboard and screen reader, the time in the menu in every timer state and after a loss, the covered link. The older rows run on the page where their part now stands. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.login`, `desktop-client.transport` and `desktop-client.quick`) | #1664, signing out in the desktop program (`http-api-login-v1` §3, §4): case table G01–G11, W01–W02 and U01–U08, the last in `tst_pages.qml`. A scripted peer gives every answer to the sign-out, among them refused, unusable, lost and late ones. The rows check when the token goes and when it stays, that nothing is sent twice, the exact request on a loopback peer, and that no page, link, question or late answer of the old session is left in the shipped window. That the server really ends the session is `F03_logout` in `tests/qt/api_009a_host`. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suite `desktop-client.elements`, plus rows in `desktop-client.transport` and `desktop-client.quick-connections`) | #1653, the StreamElements token in the desktop program (`http-api-streamelements-setup-v1`): case table M01–M14, W03–W05, E01–E04 and E06–E08, the last in `tst_elements.qml`. A scripted peer gives every answer to the read and to the token, among them refused, unusable, lost and late ones. The rows check that a token is sent once, what the owner is told after each answer and the reads that follow, the exact request on a loopback peer, that a sign-in of four minutes opens no form, and that no property, message, file or later request holds the token. The Quick rows use the shipped window by keyboard, in both languages and themes. Every token is made up. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suite `desktop-client.twitch_setup`, plus rows in `desktop-client.transport` and `desktop-client.quick-connections`) | #1698, the Twitch application in the desktop program (`http-api-twitch-setup-v1`): case table M1–M7, W1–W2 and Q1–Q4, the last in `tst_twitch_setup.qml`. A scripted peer answers the state read and the entry with chosen replies of the contract and with refused, unusable, lost and late ones. The rows check that an entry is sent once, what the owner is told after these answers, that all 19 named refusals are read and that seven of them say more than the general refusal, the exact request on a loopback peer, that a sign-in of four minutes opens no form, that the fields are wiped when the form closes or the window is taken down, and that neither an input nor an attempt address is in the places looked at: the model's properties and messages at each change, its later requests, and the texts, title and preferences file of the window. The Quick rows use the shipped window by keyboard, in both languages and themes. Every input is made up. Live server and Twitch verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.twitch_setup` and `desktop-client.quick-connections`) | #1707, the state of the link on the Twitch card (`http-api-twitch-setup-v1` §4): case table M8 and Q5, the last in `tst_twitch_setup.qml`. A scripted peer answers all 40 combinations of state, reason and login. The rows check the exact words of five of them in the shipped window, in English and German, that a login is never read as markup, that every new read replaces all three parts, that they stay during an own entry and go when the facts are 3,001 ms old, after a 403, an unusable read, a loss and the end of the session, and that the login stands in one place only. Every login is made up. Live server and Twitch verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suite `desktop-client.twitch_setup`, plus rows in `desktop-client.transport`, `desktop-client.quick-connections` and `desktop-client.quick`) | #1702, linking the Twitch account in the desktop program (`http-api-twitch-setup-v1`): case table M9–M19, W3–W4, Q6–Q10 and G1, the last in `tst_guided_setup.qml`. A scripted peer answers the reads, the start and the finish with chosen replies of the contract and with refused, unusable, lost and late ones, and a recorder stands in for the browser. The rows check which addresses of Twitch are accepted and when they are gone, that every command is sent once and only on a press, what the owner is told after each answer and each of the 19 named refusals, that another account needs the owner's agreement, the exact requests on a loopback peer, and that neither address is in the places looked at. The Quick rows use the shipped window by keyboard and mouse, in both languages and themes. Every address is made up. Live server and Twitch verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.login`, `desktop-client.elements`, `desktop-client.twitch_setup` and `desktop-client.quick-password`, plus rows in `desktop-client.transport` and `desktop-client.quick-connections`) | #1723, the password in place when the sign-in is too old (`http-api-login-v1`): case table P1–P13, K1–K7, V1–V8, N1–N2 and Y1–Y4, the last in `tst_password.qml`. A scripted peer answers the second sign-in and the end of the earlier session with accepted, refused, unusable, lost and late replies, and an injected clock stands in for the minute. The rows check that a password is sent once, that no failure ends the session, that the earlier session is ended once after a minute and never before the owner's own sign-out, when the question opens, stays and closes, that nothing is saved before the owner types again, the exact requests on a loopback peer, and that neither password nor user name nor earlier token is in the places looked at. The Quick rows use the shipped window by keyboard, in both languages and themes. Every password is made up. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.quick-main` and `desktop-client.quick`) | #1665, the page Timer as drawn, with the next milestone and the two services beside the dial: case table O1–O7 in `tst_orbit_main.qml`. The shipped window at 940 × 600 and 1300 × 800 with scripted answers: what each card says for every kind of answer, in English and German, which card is missing when the server does not offer its read, that the same words stand on Connections, that a refused read clears its own card at once and a loss clears both within five seconds, and that the longest numbers of the contract fit. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` and `-L '^desktop-milestone$'` (suites `desktop-client.quick-main`, `desktop-client.quick` and `desktop-milestone.models`) | #1667, the list of all milestones on their page: case table S1–S7 in `tst_orbit_main.qml`, plus the targets and the count in every expected value of `desktop_milestone_tests.cpp`. The shipped window at 940 × 600 and 1300 × 800 with scripted answers of none, two and 64 targets: every target in its order with the mark that the server's count gives, in English and German, the names for a screen reader, the keyboard, a new read that keeps the line, its focus and the place, no list at once after a refused read and within five seconds after a loss, where the focus then goes, and that the longest number of the contract fits. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.models`, `desktop-client.transport` and `desktop-client.quick`) | #1762, the page Time, which only shows (`http-api-setup-time-v1`): case table M1–M3, U1, U3, U4 and Z1–Z10, the U rows and Z6–Z9 in `tst_pages.qml`. A scripted peer answers the read with the examples of the contract, the ends of every range, ten wrong bodies, refusals, and lost and late answers. The rows check the exact request, that no old value stays after a refusal, a loss, a sign-out or 3,001 ms, that only the server's answer fixes the settings, the hard end across both clock changes of Europe/Berlin and at UTC+5:45, and every word in English and German in the shipped window at 940 × 600 and 1300 × 800, by keyboard and mouse. The time zone is injected. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.models`, `desktop-client.transport` and `desktop-client.quick`) | #1763, the initial time and the maximum edited and saved on the page Time (`http-api-setup-time-v1`): case table M4, M8–M13, P1–P7, W1, U5–U7 and U10–U12, the U rows in `tst_pages.qml`. A scripted peer holds, confirms, refuses, garbles and loses saves. The rows check the exact request with every member that was not edited, that it goes out once, that only the server's confirmation counts as saved, every refusal, that an unconfirmed save is repeated only by the owner and then byte for byte, that a change or a start elsewhere stops the save, wrong entries, the largest and smallest values, what stays after a loss and a refused sign-out and that nothing stays after the session, and the setup's three new hints. The window rows use keyboard and mouse in English and German, both themes, 940 × 600 and 1300 × 800. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.models` and `desktop-client.quick`) | #1679, the hard end and the settings at zero edited on the page Time in the same draft and save (`http-api-setup-time-v1`): case table M5–M7, E1–E13, C1–C4, U2, U8, U9, U13 and U14, the U rows in `tst_pages.qml`. The rows check that the moment shown is the one sent, both clock changes of Europe/Berlin, the first and last moment that can be entered, a hard end that nobody edited down to the millisecond, a change of the computer's time zone, wrong dates, times and periods, every number at its limit, both choices, a retry with the same bytes, what stays after a refusal, a loss and a start elsewhere, that nothing stays after the session, and where Timer and Server send the owner once a hard end has passed. The window rows use keyboard and mouse in English and German, both themes, 940 × 600 and 1300 × 800. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.models`, `desktop-client.transport` and `desktop-client.quick`) | #1784, the page Rules, which only shows (`http-api-setup-rules-v1`): case table D1–D8, M0–M5, X1 and V0–V6, the V rows in `tst_pages.qml`. A scripted peer answers the read with the example of the contract, an empty list, a body at and over the size limit (#1785: also over a real connection), unknown and wrong bodies, refusals, and lost and late answers. The rows check the exact request, that nothing is read before the page is opened or after it is left, that a reply is shown whole or not at all, that no old rule stays after a refusal, a loss, a sign-out or 3,001 ms, that the selected rule stays the same in a new list, and times and points at the ends of their ranges and one below the lowest (#1785). The window rows use keyboard and mouse in English and German, both themes, 940 × 600 and 1300 × 800. Live server verification remains separate. |
| Required Qt CI | `-L '^desktop-client$'` (suites `desktop-client.models` and `desktop-client.quick`) | #1785, when each rule applies, on the page Rules (`http-api-setup-rules-v1` §2): case table A1–A7, D1–D4 and BV1–BV6, the BV rows in `tst_pages.qml`; the lists that V1–V6 of #1784 expect hold these lines too. A scripted peer answers the read. The rows check every kind of event, condition, comparison and state in English and German, moments, times, points, counts and amounts at their limits and as written, text of the owner unchanged, the numbers of nested groups, that one unknown word or wrong form anywhere, also in a rule that is off, refuses the whole reply, that links are followed only through one tree of at most 16 levels, that the conditions change with the selected rule and with the language without a read, and that the reading place stays. The window rows use the keyboard in English and German, both themes, at 940 × 600. Live server verification remains separate. |
| `core-acceptance-debug` and required Qt CI | `-L '^acct-012$'` | ACCT-012 PR-I1 and PR-I2 (#1046), settlement policy for unverified refund coverage. In the core job: 20 assessor/evidence-service cases and 4 rule-simulator budget cases. In the qt job, with real SQLite, each suite plus 2 hooks: 8 refund, 6 status, 50 storage-carrier (v26 side tables, below-v26 refusal, stored-row refusals, bounds and byte charge), 34 codec (AIC1\3 and review wire), 12 modifier-capture budget, 69 reference-values and 20 reader-control invocations (the #941 readers and four carriers after the v26 step). |
| Required Qt CI | `-L '^access-001a$'` | ACCESS-001a (#1387), the v27 identity storage step with real SQLite: 8 rows plus 2 hooks. The production entry, the fresh store at 27, the v26 advance, the five table shapes, CHECK, key and foreign-key refusals, the exact-head gates, the RULES-007 host head and the recognition charge (`identity-storage-v1.md` §9). The SQL producers are #1401. |
| Required Qt CI | `-L '^api-009a$'` | API-009a (#1464, #1700, #1750) runs 56 cases plus 2 Qt hooks in one suite with `SUBATHON_BUILD_API_009A_TESTS=ON` in `sqlite-reference-capture-debug`. A01–A07 cover the sample, file and provider settings, restart binding, fresh and refused stores and interrupted installation. B09 covers clock failure. A12–A14 and B10 distinguish ordered stops from activation refusal and clock faults. A11 checks that shutdown rejects new work, retires the scheduled wake, and drains accepted work exactly once before the writer connection is removed and Qt can exit. A15 (#1700, #1750) starts the built program on 27 invalid files: one line names the kind of fault and the key, no value of the file and no path is shown, and no database is created. For #1750, A16 starts files with a correct exclusion, and A17 refuses a wrong one before the database, also when a started timer is bound to it. |
| Required Qt CI | `-L '^api-009a-3$'` | API-009a-3 (#1468, #1682, #1700, #1678, #1774, #1761) runs 73 cases plus 2 Qt hooks in one suite with `SUBATHON_BUILD_API_009A_3_TESTS=ON` in `sqlite-reference-capture-debug`. The program's first Start commits W1 with R and R2 once (B03–B04), the hard end at Start (B05), permission and a lost COMMIT acknowledgement (B06), restart without an offline debit (B07), a pending pair at opening served with the timer family unavailable (B08), manual pause (B10) and the provider gate, which opens only after Start is saved or on a started head at entry (C01g, C08g, G01). #1682 adds the saved timer at start: the newest revision, damaged and unknown sections, a timer that does not fit the file, and the replacement alone (S01–S09). For #1700, S06 also starts the built program and reads its line. #1678 adds the save against a Start and another save in one turn, and a lost COMMIT acknowledgement (S10–S13), and a timer reference that begins with U+FEFF (S14). #1774 adds saved rules at start: with a saved timer, at the size limit, rules that do not fit the file, damaged rules and an invalid file (S15–S20). #1761 adds the save of the rules against a Start and another save in one turn, and a lost COMMIT acknowledgement (S21–S24). |
| Required Qt CI | `-L '^api-009a-4$'` | API-009a-4 (#1469, #1771, #1783) runs 431 cases in seven suites with `SUBATHON_BUILD_API_009A_4_TESTS=ON` alongside API-009a in `sqlite-reference-capture-debug`. Scripted providers and real SQLite cover lane activation and authority, Twitch EventSub, record-only StreamElements tips, pause and rule credit, restart, milestone reads, queued cutoff notices and a synthetic refund with replay. The recovery suite (#1622) restarts and credits at the production writer limits with 300 to 344 credited events, open attempts and damaged chains. The accept suite (#1619) credits one held Cheer after consent and repeats, interrupts and damages that credit. For #1771, MR01–MR14 compare the stored milestone history row by row: the first Start, live and accepted crossings, 64 targets, a refund, restart, a failed and an uncertain write, a damaged history and an event that an older version started. |
| Required Qt CI | `-L '^overlay-grants-484$'` | #484 and #1649 run 23 grant cases and six migration cases in two suites with `SUBATHON_BUILD_OVERLAY_GRANTS_484_TESTS=ON`. They check isolation, replacement, account issue and revoke, damaged pairs, commit outcomes, verification, v31 constraints and the guarded upgrades from v30 to v34. |
| Required Qt CI | `-L '^twitch-007$'` | #1549 enables `SUBATHON_BUILD_TWITCH_007_TESTS` alongside API-009a-4. Three Qt suites exercise synthetic EventSub traffic, disposable SQLite and unchanged Twitch and intake cases. A fourth check scans the default archive and an opt-in executable. Live verification stays in #342. |
| Required Qt CI | `-L '^streamelements-005$'` | #1525 adds two opt-in Qt suites and a default archive absence check with a positive control. Synthetic Astro traffic and disposable SQL only. Live verification stays in #375. |
| Required Qt CI | `-L '^scene-drafts-1262$'` | #1262 runs 80 cases with `SUBATHON_BUILD_SCENE_DRAFTS_1262_TESTS=ON` across three SQLite suites covering draft transactions (25), stored bytes and size limits (40), and upgrade and restart from v31 to v35 (15). |
| Required Qt CI | `-L '^writer-profile-889$'` | #889 runs 26 cases in two suites with `SUBATHON_BUILD_WRITER_PROFILE_889_TESTS=ON` alongside API-009a-4. They check the production writer profile (code-derived, not measured), startup refusal, defaults, scripted intake and restart on real SQLite. #1678 adds a credit after the file was edited before the first Start. |
| Required Qt CI | `-L '^config-1417$'` | CONFIG server-file revision 2 (#1417): 18 rows plus 2 hooks in one suite. F01-F15: revision-1 files keep loading under the revision-1 table and R, revision 2 decodes the optional StreamElements channel id and Twitch callback URL with their bounds and check order, F14 resolves the settlement setting on the SESSION-018 store, and F15 is the D11 refusal after a changed file. M01-M03: the operator message `configuration.changed_after_start` in both languages, the header's mapping from the reason `configuration.changed-after-start`, and that reason unchanged. The production caller of the policy check is #1306. |
| Required Qt CI | `-L '^api-009a-2a$'` | API-009a-2a (#1465) runs 24 cases plus two Qt hooks in one suite. Enable `SUBATHON_BUILD_API_009A_2A_TESTS` with `sqlite-reference-capture-debug` for a local run. The suite checks the complete catalog, validates and upgrades the three legacy profiles, and exercises rate enrollment and one-time authenticated owner setup through the SQLite writer. Execution checks reread timer USE and rule USE and GRANT after restart or revocation. A configured fixed delta may change amount only within its granted kind and target. |
| Required Qt CI | `-L '^api-009a-4a$'` | API-009a-4a (#1466) runs 23 cases including the upgrades from v30 to v34 plus two Qt hooks in one suite. Enable `SUBATHON_BUILD_API_009A_4A_TESTS` with `sqlite-reference-capture-debug` for a local run. The suite checks pause and eligibility at intake, retained rule facts and author, bounded pending pages, exactly one contribution credit across replay, rollback and restart, and that recovery passes a refused receipt and continues in phase and receipt order (#1483). |
| Required Qt CI | `-L '^api-013-dec$'` | API-013-DEC (#1452): the pure login and owner-setup body decoders, built with `SUBATHON_BUILD_API_013_DEC_TESTS`. 27 rows (DA01–DA20 login and logout body, DS01–DS07 owner setup) in 91 QtTest invocations plus 2 hooks: the closed schemas of LG/OS §2, per-member quoted and decoded bounds, the 4096-byte body, the typed cause of the first failure, exact decoded bytes, and a pass 2 that writes into the caller's span only (no write on refusal or wrong span size, no allocation). The #1129 port adapter and route wiring are #1280. |
| Required Qt CI | `-L '^api-002$'` | API-002 (#280): the timer lifecycle routes of `http-api-timer-lifecycle-v1`, built with `SUBATHON_BUILD_API_002_TESTS`. 31 rows plus 2 hooks (33 QtTest invocations): the GET values, Start and manual-pause replies and closed bodies (TL §2–§5, §7) against fake ports, the registry rows of gate G3, and the Start admission with the work's own observation (gate G5, S12/S03) on the SESSION-018 store. The live-clock G2 rows (S2, R988-4) run in `storage-836-runtime`. The access step, route table and composition are #1306's. |
| Required Qt CI | `-L '^api-882$'` | API-882 (#882), connector intake review holds on step v28 with real SQLite: 161 QtTest cases plus two hooks per suite in five suites (step, repeat, overflow, order, and the refusal sweep in data rows). The step suite follows head 31 with two #484 cases for fresh creation and upgrade refusals. M1 and M2 still pin v29. The v28 entry and the v27 upgrade, both hold reasons, the payment-reference registry, key ownership and lane order, and the below-28 `unavailable` with no write (CD-4) (`connector-intake-holds-v1.md` and its order file). P9, P10, P13, L10 and the history-slot A.2a replay (CD-8) are #882's follow-up. |
| Required native CI (`api-host-native-debug`) | `-L '^access-001b$'` | ACCESS-001b (#1401, Part 1) and ACCESS-001c (#1409) and the #1470 rows R14 v30, R14 v29 and R20 plus the R14 and R20 upgrades to v31–v35: 51 rows, one process each. The SQL identity producers P6–P14 on a real v27 store, bound through the writer-session seam; the below-v27 rule on the sealed v26 head; P15's candidate format; P9 and P14 staging in the bound transaction (R36p); and both API-013/014 stage bodies binding the producers to their session and stage clock and revoking them before F5 and COMMIT (advisor 1401.3, 1401.5, 1409.1). R36h is #1306. |
| Required native CI (`api-host-native-debug`) | `-L '^access-008$'` | ACCESS-008 (#585): 64 rows, one process each, built with `SUBATHON_BUILD_ACCESS_008_TESTS`. The local-login owner of the sign_in purpose on the API-013 host rig (real store, writer, host and crypto; simulated P6 directory and admission): verify, acceptance, the one refusal member, post-login upgrade and conditional save, registry, its own deadline and the owner side of `with_accepted`/`settle_mint` (advisor 585.2). The unknown-username rows follow the G1 correction (host rebase item 6, owner DS = A). |
| Required Qt CI | `-L '^session-002$'` | SESSION-002 (#262) T1, built with `SUBATHON_BUILD_SESSION_002_TESTS`: `session-002-store` (17 rows plus 2 hooks: the account-session store's lifecycle writes and reads, Q4 acceptance age) and `session-002-lifecycle` (120 rows plus 2 hooks: the lifecycle service on a fake host, LC §§1-8, with wrapped libsodium for the token). |
| Required native CI (`api-host-native-debug`) | `-L '^session-002-host$'` | SESSION-002 (#262) T2: 37 rows, one process each, built with `SUBATHON_BUILD_SESSION_002_HOST_TESTS`. Lifecycle dispatch on the original login request and the local-login mint on the ACCESS-008 rig (case table rows 38, 39, 65-69, 71-73, 76-81): membership, freshness, lineage, one reservation, settlement, retention, entry refusals and the attempt limit. Never in the Qt job (262.15). |
| Required native CI (`api-host-native-debug`) | `-L '^session-003-host$'` | SESSION-003 (#264): 30 rows, one process each, built with `SUBATHON_BUILD_SESSION_003_HOST_TESTS`. The shipping Drogon transport composed through `session_access` on the real Host and the S4 entry (advisor 264.5): desktop bearer served, cookie paths answer 503 `unavailable`, rejection at execution (revoked, expired, policy not current), the BF correction 23 401/challenge/reauthenticate heads on the wire and their guards, and the last of 128 routes is served. Loopback only, synthetic tokens. |
| Required Qt CI | `-L '^api-013-reg$'` | API-013-REG (#1280) part B, pure: built with `SUBATHON_BUILD_API_013_REG_TESTS`, 14 rows in one QtTest process plus 2 hooks. The `desktop_sign_in` guard purpose (POST only, Origin and marker both absent, stray credentials ignored; EI A), the EG A1 secret carrier's exact LoginResult and OwnerSetupResult bodies and its refusals, and the five negotiation registry entries in order. |
| Required native CI (`api-host-native-debug`) | `-L '^api-013-reg-host$'` | API-013-REG (#1280) part B, host: 45 rows, one process each, built with `SUBATHON_BUILD_API_013_REG_HOST_TESTS`. The AUTH routes on the shipping Drogon transport over loopback (dispatch, 200 token reply, 403 refusal and guard refusals, fixed 503 for refused bodies under owner EH = B2, correlation echo, budget, permit) and the production login issue parts on the ACCESS-008 rig, and the owner-setup route with its `public_pre_session` guard (owner ET A: marker absent or one `1`, Origin absent or the configured one), and the fixed 503 when a request ends without a reply (owner EV = A, HB14). Synthetic values only. |
| Required Qt CI | `-L '^api-010$'` | API-010 (#560), the reference HTTP profile without a Host, built with `SUBATHON_BUILD_API_010_TESTS` and `SUBATHON_BUILD_REFERENCE_INTAKE_BASELINE`: 27 rows in two suites. Negotiate N01–N16 (16): `reference.v1` version and capability selection, the request checks and the correlation echo (RH §4). Snapshot (11): the TimerSnapshot encoder (S01–S08), the reply rule for a not-started and an abnormal commit (R08, R11) and the per-route in-flight gate (P06). Synthetic values only. |
| Required native CI (`api-host-native-debug`) | `-L '^api-009a-host$'` | API-009a-2 (#1467): 26 rows, one process each, built with `SUBATHON_BUILD_API_009A_HOST_TESTS`. The production Host on the program's writer: activation before clock entry, the reference Host's refusal of a head store, stop order and under-provided limits (A08–A09); the console, network AUTH without edge facts and AUTH routes without edge (A10); console setup codes (D01); owner setup over the wire (D02); the one-time grant at first login, its silence afterwards and a logged refusal that is retried (B01–B02); one elapsed source (D04); the advertised families (D06); overlay pages (D07); inert internal paths and `/api-host/ws` (D13); and the shipped `subathon-server` logging its loopback listener and exiting 0 after SIGTERM (S1). D03's mismatch half belongs to #1306. |
| Required native CI (`api-host-native-debug`) | `-L '^api-009a-3-host$'` | API-009a-3 (#1468): 19 rows, one process each, built with `SUBATHON_BUILD_API_009A_3_HOST_TESTS`. The timer family over HTTP on the composed program: advertised with edge facts and selectable (D06e–D06f), GET, Start and manual pause (D08), closed bodies and representation (D09a, D09c), refused credentials, Origin and cookie forms (D10–D11), no freshness (D11d), a removed grant, an unsynchronized catalog and a pending pair at startup (D12). Local runs need the console socket run folder (docs/AGENT_WORKFLOW.md). |
| Required native CI (`api-host-native-debug`) | `-L '^api-009a-4-host$'` | API-009a-4 (#1469) runs six D05 cases in separate processes with `SUBATHON_BUILD_API_009A_4_HOST_TESTS=ON` alongside the API-009a Host tests. The local clients and owner-only sockets exercise scripted Twitch setup, a missing key and successful and refused StreamElements credential replacement, also when no audit row can be written (#1688). Local runs use the console socket run folder in [the agent workflow](AGENT_WORKFLOW.md). |
| Required native CI (`api-host-native-debug`) | `-L '^overlay-console-484-host$'` | #484 runs nine selectors in the console socket run folder with `SUBATHON_BUILD_OVERLAY_CONSOLE_484_HOST_TESTS=ON`. They exercise the shipped command, private listener, busy and disconnected callers, deployment gating and startup refusal. |
| Required native CI (`api-host-native-debug`) | `-L '^writer-profile-889-host$'` | #889 runs 12 selectors with `SUBATHON_BUILD_WRITER_PROFILE_889_HOST_TESTS=ON` alongside the API-009a-4 Host tests. The shipped server and scripted adapters exercise owner-only sockets, key precedence and writer limits in the console socket run folder. |
| Required native CI (`api-host-native-debug`) | `-L '^deployment-input-1497$'` | With `SUBATHON_BUILD_DEPLOYMENT_1497_TESTS=ON` alongside the API-009a Host tests, 12 selectors (45 cases) launch the shipped `subathon-server` with simulated deployment identities. They check refusals before startup and exercise negotiation, Origin checks, timer authentication and shutdown over loopback without a live edge. Local runs use the console socket run folder in [the agent workflow](AGENT_WORKFLOW.md). |
| Required native CI (`api-host-native-debug`) | `-L '^api-009a-final-host$'` | API-009a final assembly (#1306) runs 13 rows with `SUBATHON_BUILD_API_009A_FINAL_HOST_TESTS=ON`. F01 runs the shipped server in two successive processes on one store, from first-owner setup through Start, pause, restart, resume and logout. F02 uses simulated providers to verify credit and replay before a restart. F07 simulates a fault with a real Host and transaction. F11 (#1649) credits an event after overlay link actions. F12 (#1678) credits an event up to a saved maximum. F13 (#1761) credits an event with a saved rule. Deployment identities are simulated. Local runs use the console socket run folder in [the agent workflow](AGENT_WORKFLOW.md). |
| Required native CI (`api-host-native-debug`) | `-L '^api-982-host$'` | #982 runs E02–E24 in 23 processes with `SUBATHON_BUILD_API_982_HOST_TESTS=ON`. Loopback reads use issued grants, scripted verifier timing, a manual clock and disposable SQLite. Local runs use the [console socket run folder](AGENT_WORKFLOW.md). E01 uses the web job's C01–C03 and C08. |
| Required native CI (`api-host-native-debug`) | `-L '^api-1649-host$'` | Overlay links (#1649) run X01–X12, X16, X17 and the origin row C10 in 15 processes with `SUBATHON_BUILD_API_1649_HOST_TESTS=ON`. The owner makes, replaces and revokes links on loopback, and X12 searches the output and store of the shipped server for link material. Use the [console socket run folder](AGENT_WORKFLOW.md) locally. |
| Required native CI (`api-host-native-debug`) | `-L '^api-290-host$'` | Setup status (#290) uses `SUBATHON_BUILD_API_290_HOST_TESTS=ON`. One process covers P01–P10 and twelve selectors cover H01–H12 on loopback, including owner access, restart, read-only observations and comparison with Start. Use the [console socket run folder](AGENT_WORKFLOW.md) locally. |
| Required native CI (`api-host-native-debug`) | `-L '^api-1678-host$'` | Time settings (#1716, #1678) run V01–V20 in twenty processes with `SUBATHON_BUILD_API_1678_HOST_TESTS=ON`. The owner reads the values of the server file and of a saved timer on loopback, before and after the Start and with a pending review. Refused callers, unknown sections, damaged rules, an unchanged store and private names are covered too. The save covers its row, use without a restart and after one, conflicts, refused input and callers, a past hard end, an exhausted revision, an unknown section, no room, a full queue and a lost acknowledgement. A save without a current time and a known failed commit are read, not tested. The save (#1678) adds its rows here. Use the [console socket run folder](AGENT_WORKFLOW.md) locally. |
| Required native CI (`api-host-native-debug`) | `-L '^api-1729-host$'` | Setup rules (#1729, #1730, #1760, #1774, #1761) run Y01–Y14, Z01–Z19, RD01–RD18 and RS01–RS16 in 67 processes with `SUBATHON_BUILD_API_1729_HOST_TESTS=ON`. Y02–Y06 call the encoder directly: every spelling of the server file, digits, escapes, no rules and the size limit. The others read the rules on loopback, before and after the Start, with a saved timer and after a restart of the shipped server, with refused callers, damaged sections, private names, a pending review, a full queue and a lost acknowledgement. Z02–Z10 call the dry run directly: Z08 compares Z02–Z07 with the setup trial, and Z09 and Z10 have their own expected values. The other Z rows run it on loopback. The RD rows try one change that is not saved on loopback: every kind of change, each refusal and its place, a missing right of the owner, the size limits, refused callers and an unchanged store. RS01 and RS02 read, run and try saved rules, also with the largest revision. RS03–RS16 save one change: every kind, use without a restart and after one, a saved time in both orders, conflicts, refused input and callers, a missing right, damaged sections, a full queue and a lost acknowledgement. A lost pin, a failed allocation, unreadable rights, a save without a current time and a known failed commit are read, not tested. Use the [console socket run folder](AGENT_WORKFLOW.md) locally. |
| Required native CI (`api-host-native-debug`) | `-L '^api-1527-host$'` | Setup trial (#1527) uses `SUBATHON_BUILD_API_1527_HOST_TESTS=ON`. One process covers T01–T12 and nine loopback selectors cover W01–W09. Use the [console socket run folder](AGENT_WORKFLOW.md) locally. |
| Required native CI (`api-host-native-debug`) | `-L '^api-978-host$'` | Provider status (#978) uses `SUBATHON_BUILD_API_978_HOST_TESTS=ON`. One process covers P01–P10, seven cover C01–C07 with synthetic provider ports, and seven cover H01–H07 on loopback. Use the [console socket run folder](AGENT_WORKFLOW.md) locally. |
| Required Qt CI | `-L '^management-1573$'` | The owner check of Twitch management commands (#1573) uses `SUBATHON_BUILD_MANAGEMENT_1573_TESTS=ON`. 19 cases and both Qt hooks in one suite cover rows 1–9 and 11–13 on real SQLite, through the production grant store with a scripted Twitch. |
| Required Qt CI | `-L '^review-1681$'` | The owner review service for held Twitch contributions (#1681) uses `SUBATHON_BUILD_REVIEW_1681_TESTS=ON` alongside API-009a-4. 59 cases and both Qt hooks in one suite use real sessions, permissions and SQLite. They cover access, input and page bounds, preview, decision and Resume, races between operations, interrupted commits, the clock and milestone rereads after a credit, and the rule host borrowed from the program's intake. The HTTP routes are in the api-1330-host row (#1330). |
| Required native CI (`api-host-native-debug`) | `-L '^api-1573-host$'` | Twitch setup (#1573) uses `SUBATHON_BUILD_API_1573_HOST_TESTS=ON`. Sixty-three selectors cover the state read's names (H11), rows 14–19, 25–27 (row 26 also in H31) and 29 on loopback with a scripted Twitch, a stop while a command runs (H28), the shipped server's wiring (H30) and the start and completion of the link (#1657: H20–H24, H32–H39, and H40 for an attempt that expires while a command runs). H41–H54 cover entering and replacing the StreamElements token (#1652), also in the shipped server. H55–H62 cover commands whose write is refused or whose outcome is unknown (#1694). H63–H75 cover the audit rows of the token (#1688). Use the [console socket run folder](AGENT_WORKFLOW.md) locally. |
| Required native CI (`api-host-native-debug`) | `-L '^api-1330-host$'` | Contribution review (#1330) uses `SUBATHON_BUILD_API_1330_HOST_TESTS=ON`. Rows HR01–HR17 cover the four routes on loopback with real SQLite and a scripted Twitch: list, preview, decision and Resume, repeats and races, sessions and other accounts, every bound of a body, a missing rule host, a lost acknowledgement and every name of a reply. Use the [console socket run folder](AGENT_WORKFLOW.md) locally. |
| Required native CI (`api-host-native-debug`) | `-L '^api-1331-host$'` | Milestone progress (#1331) runs 35 cases with `SUBATHON_BUILD_API_1331_HOST_TESTS=ON` covering the protected GET, current permissions, committed projection and failure handling. Local runs use the [console socket run folder](AGENT_WORKFLOW.md). |
| Required native CI (`api-host-native-debug`) | `-L '^api-009a-3-host-body$'` | API-009a-3 (#1468): 1 row in the restricted test file, the 413 body bound of the timer POST routes; hosted CI only (1468.1). |
| Required native CI (`api-host-native-debug`) | `-L '^api-010-host$'` | API-010 (#560): 35 rows, one process each, built with `SUBATHON_BUILD_API_010_HOST_TESTS`. The reference GET and negotiate POST on the real Host and the shipping Drogon transport: `RouteId::protected_route` commands, the typed snapshot read with the permission checked on the trusted timer binding before any head lookup (R03, R03b), session refusals (R04a/b, P01–P04), readiness and read failures (R05a/b, R06, R07), epoch rotation (R10), outcomes without a reply (R09, R12, B1, B2), the capability off (P05, W10), the per-route in-flight limit with 503 at the 65th request (P06), the GET field checks (C1–C4, W07), and the wire heads, cookie and request bounds and the negotiate POST (W01–W06, W09, P07). Loopback only, synthetic tokens. The GET correlation echo, 404/405, Accept → 406 and the browser cookie 200 rows are cut to #1455. |
| Required native CI (`api-host-native-debug`) | `-L '^api-013-logout-host$'` | API-013 logout (#1463): 33 rows, one process each, built with `SUBATHON_BUILD_API_013_LOGOUT_HOST_TESTS`. `POST /api/v1/logout` as a protected POST command route on the real Host over real SQL and the shipping Drogon transport: 200 `{}` with the session revoked and other sessions and tables unchanged (LC01, LC06), the correlation echo (LC01c, LC03c), 401 for a missing, malformed, duplicate, mixed, revoked, expired or repeated credential (LC02a–g), 403 for Origin or the CSRF marker (LC03a–b), 503 for the browser cookie form (LC04) and a failing write, no reply after an unknown commit outcome (LC05a–b, 1463.2 Q2), the POST representation checks 415/400/406 and the 431 request bound (P03–P08), POST route indices and exact body delivery (P01), and GET-only characterisation (O11, P11). Eight refused-body rows (B01–B08, 400 codes, the fixed 413, body before guard and credential) are in a separate restricted test file. Loopback only, synthetic tokens. |
| `translation-catalog-debug` | `-L '^translation-catalog$'` | 43 generator methods with literal goldens; build also produces/validates real Qt QM |
| `native-websocket-profile-debug` | `-L '^native-websocket-profile$'` | 44 reviewed methods passing locally and in selected Ubuntu CI against the API-012 candidate4 SDK, with a separate unchanged native44 run against the successor: real Linux loopback framing/control/Close, listener isolation, ownership and resource/deadline observations with supplied elapsed time; actual host/TLS/clock/auth/platform gates remain separate |
| `native-websocket-profile-debug` and `bounded-http-foundation-debug` | `-L '^native-websocket-cutoff$'` | #1023 host cutoff seam (boundary corrections §C0–§C9): 25 reviewed methods (E1–E19, C1073-4, C5-try_send, R1023-I1, V1023-I1/I2/I4) driving the real profile over loopback with a fake host gate and a `--wrap=send` shim, in two lanes: the candidate4 native-only SDK, and the bounded SDK build on the stock close path. The probe's listener has no bounded `Producer`, so the deployed bounded close and retirement path is not exercised here (#1120). Gated by the `native-cutoff` consumer and run in both lanes of the existing `native` CI job. Host D behaviour itself remains #1020 |
| `bounded-http-foundation-debug` | `-L '^bounded-http-foundation$'` | 34 reviewed methods passing locally against the bounded successor, with a mandatory real legacy positive, frozen 97-row wire inventory and actual read/retention/stop observations; native44 is separately gated against the same SDK. Ordinary passing CI, no Qt/SQL/host behavior claim. |
| Required native CI (`bounded-http-foundation-debug`) | `-L '^api-013-native$'` | API-013-NATIVE (#1127): 42 rows, one process each, built with `SUBATHON_BUILD_API_013_NATIVE_TESTS`, next to the SESSION-010 AUTH hook suite. Native-side rows of host-auth-continuations HC31, HC33 (raw part), HC35, HC37 and HC40 on the real capture lane with the AUTH hook, the test grammar and a fake reservation port over loopback: 26 characterisation rows, each with a positive control, and 16 new-behaviour rows for the eight AUTH capture credits (C:84) and the supplier's 32/60-byte transport scratch wipe. 40.6 runs in the Qt `api-013` suite; 40.7 is #1436. |
| Required native CI (`bounded-http-foundation-debug`) | `-L '^deployment-001$'` | DEPLOYMENT-001 (#509) runs 11 rows N01–N10 and F04 with `SUBATHON_BUILD_DEPLOYMENT_001_TESTS` and the pinned Caddy input. Unit and argument checks, disposable trees with simulated ownership, access and mounts, and stub processes cover preflight, admission failures and stopped TLS replacement. N09 runs Caddy 2.10.2 and its real gate with synthetic TLS and a loopback HTTP stub. F04 checks the unit, layout and example record against the edge settings. |
| Conditional CI job `deployment-assembled` (`api-host-native-debug`) | `-L '^deployment-001-assembled$'` | Eight rows use `SUBATHON_BUILD_DEPLOYMENT_001_ASSEMBLED_TESTS`. #1514 H1–H4 check the Host record, two simulated sites, build digests, edge pins and runtime drop-in. Standalone discovery needs `SUBATHON_HOST_OUTPUT` pointing to the built server directory. Only the disposable Ubuntu 24.04 hosted runner runs #509 F01–F03 and #1514 F05 with sudo, systemd, isolated loopback and synthetic TLS. F01–F03 cover negotiation, edge loss and restart with synthetic records. F05 compares the installed drop-in and checks negotiation and shutdown with the filled build record. Startup cannot prove numeric assignments, clean-host packaging, production isolation, provider credentials or public TLS. |
| `rate-snapshot-debug` | `-L '^rate-snapshot$'` | 53 preserved cases for owned lossless observations, exact effective-table validation and inverse/cross queries; no provider/cache/valuation integration |
| `core-acceptance-debug` | `-L '^valuation-snapshot-codec$'` | 25 shared RSV1 codec cases for exact bytes, canonical retained evidence, and bounded decoding and encoding. Valuation integration remains #553. |
| `core-acceptance-debug` | `-L '^rule-definition$'` | 26 cases for owned versioned rules, typed actions and predicates, and exact captured monetary comparisons. #208 and #210 own action planning and generated-event enforcement. |
| `core-acceptance-debug` | `-L '^rule-selection$'` | 10 RULES-002 cases for deterministic selection, group tie warnings, ordered exclusions, typed refusals and skip reasons. Editor display and action execution have separate owners. |
| `core-acceptance-debug` | `-L '^rule-actions$'` | 31 RULES-003 cases for captured order, current exact USE and GRANT, concrete sender binding, scoped refusal and trace disclosure, and synthetic owner observations. Authoritative writer, delivery start and generated-event admission remain separate. |
| `core-acceptance-debug` | `-L '^rule-chain$'` | 24 RULES-004 cases for bounded per-root admission, ordered actions and milestone releases, cutoff, and modeled commit and reconciliation. #776 owns production activation and durable recovery. |
| `core-acceptance-debug` | `-L '^rule-simulator$'` | 21 RULES-005 cases using isolated state, explicit clocks and synthetic owner inputs. They exercise exact capture, ranked rules, effects, release, rollback and recovery. The setup UI and live composition remain separate. |
| `core-acceptance-debug` | `-L '^chat-commands$'` | 41 synthetic cases for typed chat commands, complete authorization, cooldown windows and replay. #337 owns live receipt binding and durable intake deduplication. |
| `core-acceptance-debug` | `-L '^scene-document$'` | 162 synthetic SCENE-001 S1 (#433) cases: 62 validator (T1), 80 phase-3, check-order and draft cases over an in-memory repository (T2) and 20 implementation-stage obligation cases. JSON decoding, the exact aggregate boundary (S3) and durable draft storage remain separate. |
| `core-acceptance-debug` | `-L '^scheduled-pause$'` | 35 synthetic scheduler cases covering configured-zone resolution, cutover, entry, retention, clock progression and coverage holds. Platform timezone evidence and authoritative preview and Save have separate gates. |
| `core-acceptance-debug` | `-L '^downtime-recovery$'` | 49 synthetic cases for offline Freeze, Count elapsed, Recovery Review, deadline and schedule cuts, and authorized correction. Durable restart, live clock and scheduler facts, modifier clocks and command integration have separate owners. |
| `core-acceptance-debug` | `-L '^finished-timer$'` | 22 synthetic cases for finished input, separate deadline edits, audited reopen and debt correction, and ordered pending-group choices. Authoritative commit and action delivery remain separate. |
| `core-acceptance-debug` | `-L '^twitch-005$'` | 42 synthetic TWITCH-005 (#341) cases for the pure EventSub session against a fake transport and fake HTTP: welcome, keepalive and welcome deadlines, reconnect handoff, revocation, token end, all-or-nothing creates and backoff, in-memory unrecoverable gap records, the health report, and the Helix create request and reply classifier. The WebSocket transport, intake profile and live Twitch behaviour (#342) are separate. |
| `core-acceptance-debug` | `-L '^streamelements-002$'` | 26 synthetic STREAMELEMENTS-002 (#371) cases for the pure capture of a forwarded completed tip: 17 for the origin-scoped payment key, evidence from the documented status alone, moderation kept apart, source authority and the exact money lexeme, and 9 for settlement admission under the three settlement policies, an unclassifiable status, a refused resolution and an empty reference. The production `HoldOwner` wiring (#1392) and live StreamElements behaviour (#375) are separate. |
| `core-acceptance-debug` | `-L '^streamelements-004$'` | 44 synthetic STREAMELEMENTS-004 (#374) cases for the pure Astro session against a fake port: welcome and subscribe, acknowledgement and binding, refused and retryable responses, handoff with the reconnect token, backoff and Retry-After, our ping and pong deadline, the pong duty, in-memory unrecoverable gap records, the health report, the subscribe frame and the connection URL. Row E32, the refusal of the cut import and catch-up, runs as the QtTest suite `streamelements-004-history` in the CI qt job. The WebSocket port (#1347) and live StreamElements behaviour (#375) are separate. |
| `schema-validation-debug` | `-L '^schema-validation$'` | 3 nodes: repository HTTP and Scene schemas/examples, canonical proof/policy aggregate and real-SDK proof publication integration. Actual HEAD inputs required |

Selecting `reference-rule` with `SUBATHON_ACCEPTANCE_SUITES` builds 11 pure configured-
integer cases and 24 Qt current-authority consumer methods (34 invocations).
Both run under the `reference-rule` label in the existing Qt CI job, with pinned
dependencies and no skips. The configuration source is supplied complete synthetic DATA; the authority
source uses actual SQLite stores. Full configuration loading and concrete ports
are supplied by API-011's reference intake composition.

With that same selection, `SUBATHON_BUILD_REFERENCE_INTAKE_BASELINE=ON` builds
32 intake methods (59 invocations) and 51 concrete-adapter methods (78 invocations).
The original selector name is retained; these run as ordinary passing acceptance
under `reference-intake` in the existing Qt CI job. Real SQLite, independent UTC/
elapsed sampling and controlled synthetic inputs cover the component composition;
the production clock/entropy cases do not establish a running host or recovery.

Source/resource review remains necessary for allocation bounds, owned capabilities,
secret handling, process cleanup and SQL projection/ownership; output assertions alone
do not measure those properties. Security wrappers retain nonvacuous positive observations,
zero-work guards and required source/clock/login-gate ordering. Private exact-positive
native totals may be simplified only through separately approved cleanup; erasure,
locking, lifetime and fault observations remain. Standard GoogleTest skip recognition
is runner metadata; actual acceptance still requires zero skipped cases. Schema checks validate real OpenAPI/JSON-schema
packages and examples, without establishing authorization or runtime transport safety.

Original intended-red evidence remains historical and is not replayed after a suite
becomes passing acceptance. Rate snapshots now run all 53 preserved methods under
`rate-snapshot;acceptance;core`, with numeric regressions and infrastructure in the
same preset. Selected CI executes these ordinary bodies with pinned Boost 1.83.
Never use `WILL_FAIL`, blanket continue-on-error, disabled/skipped bodies or a failed
build as a substitute for acceptance. A documented baseline revision requires a
separate reviewer.

## Repository-schema validation

The [current contract](contracts/schema-validation-tool-v1.md) requires, for each
registered HTTP package, the actual OpenAPI 3.1.1 document, every component target
with independent valid/invalid cases and every manifest-bound positive example
(reference: 17 targets, 23 examples; api.v1: 100 targets, 83 examples), six Draft 2020-12 Scene and
common resources with 159 independent structural cases, and canonical proof/policy schemas. The `schema-validation-debug` Python suite runs real selected standards validators;
its local passing checks do not replace selected-host CI or source review. The retired generic API/process harness remains historical
evidence. No runtime authority, raw ingress or provider/platform support follows
from schema shape, and schema shape does not replace runtime proof invariants.

## Reviewed baselines still awaiting implementation

`api-host-debug` and `api-host-native-debug` select authored host lifecycle baselines;
their current review/execution status is recorded in canonical proof and GitHub. Both need the complete
physical account/session SQLite closure and the corrected native WebSocket SDK;
the native profile also selects the Qt host cases. These bodies remain enabled with
`intentional-red` and ordinary failure semantics. The `api-host-baseline-build` job
compiles and inspects registrations, then runs infrastructure; it supplies no host
behavior or new-consumer native proof. Repository-required checks are determined by
the live branch rules, not by a workflow's existence.

The host Qt cases are the exception to one-process-per-suite registration: the
native profile installs once per process. Each literal `method[:row]` from
`tests/qt/api_host_cases.cmake` runs in its own process with Qt's normal init/cleanup
and assertions. Compare that complete inventory with Qt data-tag discovery
before running bodies. API-027 adds 70 lease selectors to the 87 existing cases:
six serial controls and 32 isolated trials in each of the two concurrent rows.
The host baseline CI job checks registration. The local runtime evidence recorded
for the lease selectors on the issue predates
[ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md) and keeps its recorded meaning. Other Qt suites retain their
existing registration.

The `bounded-http-foundation-debug` test preset filters its own label; the native
profile is a compiled dependency, with separate consumer-admission/regression gates.
Its admission receipt defaults to `bounded-http-admission.json` under the binary
directory and may be overridden with `SUBATHON_BOUNDED_HTTP_ADMISSION`. Configuration
can precede the technical receipt contents; a missing runtime receipt is a setup
failure, never intended red. The receipt is a technical input that the SDK gate
writes for the fixture. It is not the local approval procedure retired by
[ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md), and the `native` CI
job's SDK gate is unchanged. The reviewed fixture remains frozen. Every new consumer
must pass passive ELF/ABI closure before load, controlled identity, loaded-map checks
and unchanged seals. The successor recipe's `--consumer foundation` gate writes a
development receipt for this runner. Its frozen `review_receipt` key links the
[coordinator ruling](https://github.com/Kernol12/subathon-bot-ai/issues/616#issuecomment-6908247970),
not a review admitting that binary. Local gated runs are development evidence;
acceptance requires gated CI on the reviewed head. The tier-A cycle reviews the
recipe, gate, artifact and producer together. The preset name conveys no approval
or capability. All 34 foundation methods and 44 unchanged native methods pass
locally against one prepared successor. Both run as ordinary passing suites in the
existing `native` job, behind separate gates. The preserved candidate4 NI target
remains a historical compile/link baseline; it supplies no successor behavior.
Revision R4 comprises corrections 1–19; corrections 1–18 were reviewed in
[PR #664](https://github.com/Kernol12/subathon-bot-ai/pull/664), which records the
frozen baseline and passing selected Linux CI for foundation34 and both native44
SDK lanes. No first-party public declaration or frozen test/oracle was changed;
these results establish no release, platform or security verification.
Correction 19 (API-024) adds first-party declarations and insertion-only probe
actions keyed on an `api024` argument; every frozen selector is unchanged. Its
suite `api-024.listener` is opt-in under `SUBATHON_BUILD_API_024_STAGE1` and not run
in CI. Under [ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md) it
joins a CI job for credited runs. Its
frozen `intentional-red` label predates the implementation.

## Running relevant checks

Use the selected preset for the changed component and its dependent regression scope:

```sh
cmake --preset exact-numeric-debug
cmake --build --preset exact-numeric-debug
ctest --preset exact-numeric-debug -L '^exact-numeric$' --no-tests=error
```

Change the preset/selection using the tables above. Inspect discovery with
`ctest --preset <preset> --show-only=json-v1` when registration changes. Run the full
preset when affected composition warrants it, accounting for any explicit red baseline.
CI retains native discovery, dependency configuration and ordinary stable acceptance. Environment-only fixture/library programs were removed under the separately
reviewed cleanup. Schema checks retain isolated dependency admission and actual
artifact/example validation under their separately reviewed contract.

All native/translation acceptance presets use one Boolean,
`SUBATHON_BUILD_ACCEPTANCE_TESTS`, and an explicit `SUBATHON_ACCEPTANCE_SUITES`
semicolon list. Selector names match the preset without `-debug`, except
`acceptance-debug` selects `time-credit`. Named presets retain their existing suite
and SDK closure: SQLite presets include earlier compiled migration stages, including
the initial-capture prefix for account/session storage; milestone,
permissions and rate include numeric checks; editorial includes debt and lifecycle.
Bare acceptance ON defaults to credit. An explicit empty/unknown selection fails;
`all` explicitly includes every native/translation suite, all required SDKs and the
host lifecycle intentional-red baselines and the ordinary passing bounded HTTP
foundation suite.
Rate snapshots are ordinary passing
acceptance. The corrected native WebSocket
profile itself remains ordinary passing acceptance. Schema validation and configure-only Qt probing remain separate
controls. The account preset includes the complete compiled SQLite migration prefix:

```sh
cmake --preset sqlite-account-sessions-debug
cmake --build --preset sqlite-account-sessions-debug
ctest --preset sqlite-account-sessions-debug --no-tests=error
```

Retired per-feature cache switches are refused when enabled; migrate an existing
build directory with `cmake --fresh --preset <name>`. Disabled retired entries are
removed during configuration. Keep personal SDK paths in user presets as before.

`subathon_add_qt_suite` in `cmake/AcceptanceRegistration.cmake` registers one
`${name}.suite` CTest node per existing executable. Qt's unfiltered `qExec` runs every
slot/data row and its normal lifecycle; add Qt suites through this helper instead
of maintaining slot lists. Test-only fixture paths are shared through its interface
target. GoogleTest retains built-in per-case discovery and process isolation,
including sodium initialization/fault cases; `subathon_discover_gtests` applies
complete labels to that discovered list. Credit, exact-numeric and permission
regressions compile as auxiliary sources of their owning acceptance targets. Their
semantic owner labels cover every case; the former GTest regression/draft tags are
retired. Each case still runs in its own process, including the permissions allocator
fault scope. The separate Qt writer-ownership runner keeps its existing boundary and
labels. Translation uses ordinary unittest
discovery for its whole module, retaining the real Qt verifier environment. Counts
above describe methods/scenarios rather than CTest nodes. Source assertions and
fixtures remain the acceptance baseline.

Shared SQLite test support lives in `tests/qt/support/sqlite_test_support.hpp`.
Use ordinary `QVERIFY`/`QCOMPARE` in test slots. Inside writer callbacks, use the
throwing `require` helper so a failed assertion unwinds instead of returning from
only a helper and allowing a later commit. It includes the assertion's source
location. The common completion helper waits on a condition and returns the actual
writer result; suites retain their own typed error assertions and timeouts.

The 13 existing SQL warning policies are installed in each suite's `init()` as
well as setup. Qt clears warning patterns after each test function, so installing
them only in `initTestCase` does not guard later slots. Keep expected warnings
explicit and investigate unexpected output; do not add blanket suppression.

Use C++20/CMake/Ninja and the existing selected dependencies: GoogleTest, Boost >=1.83
for numeric-dependent lanes, Qt >=6.12 with its real QSQLITE plugin for SQL/Qt lanes,
and the selected libsodium SDK for password/session lanes. Keep personal prefixes in
untracked `CMakeUserPresets.json`; do not substitute older Qt to obtain a green result.
Local and review builds use reduced debug information: configure with
`-DCMAKE_C_FLAGS_DEBUG=-g1 -DCMAKE_CXX_FLAGS_DEBUG=-g1`, or inherit the
`local-small-debug` example in `CMakeUserPresets.json.example`. A measured
`sqlite-reference-capture-debug` build shrank from 5.71 to 3.30 GiB with identical test
results. CI keeps the shared presets' default `-g`; this applies to local and review builds only.
Repository-schema checks use their isolated, hash-pinned developer environment;
follow [their setup](schema-validation.md), not global installs. The current contract
replaces the generic package/native-owner surface with actual schema/example checks.
Independent test/oracle review precedes execution, and the dependency-only metadata
bootstrap precedes candidate imports. No native artifact/kernel admission is required.
Translation acceptance requires the selected Qt tools as well as Python.

Independent fixture reproduction currently supports `reference_capture`,
`account_sessions`, `bundle`, `holds`, `original_claims` and `application_service`,
with fixed script-relative
seed inputs and explicit literal recipes. Check committed bytes without writing:

```sh
python3 tools/generate_fixtures.py --check
```

Use `--output-dir <directory>` to generate selected files elsewhere; `--fixture <name>`
restricts selection. No mode writes in place by default. The [fixture contract](contracts/fixture-generation-v1.md)
defines raw seed pins, byte-exact checks and independent inputs. Reproducing a proposed
account fixture adds no account-storage capability. Claim selectors use six reviewed
names and explicit corruption-priority roles; all earlier typed values remain frozen.
Service output uses the common JSON layout while preserving its entire frozen typed
content. The existing SQL workflow runs the all-six `--check` immediately after checkout,
before dependency preparation or native use. [Fixture documentation](../tests/fixtures/README.md)
records source/output coverage, provenance, modes and selector roles.

Infrastructure checks remain distinct from component acceptance:

```sh
python3 tools/proofs.py validate
python3 tools/check_project.py
python3 -m unittest discover -s tests/tooling -v
cmake --preset scaffold-debug
cmake --build --preset scaffold-debug
ctest --preset scaffold-debug
```

`scaffold-debug` checks infrastructure only. `qt-probe-debug` configures Qt dependency
discovery and scaffold checks only; `sqlite-writer-debug` checks actual Qt behavior. Follow [CI guidance](CI.md), inspect actual latest-head check results
and repository merge rules, and retain separate independent review before merging.

## Test design and remaining coverage

Follow the task sequence and review tiers in [the agent workflow](AGENT_WORKFLOW.md).
Derive expected values independently from the specification.

Keep a tests stage within 800 lines of tests and fixtures unless the issue names a
larger number and the reason. Write one test per row of the examples table and per
named edge case, reuse shared helpers and generate large fixtures in code
([ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md)). For case tables,
limits taken from a draft and their review, follow "Case tables" in
[the agent workflow](AGENT_WORKFLOW.md), and for review findings that become
obligations of the implementation stage, "End of a tests stage" there.

Prefer small named behavior scenarios, synthetic/redacted fixtures, fake adapters and
controllable clocks. Keep one primary home for shared mechanics. Avoid duplicate writer
plumbing and private SQL/layout/message pins unless they protect an explicit persisted
or public contract. Preserve specified accounting, rollback, idempotency, security and
recovery assertions; remove/revise a baseline only under the scoped cleanup decision
and separate review, recording the precise revised baseline in its PR.

Keep each shipped migration's canonical framing/digest freeze in its owning suite.
Every later factory still compares its complete prefix against independent frozen
versions, IDs, ordered SQL and projected schema; a later digest does not freeze
earlier SQL. Exact public formats, fixed security error messages, required service
ordering and published byte-budget formulas remain contract assertions.

Required gaps include crash/reopen and populated-database upgrades, corruption/disk-full
handling, authorization expiry/current permissions, committed-reader visibility,
end-to-end effects, exact conservation/refunds, arrival-time rules/modifiers and bounded
automation. Real current authority/clock/policy producers, full timer/recovery/action
orchestration, API/client workflows and packaging remain separate acceptance work.

All seven integrations and three exchange-rate providers remain required. Unknown
provider behavior stays unresolved. English/German, Light/Dark/System, separate native
and browser renderers, the desktop editor, and Linux/Windows/OBS output remain in scope.
Live provider, supported hardware/platform, browser/compositor, deployment/restore,
security and performance evidence must be recorded separately; component CI proves
none of those by itself. Ordinary tests must not trigger live chat/payment effects.
