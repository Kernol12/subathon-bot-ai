# Identity enrollment — contract v1, revision 1

ACCESS-001 (#245, narrowed under #1303: console setup code, username directory, initial
recovery codes; invitations cut, S2); identity `subathon.identity-enrollment.v1`.
Authority: specification v0.45 §10 (agreed initial-owner setup), AUTH-08; advisor decision
245.1 (#245 comment 7751737973). Source base main `9dd36ae8e3019212e225bb2203b2cd5acc228c4c`.
Approved by advisor 245.2 (#245). Revision 1 fills §5 under owner decision DM (#245 comment
7759882757), advisor 245.5.

## 1. Imports and ownership

Imports, unchanged: [guarded enrollment](guarded-enrollment-recovery-v1.md) (GE) with its §2
ports and the M1/M4 rows of its allowlist; the directory paragraph of
[local-login authority](local-login-authority-v1.md) (LLA); the
[account store](sqlite-account-sessions-v1.md); the [password API](password-hashing-api-v1.md);
the permission graph's `bootstrap` and `load`. This contract supplies the consumer policies that
GE G2 and LLA leave to ACCESS-001. GE's interim G3/G4 sentence is edited in place (C245-1).

| Row | Owner and scope |
| --- | --- |
| N1 | #245 owns: this contract; the code formats (§4) in `core`; the M4 and M1 dispatchers and their pipelines (§6, §7); the console adapter and its CLI client mode (§8); the abstract secret output port of M1 (Q3); the shared fact header (§3, N5). |
| N2 | #1387 (ACCESS-001a) owns the physical form of §2: DDL, the schema version number and its migration, and the SQL producers of `DirectoryPort`, P7–P9, P11–P15 for `issue_setup` and `initial_owner`, with their producer-level rows (replacement invalidates, single use, bootstrap closure, owner exists) on real SQL. |
| N3 | #974 owns M1's HTTP body and owner-exists answer; #1280 registers M1's route and decoder and binds the real secret output port (Q3); #1306 composes the program: it constructs `AuthHost` with these ports, starts the console listener and exposes the CLI mode. #253 owns M3 and M7–M9. |
| N4 | R606-4 (#245 comment 7681222403) is not triggered here: this task wires no AUTH route (245.1 Q7). |
| N5 | The `detail` fields of the GE §2 port shapes carry the facts of §3. Their byte encoding is one shared server header (`identity_enrollment_facts.hpp`, written by #245) that the dispatchers and #1387's producers both use; that header is the executable form of §3. |

## 2. Logical relations (no DDL)

All relations are installation-scoped. References are opaque bytes; UTC values are integer
milliseconds. Exact columns, keys, CHECKs and the version number are #1387's migration.

| Row | Relation | Logical content |
| --- | --- | --- |
| T1 | Username directory | Installation, username key, normalization version, account, binding, revision. One key names one account, one account has at most one key. Keys are U2's folded bytes, normalization version 1 (§5). This contract defines no rename or rebinding transition: P7 inserts on proven absence only (M1). |
| T2 | Enrollment control | One record per installation: revision, bootstrap state (open or closed) and at most one current setup code {digest, issued UTC, expiry UTC}. Replacement overwrites the current code; consumption removes it and closes bootstrap in the same transition. A closed record holds no code. |
| T3 | Recovery set | Installation, account, generation, revision. M1 writes generation 1 only against absence. |
| T4 | Recovery code | Installation, selector (unique per installation), account, generation, verifier, status (live or used; only ACCESS-005 writes used). |
| T5 | Security audit | Installation, ordinal, category, operation reference, actor, target, subject, UTC. Categories here: `setup_code_issued`, `initial_owner_enrolled`. No code, password, verifier or digest field. |

## 3. Owner-exists rule and port facts

| Row | Rule |
| --- | --- |
| O1 | P8's producer derives the owner fact in one transaction from two reads: the permission head (`load()`) and T2. **No owner** ⇔ `load()` answers `missing` (proven absence) AND T2 is absent or open. **Owner exists** ⇔ the head is present OR T2 is closed. Any read failure is returned typed; it never means "no owner" (245.1 Q9). The rule lives in #1387's producer; consumers read only P8's answer. |
| O2 | An owner made outside M1 (head present, T2 open) is an existing owner: M4 refuses (ER05a) and M1 refuses (ER03). |
| O3 | P8 `EnrollmentControl` facts: owner exists (yes/no), bootstrap state, T2 revision and the current code {digest, issued, expiry} or none. |
| O4 | P9 `ControlTransition`: `issue` {digest, issued, expiry} against the exact P8 image (replaces any current code); or `consume_and_close` {digest} against the exact P8 image. No other transition is named. |
| O5 | P11 `InitialAccess`: protected owner = the reserved account, through `bootstrap(owner, empty use, empty grant)`; `expected` is P10's absence witness. P13 `RecoveryTransition`: the initial set {generation 1, eight (selector, verifier)} against T3 absence. P14 `AuditEvent`: one T5 row per committed M4 or M1 original. |

## 4. Code formats (245.1 Q6)

Alphabet A = Crockford base32 `0123456789ABCDEFGHJKMNPQRSTVWXYZ`. Input is folded to ASCII
upper case and is otherwise exact: no separators, no other symbol mapping.

| Row | Rule |
| --- | --- |
| V1 | Setup code: 26 symbols of A (130 bits). Each symbol is the low 5 bits of one byte of `randombytes_buf` (26 bytes; 256 is a multiple of 32, so each symbol is uniform). Generated once, no redraw (GE L6). |
| V2 | Setup digest: unkeyed BLAKE2b-256 (`crypto_generichash`) over the 26 folded ASCII bytes. It is the only stored form. Zero Argon2 calls (GE L5, S6). |
| V3 | Recovery code: 26 symbols of A, the first 6 the selector (30 bits) and the last 20 the secret (100 bits); generated as V1. Stored: the selector and the Argon2id verifier of all 26 folded bytes from `create_password_hash` (at most 127 bytes, GE L0). |
| V4 | One set has exactly 8 codes: 8 creates (GE L0, L1). A selector that collides fails the whole batch at P13; there is no redraw (GE L6, L9). |
| V5 | An input whose length is not 26 or that holds a symbol outside A after folding is refused before any digest, comparison or native call (GE S2, S10). |

## 5. Username and password rules (owner decision DM)

Owner decision DM = A (#245 comment 7759882757). The rules are pure functions in `core`; no
other username or password rule exists.

| Row | Rule |
| --- | --- |
| U1 | Username: 3–32 bytes. After U2's folding every byte is one of `a`–`z`, `0`–`9`, `.`, `_` or `-`, and the first byte is one of `a`–`z` or `0`–`9`. Any other byte, every non-ASCII byte included, refuses the whole input; nothing is trimmed, dropped or mapped. Every allowed byte is ASCII, so characters and bytes count the same. |
| U2 | Folding, normalization version 1: only the ASCII bytes `A`–`Z` fold, each to its `a`–`z` byte. No other byte folds and there is no Unicode normalization, so the length is the same before and after folding. The T1 key is the folded bytes and is the only stored and compared form. Inputs that fold equal name one account ("Streamer" and "streamer"): the folded key is the identity key wherever a username is resolved (M1 here; login under its owning task). |
| U3 | Password: at least 8 characters and at most 1024 bytes, both counted on the value exactly as received. A character is a byte outside 0x80–0xBF (not a UTF-8 continuation byte): `é` is 1 character in 2 bytes, `e` + U+0301 is 2 characters in 3 bytes, and a malformed sequence counts whatever lead bytes it has. No normalization, trimming or encoding validation and no other rule; the bytes reach `create_password_hash` unchanged. 1024 bytes is also GE L0's cap; the host refuses a longer password before the seam (GE ER15). |
| U4 | Empty or absent input: an empty or absent username has 0 bytes and U1 refuses it; an empty or absent password has 0 bytes and U3 refuses it. Nothing supplies a default. |
| U5 | Seams. The password reaches U3 only through M1's `EnrollmentPolicy` seam (E1), after the committed matching completion of `select_enrollment` and before E2's `reserve`. Its production binding applies U3 and no longer answers `unavailable`; the `testing` binding still checks nothing, and no row that uses it covers U1–U3. The username never reaches the consumer (GE P6, G9): #1387's P6 (`DirectoryPort`) and P7 producers apply U1 and U2 to the privately bound selection before any lookup, read and write the folded key only, and answer a U1 refusal with a read failure, never `missing`. |
| U6 | Refusal: at M1 a U1 or U3 refusal is E1's existing refusal: zero native calls, zero candidates, no E5 reservation and no change. |

## 6. M4 console issuance (`issue_setup`)

| Row | Rule |
| --- | --- |
| I1 | `select_issue` reads P8 only (no P1, P2, P6 or P10). Owner exists: console refusal `owner exists`, no candidate, no mutation (O2). A read failure ends the original `unavailable`. |
| I2 | After the selection's normal committed matching completion, the dispatcher generates one code (V1) into the guarded output arena (GE §5) and its digest (V2). The final stage's payload carries the digest and the expected T2 revision only. |
| I3 | `commit_issue` rereads P8; owner exists refuses as I1. Otherwise P9 `issue` with issued = the stage UTC and expiry = issued + 900000 (checked, GE D5), and P14 `setup_code_issued`. Zero password primitives (GE L5); the permit is held (GE W2). |
| I4 | After the final stage's normal committed matching completion, the code and its expiry are written once to the invocation's sink through C6; the arena is wiped. Rollback or unknown outcome: nothing is written, the arena is wiped (GE T2, T5). |
| I5 | Commit, then the sink is lost or the client disconnects before the write: the commit stands and the new code has replaced the old one. The output is wiped and never re-emitted; a fresh issuance replaces the code again (GE T4). |

## 7. M1 initial-owner domain (`initial_owner`)

| Row | Rule |
| --- | --- |
| E1 | `select_enrollment` reads a, c, d, e, p, r (GE M1). Before any candidate or native call it refuses when: owner exists; T2 has no current code; the digest of the job's code (V2, computed once, GE S6) differs; `now >= expiry` with the stage UTC (GE F3); the policy seam refuses (§5); P6 finds the key; P2 finds a credential (GE ER37); a recovery set exists. Each refusal has zero native calls and zero candidates. |
| E2 | Then the pipeline reserves the secret output port (E5) before any candidate (GE L7); `unavailable` ends the original with zero native calls. |
| E3 | Worker: 1 password create, 8 codes (V3) into the arena, 8 creates = 9 (GE L1). Any failure ends the pipeline and wipes all candidates (GE L9); nothing commits. |
| E4 | `commit_enrollment` rereads everything, compares the same digest (GE S8) and expiry with its own stage UTC, and stages I, C, D (insert on absence), E `consume_and_close`, P (O5), R (O5) and L `initial_owner_enrolled`. Any CAS loss rolls back every staged change (GE F4). No session is minted (GE ER01). |
| E5 | Secret output port (Q3): abstract; `reserve` before candidates, `deliver` the 8 codes once after a normal commit, then release; the arena is wiped after delivery or on any end. Its production binding answers `unavailable` at `reserve`; #1280 binds the real one. Only a `testing` binding delivers; rows using it are "simulated", as is M1 admission (GE G2). The nonsecret result goes through `finish_auth` (GE T3). |

## 8. Console adapter and CLI client (245.1 Q4)

| Row | Rule |
| --- | --- |
| C1 | Listener: a `QLocalServer` at a path given by composition (#1306); the socket and its folder are accessible to the server's user only. |
| C2 | Entitlement (GE G3): the peer's `SO_PEERCRED` uid must equal the server's effective uid; otherwise the connection is answered `unavailable` and closed before any invocation, scope or original exists. |
| C3 | Request: one line, at most 64 bytes, exactly `issue-setup-code`. Anything else, an extra field, a password or a `trusted` flag included, is answered `unavailable` with no scope (GE G4, ER26). One request per connection. |
| C4 | Invocation record and sink lease (GE G4): one per accepted request; at most one live at a time, a second connection is answered `busy`. It stays live until the reply is written, the peer disconnects, or the host stops; its end cancels the original. The sink holds one bounded 64-byte guarded buffer, wiped after the write. Deadlines are GE D2. |
| C5 | Scope source: the host gains one additive factory of `ConsoleIssuerScope`, reachable only by this adapter, bound to its invocation record. The simulated `testing` adapter is unchanged (GE G3). |
| C6 | Console completion: the host's guarded completion gains `finish_console`, for console originals only: a code at the final comparing stage, or the refusal `owner exists` at any comparing stage. It ends the original finished, writes once into the invocation's sink and makes no transport handoff. On a network original it answers `unavailable`. `finish_auth` on a console original still ends it `unavailable` and publishes nothing (GE T3; the existing E26 row is unchanged). |
| C7 | Output: `setup code: <26 symbols>` and `expires: <ISO-8601 UTC>`, or one refusal line: `owner exists`, `busy` or `unavailable`. Nothing else, nothing logged. |
| C8 | CLI client mode: connects, sends C3's line, prints the reply once, exits 0 on a code and nonzero otherwise. It reads no password, does no crypto and writes no file (GE G4). |

## 9. Examples

Expected values come from the specification and GE, not from code. "Fake" = GE §2 producers
simulated in tests; the adapter, formats and dispatchers are real.

| ID | Setup / input | Expected |
| --- | --- | --- |
| F01 | Setup code input in lower case | Folded and accepted; digest equals BLAKE2b-256 of the upper-case bytes. |
| F02 | 25 or 27 symbols; one of `I L O U - space` | Refused before any digest (V5). |
| F03 | Recovery code input | Selector = first 6 symbols, secret = last 20. |
| C01 | No owner, no code; console issues at UTC 1000 (fake producers) | One code printed once; P9 `issue` {BLAKE2b(code), 1000, 901000}; one P14 `setup_code_issued`; no P1/P2/P6/P10 call; zero password primitives. |
| C02 (ER05a) | Owner exists (head present, T2 open) | `owner exists`; no candidate, no P9/P14 call. |
| C03 | Current code c1 (expiry 901000); console issues at UTC 5000 | c2 printed; P9 `issue` {digest(c2), 5000, 905000} against the image holding c1. |
| C04 | Peer uid differs from the server's | `unavailable`; no invocation, scope or original. |
| C05 | Request with an extra field, a password or `trusted=true` | `unavailable`; no scope. |
| C06 | Final stage commits; client disconnects before the write | The commit stands and the new code has replaced the old one; nothing is written; arena wiped; no re-emission. |
| C07 | Permit held by a login or redemption | `busy`; no P8/P9 call. |
| C08 | Two issuances | Each code is 26 symbols of A; the two differ. |
| C09 | Final stage rolls back (injected CAS loss), or outcome unknown | Nothing printed; arena wiped; no second P9. |
| C10 | Adapter present; `finish_auth` called on its console original | Nothing published; sink empty; no transport handoff. |
| C11 | Second connection while one invocation is live | `busy`; the first is unaffected. |
| C12 | CLI client against a live listener | Prints the two lines; exit 0. Against a refusal: one line; nonzero. |
| E01 | No owner; c1 expiry 900000; now 899999; valid input (testing policy) | One commit with I, C, D, E, P, R, L; exactly 9 password primitives; 8 codes delivered once to the testing port; no session. Simulated. |
| E02 | As E01 at now 900000 | Expired: zero native calls, no change. |
| E03 | Code whose digest differs | Refused before native; zero candidates. |
| E04 | c1 replaced by c2, then c1 presented | Refused before native (Q8). |
| E05 | Owner exists | Refused; no second owner. |
| E06 | Replay of c1 after E01 (T2 closed) | Refused. |
| E07a | Username length (U1, U4): `ab`; `abc`; 32 × `a`; 33 × `a`; empty | Refused; accepted, key `abc`; accepted, key unchanged; refused; refused. Real (pure rule). |
| E07b | First byte (U1): `.abc`, `_abc`, `-abc`; `1abc`, `a.b_c-d`, `abc-` | The first three refused; the last three accepted, each key equal to its input. Real. |
| E07c | A byte outside U1: `ab c`, `ab@c`, `abc/`, `abc` + LF, `stréamer` (UTF-8 `é`), `Äbc` | Each refused as a whole; nothing trimmed or mapped (`Ä` does not fold). Real. |
| E08 | Key bound at the final P7 CAS (injected) | Everything staged rolls back; no account adopted. |
| E09 | Native failure on recovery code 4 | No commit; all candidates wiped; c1 still current. |
| E10 | After E01 | No raw code in any port call; each verifier ≤ 127 bytes; 8 selectors distinct. |
| E11a | Password bytes (U3, U4): 7 × `a`; 8 × `a`; 1024 × `a`; 1025 × `a`; empty | Refused; accepted; accepted; refused; refused. Real (pure rule). |
| E11b | Multi-byte (U3), characters/bytes: 7 × `é` (7/14); 8 × `é` (8/16); 4 × `é` (4/8); 512 × `é` (512/1024); 512 × `é` + `a` (513/1025); 4 × (`e` + U+0301) (8/12); 2 × (`e` + U+0301) + `ab` (6/8); 8 bytes 0x80 (0/8) | Refused; accepted; refused; accepted; refused; accepted; refused; refused. Real. |
| E11c | As E01 with the production `EnrollmentPolicy` binding: password 7 bytes; separately 8 bytes; separately 1025 bytes | 7: refused (U6): zero native calls and candidates, E5 not reserved, no I, C, D, E, P, R or L write. 8: as E01. 1025: refused by the host before the seam (GE L0, ER15), zero native calls, no change. Simulated. |
| E12 | After E01, console issues | `owner exists`. |
| E13 | Secret output port in its production binding | Refused at E2; zero native calls, no change. |
| D02 | Folding (U2): `Streamer`, `STREAMER`, `streamer`; `ABC`; 32 × `A`; `A.B_C-D` | The first three give the one key `streamer`; `abc`; 32 × `a` (length unchanged); `a.b_c-d`. Real. |

**Moved to #1387:** directory resolution rows (old D01, D03, D04), the producer-level rows of
N2 and U5's username rows on real P6/P7: P6 answers a read failure for a selection U1
refuses, and M1 refuses (U6); `Streamer` against an existing key `streamer` is found, and M1
refuses (E1).

## 10. Remaining gates

| Row | Rule |
| --- | --- |
| X1 | M1 network admission stays `unavailable` in production until #1280 (GE G2); with E5's production binding, production M1 does no native work. |
| X2 | Invitations, Twitch-only registration and ownership transfer stay in release scope (GE Z3). |
