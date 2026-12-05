# Provider credential removal storage — corrections 03 to 11 (fixture v26 identity, authority tag 04, refusal categories, slot-domain classes and session mapping, graph failures, check order, step 6 per operation, canonical replay, composition invariant)

SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A. This file holds correction 03 to
the v26 re-pin, correction 04 to the [SQL contract](credential-removal-sql-v1.md) and corrections 05 to 11, the refusal
categories and check order of the [logical contract](credential-removal-logic-v1.md): 05 (refusal categories),
06 (slot-domain classes and session mapping), 07 (graph failures, in-domain wording, projection limits), 08 (check
order, evaluator mapping and key-failure position), 09 (step 6 per operation, step-1 action checks, unresolved
and broken intents), 10 (full canonical replay, undecodable-row order, step-7 continuation, suspended scope) and 11
(composition invariant after an uncertain outcome, with 10.4 corrected). The merged packet at `4f7f3485` ([credential-removal-repin-v26.md](credential-removal-repin-v26.md),
its [fixes file](credential-removal-repin-v26-fixes.md) and [rule-chain-state-v1-corrections.md](rule-chain-state-v1-corrections.md)
[65]) stays byte-stable; this sibling changes the readings below. Advisor decision
[730.17 (1 Dec)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7306820964), option (a), following
the RULES-007 precedent 776.84/776.87 (K19 in [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md)).

**Why.** #730's tests stage isolates the head-26 rows on a named fixture list (730.16, K18/K20). A
fixture build refuses every non-`fixture-` ID (`check_successor_literals`,
`server/src/sqlite_successor_entries.cpp:202–205`; K14, E36), so the fixture v26 entry carries a
`fixture-` ID and its own step digest. Under D6 as merged, `verified_v26` would never hold on that list,
and the rows that need the witness could not pass after the implementation either.

## Correction 03

- **03.1 — D6.** Old (credential-removal-repin-v26.md D6, last two sentences):

  > It is false at 24 and 25 and for any other identity at 26. The names are a routine choice.

  New:

  > It holds when the verified head's list entry carries the ID and step digest of
  > `credential_removal_v26_identity` or of `credential_removal_fixture_v26_identity`, and it is
  > false at 24 and 25 and for any other identity at 26. Fixture identities are refused in
  > production builds (`check_successor_literals`, K14/E36). The names are a routine choice.

  The implementation declares both identities in `sqlite_successor_catalog.hpp`, the fixture one
  beside `rules007_fixture_vn_identity`, and defines `verified_v26` as
  `verified_entry(head, credential_removal_v26_identity) || verified_entry(head, credential_removal_fixture_v26_identity)`,
  as `verified_rules007` does at `server/src/sqlite_writer.cpp:1490–1493`. The fixture identity is
  `{26, "fixture-provider-credential-removal-v1", <digest>}`. Its digest is a literal in production code
  that only checks the seal the #730 fixture list derives in code from v26's statements (776.87); a
  tests-stage drift row keeps the two equal.

- **03.2 — [65] witness wording.** Old ([65], "Fixture builds."):

  > In a rules_007 fixture build the list ends at fixture vN (v25), and `verified_v26` never holds.
  > Step 1 therefore behaves exactly as today there, and no rules_007 row changes.

  New:

  > In a rules_007 fixture build the list ends at fixture vN (v25), and `verified_v26` never holds.
  > Step 1 therefore behaves exactly as today there, and no rules_007 row changes. In a #730 fixture
  > build, `verified_v26` holds at fixture v26 through `credential_removal_fixture_v26_identity`
  > (correction 03.1). Fixture identities are refused in production builds (`check_successor_literals`,
  > K14/E36).

  The exact set `verified_rules007 || verified_v26` and the last-entry condition of §6 step 1 are
  unchanged.

Unchanged: every other D-, F- and [65] sentence, the DDL, the production v26 identity and values
(D3–D5) and the logical contract.

## Correction 04 (authority tag 04)

[#1083](https://github.com/Kernol12/subathon-bot-ai/issues/1083), advisor ruling 1083.1 (Q1083-1: A), from
[730.37](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7326938358) item 3. Basis: the
authority reference has three kinds, grant, role or override identity (logic l.82–83), and a received
delegated grant participates normally (logic l.24). No stored permission fact marks a grant as delegated
([sqlite-permission-graph-v1.md](sqlite-permission-graph-v1.md) §6).

- **04.1 — authority tag.** Old ([credential-removal-sql-v1.md](credential-removal-sql-v1.md) l.38–40):

  > The authority BLOB has one tag byte (01 grant, 02 role, 03 individual override, 04 delegated
  > grant) followed by a 1–4096 byte ref.

  New:

  > The authority BLOB has one tag byte (01 grant, 02 role, 03 individual override) followed by a
  > 1–4096 byte ref. Tag 04 is reserved and never written: no stored permission fact marks a grant
  > as delegated, and a received delegated grant is referenced like any other grant, under tag 01,
  > 02 or 03 (logic l.24, l.82–83; sqlite-permission-graph-v1 §6). A retained audit row carrying
  > tag 04 is inconsistent retained data and fails closed (SQL contract, "Unknown retained tag or
  > inconsistent relation fails closed").

- **04.2 — pointer.** Old ([credential-removal-sql-v1.md](credential-removal-sql-v1.md) l.40):

  > grant) followed by a 1–4096 byte ref. Accepted UTC is signed 64-bit.

  New (the l.38–40 sentence stays as it is; only the pointer is appended to l.40):

  > grant) followed by a 1–4096 byte ref. Accepted UTC is signed 64-bit. Correction 04 in
  > [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md)
  > reserves tag 04: it is never written.

Unchanged: the DDL, its CHECK `substr(authority_ref,1,1) IN (X'01',X'02',X'03',X'04')`, its SHA-256
`1a814bb89e044696d0264bc14a1be771a0eea340cbb9dd237f19ab9dedd46781` and v26. No v26 store exists, so no
retained tag-04 row can exist.

## Correction 05 (refusal categories)

[#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), advisor decisions
[730.37](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7326938358) item 4,
[1083.3](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7404829942) and
[730.38](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7429267689). The logical contract
names seven refusals without a category. Each maps to an existing named category of
`CredentialRemovalRefusal`; no category is added. The logical contract stays byte-identical. Every mapping
keeps its non-disclosure rules: denial precedes selection and discloses no presence, record health or key
facts (logic l.32–33); the reply carries only action eligibility or a redacted category (logic l.43);
fixed-category diagnostics (logic l.85–86).

**Check order.** The owner checks (1) the version gate (SQL contract "Writer closure", first sentence),
(2) principal, session and its own freshness rule, (3) the permission graph and its enrolled trust, (4) the
credential slot domains of both channels, (5) the action's grant. Authority has passed only after (5). Then
(6) receipt lookup, scope installation, command reference shape and the live handle, and (7) selection and
classification. Steps (1)–(5) read no credential, intent or audit row. "Before evaluating authority" in
[sqlite-permission-graph-v1.md](sqlite-permission-graph-v1.md) §6 l.276 means before grant evaluation, step (5)
(730.38 Q5).

**Freshness (730.37 item 1, 730.38 Q2).** The owner applies logic l.28–33 itself: fresh only for an age in
[0, 300000) ms. Exactly 300000 ms and a future authentication require renewal, and no trusted clock sample =
unknown time → renewal_required (logic l.31–32; resolver unchanged, #1082).

- **05.1 — ordinary removal on an unreadable record.** Old (logic l.167, example "Ordinary removal on
  unreadable A"):

  > Typed local refusal, no deletion, no provisioning, no diagnosis leak.

  New reading: the typed refusal is `ineligible`, the same for an unknown key ID and for failed
  authentication (logic l.64, l.79–80). A crypto or runtime fault while classifying stays `unavailable`
  (logic l.161).

- **05.2 — healthy or absent reset target.** Old (logic l.184, example "Healthy or absent target for
  reset"):

  > Exceptional reset refuses; absence proves no earlier removal.

  New reading: a healthy target refuses `ineligible`; an absent target refuses `absent`, as normal removal
  on absence does (logic l.171). `absent` is returned only by prepare, at step (7). Apply reports a missing
  selected row as `stale` (logic l.59–60) and readback reports no receipt, never absence (logic l.128–129),
  so `absent` cannot appear before authority passes.

- **05.3 — wrong confirmation.** Old (logic l.159, example "Wrong reset confirmation"):

  > Refuse before record mutation.

  New reading: `conflict`. The typed confirmation is bound to the exact selection (logic l.34–35); a
  confirmation other than the one bound to the intent is a different canonical command under the same
  intent ID (logic l.134–136; example l.180 lists "confirmation"). It is decided at step (6) before
  selection, with no other receipt, scope or presence payload.

- **05.4 — lost unaccepted handle.** Old (logic l.177, example "Unaccepted handle lost"):

  > Refuse old selection, require new preparation.

  New reading: `stale` when the handle no longer denotes a live held selection for this session and
  authentication: after process loss, or when the current session or authentication is not the issuing one
  (logic l.44–47 and the l.177 example). When the issuing authentication has aged out, the freshness check at
  step (2) refuses `renewal_required` first (logic l.46). The live map is consulted at step (6), before
  selection, and `stale` does not say whether the handle or the row changed.

- **05.5 — invalid handle closure.** Old (SQL contract l.160, case "Invalid handle closure"):

  > Wrong domain, malformed counter or missing original live handle cannot admit fresh work.

  New reading: an exact receipt replay is matched before all of the following (logic l.131–134). A command
  reference with a wrong domain byte, or a counter outside 1 to 2^63−1, refuses `invalid_input` (SQL
  contract l.130–131). A live intent whose binding differs refuses `conflict` (05.3). A well-formed reference
  without a live handle refuses `stale` (05.4).

- **05.6 — expired intent.** Old (logic l.179, example "Expired intent"):

  > Old intent cannot delete A2 or admit new work.

  New reading: with no receipt and no live handle, apply refuses `stale` (05.4), even with fresh authority
  (SQL contract l.165), and readback returns no receipt and never acts. The answer does not depend on A2
  (logic l.117–118).

- **05.7 — credential slot domains.** Old ([sqlite-permission-graph-v1.md](sqlite-permission-graph-v1.md)
  l.276–279, §6 "Slot values"):

  > Credential use refuses (fails closed) before evaluating authority if, in either channel and for
  > either effect, any `allowed_set` value of either operation is a `provider` other than one byte
  > `01`–`07` or a `connector` outside 1–4096 bytes; Any stays valid. This follows rates (l.75–76;
  > `validate_rate_scopes`, `sqlite_rate_overrides.cpp:194–217`) minus its enumerated-allows rule
  > (l.39–40); #730 owns the category (730.37 item 4).

  New reading: the category is `denied`, as rates refuses the same class (`sqlite_rate_overrides.cpp:201`,
  `:205`, `:210`). The check is step (4): after session, freshness and trust, before grant evaluation and
  selection. The answer is the same whether a grant elsewhere would allow or deny.

- **05.8 — category definitions.** `stale` covers a changed or missing selected row and a handle that no
  longer denotes a live held selection for this session and authentication (05.4). `invalid_input` covers a
  bad or foreign scope and a malformed command reference (05.5). `conflict` covers a retained or live intent
  whose canonical command differs (05.3). No other category changes.

Unchanged: the logical contract, the DDL, v26 and its values, corrections 03 and 04.

## Correction 06 (slot-domain classes and session mapping)

[#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), advisor decision
[730.39](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7429622638) on the narrow header review of
`417d5e3e` (findings R730H-2 and R730H-4). Correction 05 stays as written; 06 narrows 05.7 and adds the session
mapping. The logical contract stays byte-identical.

- **06.1 — slot-domain classes (narrows 05.7).** Old (05.7, new reading):

  > the category is `denied`, as rates refuses the same class (`sqlite_rate_overrides.cpp:201`,
  > `:205`, `:210`). The check is step (4): after session, freshness and trust, before grant evaluation and
  > selection. The answer is the same whether a grant elsewhere would allow or deny.

  Narrowed reading: a value the graph load or its codec refuses keeps the loader's category at step (3).
  Only a value that loads and is out of domain reaches step (4) and refuses `denied`.

  | Input class | Step | Category |
  | --- | --- | --- |
  | A `provider` or `connector` value over the owner's load `reference_bytes` (4096 under default `PermissionGraphLimits`, `sqlite_permission_graph.hpp:48`), refused by the codec (`permission_graph_codec.hpp:128–130`) | (3) | `resource_limit`, as rates maps it (`sqlite_rate_overrides.cpp:292–294`) |
  | Unstorable or invalid stored data, e.g. a 0-byte `provider` or `connector` (refused at write, `sqlite_permission_graph.cpp:149–153`; injected rows load as invalid data, `:221–223`) | (3) | `unavailable` |
  | A value that loads but is out of domain: `provider` `00`, `08`, or two bytes up to the load limit; a `connector` over 4096 bytes when the owner loads under raised limits | (4) | `denied` |
  | `provider` one byte `01`–`07`, `connector` 1–4096 bytes, or Any | — | in domain; grant evaluation follows |

  Connector length at the edges: 1 and 4096 bytes are in domain under both default and raised limits. 0 bytes
  refuses `unavailable` under both. 4097 bytes refuses `resource_limit` under default limits and `denied` at
  step (4) under raised limits. Every class refuses before authority, in either channel and for either effect,
  and none depends on credential presence, record health or key facts.

- **06.2 — session mapping (step 2).** New text, in the shipped session order (`session-resolution-v1.md`
  l.209–236) and then the owner's own freshness rule:

  1. session `resource_limit` → `resource_limit`;
  2. session `unavailable` or `invalid_stored_data` → `unavailable`;
  3. revoked, epoch mismatch or no current session (the remaining session failures) → `denied`;
  4. expired (now ≥ expires, checked before freshness as in step 6, l.232–235) → `denied`;
  5. then the owner's freshness rule (730.37 item 1; 730.38 Q2: age outside [0, 300000) ms, unknown time or a
     future authentication) → `renewal_required`.

  Items 1–3 copy rates (`sqlite_rate_overrides.cpp:239–246`).

Unchanged: correction 05 apart from the 05.7 narrowing above, the logical contract, the DDL, v26 and its values,
corrections 03 and 04.

## Correction 07 (graph failures, in-domain wording, projection limits)

[#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), advisor decision
[730.42](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7429943542) on the Codex verification of
`40118eac` (V730P3A-2, V730P3A-3, V730P3A-6). Corrections 05 and 06 stay as written; 07 adds to 06.1 and changes the
reading of its closing sentence. The logical contract stays byte-identical.

- **07.1 — graph-failure table (step 3).** New text: the step-3 graph load maps every `PermissionGraphFailure`
  before authority and discloses no presence, record health or key facts, as rates does
  (`sqlite_rate_overrides.cpp:247–248`):

  | Graph load result | Category |
  | --- | --- |
  | `resource_limit` | `resource_limit` |
  | `missing` | `unavailable` |
  | `unavailable` | `unavailable` |
  | `invalid_data` | `unavailable` |

  A load that returns `missing` or `unavailable` therefore refuses `unavailable` at step (3).

- **07.2 — in-domain values (rewords 06.1).** Old (06.1, last sentence of the connector-edge paragraph):

  > Every class refuses before authority, in either channel and for either effect,
  > and none depends on credential presence, record health or key facts.

  New:

  > Only the loader-refused classes (step (3)) and the out-of-domain class (step (4)) refuse, before authority,
  > in either channel and for either effect, and none depends on credential presence, record health or key facts.
  > In-domain values (`provider` one byte `01`–`07`, `connector` 1–4096 bytes, or Any) do not refuse here; they go
  > on to grant evaluation at step (5).

- **07.3 — projection limits.** New text: every step-3 graph load and projection, including any second projection
  of the loaded graph, uses the `PermissionGraphLimits` supplied to the owner's constructor, never a fixed default.
  So under raised limits a 4097-byte connector reaches step (4) and refuses `denied`, and under default limits it
  refuses `resource_limit` at step (3) (06.1).

Unchanged: corrections 05 and 06 as written apart from the 07.2 reading, the logical contract, the DDL, v26 and its
values, corrections 03 and 04.

## Correction 08 (check order, evaluator mapping, key-failure position)

[#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), advisor decisions
[730.43](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7430418585) and
[730.44](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7430448417) on the closing review of
`6ebf81dc` (C730P3A-1, C730P3A-5). Pure input validation now runs first. Corrections 05, 06 and 07 keep their text;
08 supersedes the readings it quotes below. The logical contract stays byte-identical.

- **08.1 — step-5 evaluator mapping.** New text: a failure of the effective-permission evaluator at step (5) maps
  exactly as the shipped rates precedent `rate_result` does (`server/src/sqlite_rate_overrides.cpp:1289–1300`):

  ```cpp
      } catch (const core::EffectivePermissionFailure &failure) {
          using Error = core::EffectivePermissionError;
          switch (failure.code()) {
          case Error::input_limit:
          case Error::result_limit:
          case Error::allocation_failure:
              return Refusal::resource_limit;
          case Error::facts_unavailable:
              return Refusal::unavailable;
          default:
              return Refusal::denied;
          }
      } catch (const std::bad_alloc &) {
  ```

  So `input_limit`, `result_limit`, `allocation_failure` and `std::bad_alloc` → `resource_limit`;
  `facts_unavailable` → `unavailable`; every other `EffectivePermissionError` → `denied`.

  The rates consumer's other post-load authority checks keep their rates categories (`sqlite_rate_overrides.cpp`):

  | Line | Check | Category |
  | --- | --- | --- |
  | 253–256 | session installation, actor and graph installation agree | `denied` |
  | 257–259 | graph revision positive; USE and GRANT facts complete | `unavailable` |
  | 265–268 | management bindings equal the reference trust's | `unavailable` |
  | 279–282 | enrolled revision and trust SHA-256 | `unavailable` |
  | 285–287 | enrolled operation shape | `unavailable` |
  | 292–294 | trust encoding or projection failure: `resource_limit` → `resource_limit`, otherwise `unavailable` | as stated |
  | 296–297 | slot-domain validation of USE and GRANT (here 06.1 and 07.2) | `denied` |
  | 298–299 | `internal::validate_permission_graph` of USE and GRANT, classified by `rate_result` (l.1289–1300) | as 08.1 |
  | 304–306 | current account rows belong to the installation, no duplicate | `unavailable` |
  | 310 | the principal's application access is enabled | `denied` |
  | 312–314 | each channel's accounts equal the roster | `unavailable` |
  | 319 | the principal has a USE account row | `denied` |
  | 335–337 | the evaluator permits, with a witness row | `denied` |
  | 339–343 | the witness is a grant from a role or individual source | `denied` |

- **08.2 — caller input at step 1.** Old (05, "Check order"):

  > The owner checks (1) the version gate (SQL contract "Writer closure", first sentence),
  > (2) principal, session and its own freshness rule, (3) the permission graph and its enrolled trust, (4) the
  > credential slot domains of both channels, (5) the action's grant. Authority has passed only after (5). Then
  > (6) receipt lookup, scope installation, command reference shape and the live handle, and (7) selection and
  > classification.

  Old (05.8):

  > `invalid_input` covers a
  > bad or foreign scope and a malformed command reference (05.5).

  New order:

  1. the version gate, then every check that reads only the caller's own command bytes: first the bounds of every
     scope field (#270's input bounds), then the shape of every scope field and of every command reference
     (domain byte 01 intent, 02 selection, 03 confirmation; counter in 1 to 2^63−1; SQL contract l.88–92,
     l.130–131). Over a bound → `resource_limit`; empty, or malformed within its bounds → `invalid_input`
     (`server-credential-storage-v1.md` l.159–170: bounds before shape, "Empty ref or value, or an unknown provider
     or subject tag" → `invalid_input`, "A ref … exceeds its input bound" → `resource_limit`);
  2. principal, session and the owner's freshness rule (06.2);
  3. the permission graph and its enrolled trust (06.1, 07.1, 07.3);
  4. the credential slot domains of both channels (06.1, 07.2);
  5. the action's grant (08.1). Authority has passed only after (5);
  6. the state checks: exact receipt replay first, then the scope installation against the local singleton
     (foreign → `invalid_input`; it needs state, SQL contract l.125–129), then no live handle → `stale` (05.4),
     then a live intent whose binding differs → `conflict` (05.3);
  7. selection and classification, including the key state (08.3).

  Steps (1)–(5) read no credential, intent or audit row, and step (1) reads no session or storage state at all; it
  discloses only facts about the caller's own input. "Denial precedes selection" (logic l.33) holds: selection is
  step (7). The evaluator at step (5) never sees an out-of-bound or malformed scope, so 05.8's `invalid_input` stays
  true for shape. Example (C730P3A-1): a 4097-byte `connector_ref`, with a fresh session and an Any-allow grant,
  refuses `resource_limit` at step (1); an empty one refuses `invalid_input` at step (1).

  **05.5 narrowed.** Old (05.5, new reading):

  > an exact receipt replay is matched before all of the following (logic l.131–134).

  New reading: an exact receipt replay is matched before every state check (step 6). The command-reference shape
  check runs earlier, at step (1). No replay is lost: a retained intent, selection or confirmation ref always
  satisfies the DDL CHECKs (SQL contract l.52–54, l.59–61, l.62–65: domain byte and counter 1 to 2^63−1), so a
  reference the step-1 shape check refuses can never match a retained receipt.

- **08.3 — key-failure position.** New text: a failed key provision or load (the borrowed
  `CredentialProvisionResult` holds a `CredentialError`) is reported after authority, at selection, step (7),
  never before step (5). Logic l.33: "Denial precedes selection and discloses no presence, record health or key
  facts"; logic l.68–69: "A key provisioning or loading failure prevents repository selection". Category:
  `unavailable`, the one the header already names ("Key, crypto or issuance (logic l.68-69; sql l.92)",
  `credential_removal.hpp`). A denied grant with an errored key therefore refuses `denied`, and stale
  authentication with an errored key refuses `renewal_required`.

- **08.4 — citation only (05.4).** Old (05.4, new reading):

  > (logic l.44–47 and the l.177 example)

  New:

  > (logic l.45–47 and the l.177 example)

  The handle-validity sentence starts at logic l.45 ("stays valid only within its issuing session …"); 730.44.

The file title and opening paragraph now list corrections 03 to 08 (prose only). Unchanged: the text of corrections
03 to 07, the logical contract, the DDL, v26 and its values.

## Correction 09 (step 6 per operation, step-1 action checks, unresolved and broken intents)

[#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), advisor decisions
[730.45](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7430699774) on the fix-round-3 re-check of
`10c56966` (findings R730H3R-1 to R730H3R-4) and
[730.46](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7430766310) on the author's step-matrix
questions. The text of corrections 05 to 08 stays as written; 09 supersedes 08.2 item (6) and 08.1's citation range
by quotation. The logical contract stays byte-identical.

- **09.1 — step 6 for apply.** Old (08.2, item 6):

  > 6. the state checks: exact receipt replay first, then the scope installation against the local singleton
  >    (foreign → `invalid_input`; it needs state, SQL contract l.125–129), then no live handle → `stale` (05.4),
  >    then a live intent whose binding differs → `conflict` (05.3);

  Old (730.44, the order it gave for step 6):

  > Step 6 keeps 05.5's order among state checks: exact receipt replay first, then no live handle → stale, then
  > binding mismatch → conflict.

  That order is not 05.5's: 05.5 lists `conflict` before `stale`. New step 6 for apply, in this order:

  1. Exact receipt replay: the same principal, intent, kind and selection binding returns the retained outcome
     (logic l.131–134; SQL contract l.101).
  2. Scope installation against the local singleton; foreign → `invalid_input` (SQL contract l.125–129). A foreign
     scope is not "the same installation", so it cannot collide.
  3. Intent collision → `conflict`: a retained (committed) or live intent with the same installation and intent ID
     whose canonical command differs in any of action, scope, principal, selection or confirmation (logic
     l.134–135, example l.180; SQL contract l.122–123; 05.3; 05.8). A wrong confirmation is this case (05.3) and
     has no separate later slot.
  4. Otherwise → `stale` (05.4): no live handle for this intent, or a live handle that the current session and
     authentication did not issue, with the command otherwise equal to it. A session or authentication difference
     alone is not a canonical-command difference.

  Examples:
  - Intent I is committed as a remove. An authorized apply of I as a reset, or with another selection or
    confirmation, refuses `conflict`.
  - Another principal presents I, retained or live: `conflict` (logic l.135).
  - Principal P presents P's own live I from a new session with the exact command: `stale`.
  - I is unknown and has no row: `stale`.

- **09.2 — step-1 additions (08.2 item 1, after the reference shape).**
  - Prepare, apply and readback: an `action` value other than 0 (remove) or 1 (reset) → `invalid_input` (SQL
    contract l.57, `action IN (0,1)`; `server-credential-storage-v1.md` l.169, "an unknown … tag" →
    `invalid_input`).
  - Apply and readback: the action and the confirmation's presence must agree, remove without one and reset with
    one; a mismatch → `invalid_input` (SQL contract l.66–67).
  - Both read only the caller's own bytes. Matching a confirmation against the bound selection needs held state
    and stays at step 6 under 09.1 item 3.

- **09.3 — step 6 per operation.**
  - Prepare: the installation check only (05.2).
  - Apply: 09.1.
  - Readback reads retained rows only; the live map is never consulted (logic l.99–100; SQL contract l.101). Order:
    exact receipt → that receipt; foreign installation → `invalid_input`; a retained intent with the same
    installation and intent ID whose canonical command differs → `conflict` (logic l.134–135); otherwise →
    `NoReceipt` (05.2, 05.6; `CredentialRemovalNoReceipt`). Readback never returns `stale`.

- **09.4 — citation range (supersedes 08.1's citation).** The `rate_result` block ends at l.1302, the
  `std::bad_alloc` return. Old (08.1, text):

  > (`server/src/sqlite_rate_overrides.cpp:1289–1300`)

  New:

  > (`server/src/sqlite_rate_overrides.cpp:1289–1302`)

  Old (08.1, table row 298–299):

  > classified by `rate_result` (l.1289–1300)

  New:

  > classified by `rate_result` (l.1289–1302)

  The same fix applies to the header comment (`credential_removal.hpp`, "sqlite_rate_overrides.cpp:1289-1300" →
  "1289-1302"). Only the citation changes; the mapping of 08.1 is unchanged.

- **09.5 — unresolved writer outcome (730.46 Q1).** Old (09.1, item 4):

  > 4. Otherwise → `stale` (05.4): no live handle for this intent, or a live handle that the current session and
  >    authentication did not issue, with the command otherwise equal to it.

  Old (09.3, readback order):

  > exact receipt → that receipt; foreign installation → `invalid_input`; a retained intent with the same
  > installation and intent ID whose canonical command differs → `conflict` (logic l.134–135); otherwise →
  > `NoReceipt`

  "Unresolved" means the intent's live handle is suspended after an uncertain completion
  (`CredentialRemovalCompletion::uncertain`) and stays suspended until the writer resolves it (SQL contract
  l.98–99). How resolution works belongs to the implementation. New:
  - Apply: 1 exact receipt replay → 2 foreign installation → `invalid_input` → 3 `conflict` (09.1 item 3, which
    covers a suspended intent as a live one) → 4 the intent's handle is suspended and the command is exact →
    `uncertain` → 5 otherwise → `stale` (09.1's item 4 text). Apply never admits fresh work on a suspended handle
    (logic l.174, "no automatic destructive retry"). The canonical command includes the principal, so only the
    issuing principal learns of the uncertainty, whichever session it uses.
  - Readback: exact receipt → foreign installation → `invalid_input` → a retained or suspended intent with the same
    installation and intent ID whose canonical command differs → `conflict` → the exact command's handle is
    suspended → `uncertain` → otherwise `NoReceipt`. Readback reads the suspended state of the intent and nothing
    else from the live map; this amends 09.3's "the live map is never consulted". It never returns `stale`.
  - `conflict` precedes `uncertain` in both: a differing command or principal does not learn that another
    command's outcome is pending (logic l.135–136; SQL contract l.138).
  - An exact, closure-verified retained receipt is returned before resolution, at item 1. Logic l.174 ties "once
    the writer resolves the work" only to proving that no receipt exists; a found, verified retained row is the
    resolved outcome.

- **09.6 — broken closure and undecodable retained rows (730.46 Q2).**
  - Exact command whose retained intent lacks compatible audit closure → `invalid_retained_data` at item 1, no
    replay or repair (logic l.126, l.141–142, example l.181; SQL contract l.136–138, case l.164).
  - Differing command against such an intent → `conflict` at item 3. The closure check guards returning a retained
    result (SQL contract l.136–138), which a differing command never reaches; answering `invalid_retained_data`
    would disclose another receipt's health (logic l.135–136; SQL contract l.138).
  - A retained row for (installation, intent) that cannot be decoded far enough to compare the canonical command →
    `invalid_retained_data` at item 1 (SQL contract l.131: "Unknown retained tag or inconsistent relation fails
    closed"). Neither exact nor different can be established, so no comparison takes place.
  - Each refuses with zero writes and no repair.

Unchanged: the text of corrections 03 to 08, the logical contract, the DDL, v26 and its values.

## Correction 10 (full canonical replay, undecodable-row order, step-7 continuation, suspended scope)

[#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), advisor decisions
[730.47](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7431044370) (a reading on a suspended
intent and new work on the same scope) and
[730.48](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7431073659) on the Codex verification of
`eca54e5c` (findings V730P3A-10 to V730P3A-14, repeating R730H4R-1 to R730H4R-5). The text of corrections 03 to 09
stays as written; 10 supersedes 09.1 item 1, the 09.3 readback replay wording, the scope of 09.6 and 09.1 item 4 by
quotation. The logical contract stays byte-identical.

- **10.1 — exact replay compares the full canonical command.** Old (09.1, item 1):

  > 1. Exact receipt replay: the same principal, intent, kind and selection binding returns the retained outcome
  >    (logic l.131–134; SQL contract l.101).

  Old (09.3, readback):

  > exact receipt → that receipt;

  New, for apply and readback: an exact replay requires the full canonical command to equal the retained one:
  action, scope, principal, selection and confirmation (SQL contract l.122–123, "compare canonical stored scope,
  action, principal, selection and confirmation exactly"; logic l.132–133 read with example l.180, which lists
  "different action, scope, principal, selection, or confirmation" as a collision). Only then is the retained
  outcome returned. Any single difference goes to item 3, `conflict`. Example (V730P3A-10): a retained reset with
  the same principal, intent, action, scope and selection but another well-formed confirmation refuses `conflict`
  and returns no receipt.

- **10.2 — retained lookup and the undecodable-row order (narrows 09.6).** Old (09.6, third bullet):

  > A retained row for (installation, intent) that cannot be decoded far enough to compare the canonical command →
  > `invalid_retained_data` at item 1 (SQL contract l.131: "Unknown retained tag or inconsistent relation fails
  > closed"). Neither exact nor different can be established, so no comparison takes place.

  New: the retained row is looked up by the command's own key, the installation from the decoded scope and the
  intent ref (the primary key, SQL contract l.68), for apply and readback. A command whose scope names another
  installation finds no row and refuses at item 2 (09.1). For the row found, in this order:
  1. if any retained field that can be decoded differs from the command → `conflict` (item 3; logic l.134–136;
     SQL contract l.138);
  2. otherwise, if a field needed for the comparison cannot be decoded → `invalid_retained_data` (SQL contract
     l.131–132);
  3. otherwise the command is exact: verify the audit closure (SQL contract l.136–138), then return the receipt,
     or refuse `invalid_retained_data` (logic l.181).

  Example (V730P3A-11): the retained principal differs from the command and the retained scope is malformed →
  `conflict`; equality is already disproved, so record health is not disclosed. 09.6's first two bullets (exact
  command with broken closure; differing command against it) are unchanged.

- **10.3 — the stale condition and the continuation to step 7 (makes 09.1 item 4 explicit).** Old (09.1, item 4):

  > 4. Otherwise → `stale` (05.4): no live handle for this intent, or a live handle that the current session and
  >    authentication did not issue, with the command otherwise equal to it. A session or authentication difference
  >    alone is not a canonical-command difference.

  New, for apply, after item 3 and 09.5's `uncertain`:
  - `stale` when there is no live handle for the intent, or the live handle was not issued to the current session
    and authentication (05.4);
  - otherwise, when the handle is live, unsuspended, exact and issued to the current session and authentication,
    continue to step 7 (selection and classification). Example (V730P3A-12): that handle reaches step 7.

  Readback never continues to step 7; in its order the same cases answer `NoReceipt` (09.3, 09.5).

- **10.4 — a different intent on the same scope while another is suspended (730.47, 730.48 Q2).** Step 6 adds no
  refusal for it. In-process no such work reaches the owner: an uncertain outcome closes the shipped writer for the
  process (`server/include/subathon/server/sqlite_writer.hpp` l.139–141, "Active rollback failure returns
  uncertain_outcome and closes the writer"; `server/src/sqlite_writer.cpp` l.1036–1046, `make_unknown()` calling
  `fail_close_()`), and later work is refused `not_started` / `writer_unavailable` before the owner runs
  (`sqlite_writer.cpp` l.1250–1251). This is the project's rule for an uncertain COMMIT
  ([application-transaction-bundle-v1.md](application-transaction-bundle-v1.md) l.51–55;
  [contribution-review-writer-v1.md](contribution-review-writer-v1.md) l.277–278). After recovery no handle survives
  (SQL contract l.95–96); a fresh authorized exact readback reconciles the original intent (logic l.127–128;
  contribution-review-writer-v1 l.296–299), and a different intent selects from the recovered store at step 7,
  where the exact-row check keeps logic l.101 (committed: `absent` or `stale`; rolled back: the unchanged row).
  A known rollback is not uncertain: the handle may be kept (SQL contract l.99) and new work is ordinary. 09.5's
  step-6 `uncertain` for a suspended exact intent stays as the owner-level guard of SQL contract l.98–99.

- **10.5 — citations (V730P3A-13).**
  - Evidence that prepare takes no confirmation (`pr3-fix4/step-matrix-v2.md`, row l.159 prepare). Old:

    > (header l.128–132)

    New:

    > (header l.228–230, the `prepare(turn, action, scope)` signature at `eca54e5c`)

  - SQL fail-closed sentence (09.6). Old:

    > SQL contract l.131

    New:

    > SQL contract l.131–132

The file title and opening paragraph now list corrections 03 to 10 (prose only). Unchanged: the text of corrections
03 to 09, the logical contract, the DDL, v26 and its values.

## Correction 11 (composition invariant after an uncertain outcome; 10.4 corrected)

[#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), the owner's decision HH = A with the test condition
(2026-12-05), recorded by advisor 730.50, on Codex V730P3A-17 and re-check R730H5R-1 (advisor note 730.49). The text
of corrections 03 to 10.3 stays as written; 11.2 supersedes 10.4 by quotation. The logical contract stays
byte-identical.

- **11.1 — composition invariant (owner, HH = A).** After an uncertain outcome, the credential-removal owner is
  discarded with the failed writer; a new owner and writer exist only after a process restart or a validated
  recovery. Sources in the merged host contract
  ([api-host-lifecycle-boundary-v1.md](api-host-lifecycle-boundary-v1.md)):
  - l.128–129: "outcome_unknown/uncertain_outcome then two not_started/writer_unavailable, storage inactive, no
    handoff";
  - l.235 (HL10): "No serving admission; one fence/deadline/cleanup; restart refuses";
  - l.263: "No protected reply after stop/uncertainty … Host has no source-rebind/publication facade."

  The writer alone does not enforce it: the failed instance stays closed (`server/src/sqlite_writer.cpp`
  l.1433–1436 set `stopping_` and close; l.1170–1171 refuse reopening it), but `close()` releases the file lease
  (l.1358–1363), so a fresh writer could open in the same process (730.49). The invariant is therefore a
  composition rule. The owner's binding test condition (730.50) is a PR3b obligation: after an uncertain outcome,
  opening a new writer or owner in the same process is refused until restart or validated recovery. If PR3b shows
  that no composition point refuses a fresh writer in-process, the work stops and goes to the advisor and the owner,
  with option B as the safe option.

  Consequences for step 6: a suspended handle (09.5) is never met by a production turn. Through the failed writer
  no turn is admitted (`not_started` / `writer_unavailable`, `sqlite_writer.cpp` l.1250–1251), and the owner that
  holds the handle is discarded with it. 09.5's step-6 `uncertain` stays as the owner-level guard of SQL contract
  l.98–99; it is observable only through the public `finish(intent, SqliteWorkResult)` with a synthetic uncertain
  completion (V730P3A-18), which PR3b keeps apart from writer fail-close tests and recovery tests.

- **11.2 — 10.4 corrected.** Old (10.4, in full):

  > Step 6 adds no refusal for it. In-process no such work reaches the owner: an uncertain outcome closes the shipped
  > writer for the process (`server/include/subathon/server/sqlite_writer.hpp` l.139–141, "Active rollback failure
  > returns uncertain_outcome and closes the writer"; `server/src/sqlite_writer.cpp` l.1036–1046, `make_unknown()`
  > calling `fail_close_()`), and later work is refused `not_started` / `writer_unavailable` before the owner runs
  > (`sqlite_writer.cpp` l.1250–1251). This is the project's rule for an uncertain COMMIT
  > ([application-transaction-bundle-v1.md](application-transaction-bundle-v1.md) l.51–55;
  > [contribution-review-writer-v1.md](contribution-review-writer-v1.md) l.277–278). After recovery no handle survives
  > (SQL contract l.95–96); a fresh authorized exact readback reconciles the original intent (logic l.127–128;
  > contribution-review-writer-v1 l.296–299), and a different intent selects from the recovered store at step 7,
  > where the exact-row check keeps logic l.101 (committed: `absent` or `stale`; rolled back: the unchanged row).
  > A known rollback is not uncertain: the handle may be kept (SQL contract l.99) and new work is ordinary. 09.5's
  > step-6 `uncertain` for a suspended exact intent stays as the owner-level guard of SQL contract l.98–99.

  New (10.4 as corrected): Step 6 adds no refusal for it; 730.47 (a) stands. In-process no such work reaches the
  owner because of the composition invariant (11.1): after an uncertain outcome the owner is discarded with the
  failed writer, and that writer refuses later work `not_started` / `writer_unavailable` before any owner runs
  (`sqlite_writer.hpp` l.139–141; `sqlite_writer.cpp` l.1036–1046, l.1250–1251). Closing the failed writer instance
  does not by itself stop a fresh writer in the same process (`sqlite_writer.cpp` l.1358–1363; 730.49); 11.1 does,
  and PR3b tests its refusal (730.50). This is the project's rule for an uncertain COMMIT
  ([application-transaction-bundle-v1.md](application-transaction-bundle-v1.md) l.51–55;
  [contribution-review-writer-v1.md](contribution-review-writer-v1.md) l.277–278). After a process restart or a
  validated recovery a new owner and writer exist (11.1) and no handle survives (SQL contract l.95–96); a fresh
  authorized exact readback reconciles the original intent (logic l.127–128; contribution-review-writer-v1
  l.296–299), and a different intent selects from the recovered store at step 7, where the exact-row check keeps
  logic l.101 (committed: `absent` or `stale`, or the replacement selected afresh; rolled back: the unchanged row).
  A known rollback is not uncertain: the handle may be kept (SQL contract l.99) and new work is ordinary. 09.5's
  step-6 `uncertain` for a suspended exact intent stays as the owner-level guard of SQL contract l.98–99, observable
  only through the synthetic `finish()` seam (11.1).

The file title and opening paragraph now list corrections 03 to 11 (prose only). Unchanged: the text of corrections
03 to 10, the logical contract, the DDL, v26 and its values.
