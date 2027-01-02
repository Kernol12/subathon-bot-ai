# Twitch management audit storage, revision 1 draft

[#963](https://github.com/Kernol12/subathon-bot-ai/issues/963), class careful, one PR with the v29 step inside it
(advisor 963.2 Q4, Q5). Gate G-4 of [TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333).
**Authority:** owner item DZ, answered "DZ: 1 A. 2 A. 3 A." (advisor 963.1, #963 comment 7858042708; advisor 963.2,
#963 comment 7858987159). The answers are applied as corrections C1–C3 in
[the state contract](twitch-authorization-state-v1.md) §3 and listed in
[the clarifications](twitch-authorization-clarifications-v1.md) "Corrections by #963". The Q3 details below
(relation, key, bound, collision policy) are this task's own declarations, decided in 963.2.
**Related texts:** the public header `twitch_authorization.hpp` (`AuditFact`, `ConsoleUnit`, `ManagementContext`,
`GrantStore::stage_management`), `detail/twitch_sqlite_grant_store.hpp`, PR #960's examples (§9 cross-check) and
[the successor catalog](sqlite-successor-catalog-v1.md) (K17, L1–L7).

## 1. Scope

- **Recorded:** one row per accepted management unit of `Authorization` (spec l.349): first setup and credential
  change (configure), grant link or replace, and grant disconnect, from a session caller or a console caller (#977).
  A credential change that rewrites grants is one unit and one row.
- **Not recorded:** refused work (every refusal before the unit, `stale`, `denied`, `not_started`, `rolled_back`,
  `writer_unavailable`, a `writer_terminal` unit whose COMMIT did not land), `begin_authorization`, an identical
  resubmitted pair (no unit), reads, guidance, status, leases, expiry, reports, validation, refresh, marker set or
  clear, `03` writes, the startup `04` rewrite, stale reconciliation, maintenance, the app token and sign-in (#965).
- **Not here:** a general audit sink, exports (spec l.472), retention settings or deletion, a reader for the UI,
  #730's removal audit. Rows are kept; this task adds no update or delete path for them.
- **Emitted fact versus stored row (C1).** The `AuditPort` fact stays as the state contract §3 defines it: emitted
  only after a clean `committed`. The row is written inside the unit and follows its COMMIT.

## 2. Relation and key

One new relation, `subathon_twitch_management_audit`. Exactly the five `AuditFact` fields plus three columns of
storage metadata (963.2 Q3; scope report §2–§3):

| Column | Stored as | Value |
| --- | --- | --- |
| `installation_ref` | exact bytes, 1–4096 | the adapter's `installation_ref` (metadata) |
| `connector_ref` | exact bytes, 1–4096 | the adapter's `connector_ref` (metadata) |
| `ordinal` | integer, 1 to 9223372036854775807 | the scope's highest ordinal plus one; the first row of a scope is 1 (metadata) |
| `operation` | tag (§3) | `AuditFact.operation` |
| `principal_ref` | exact bytes, 1–4096 | `AuditFact.principal_ref` |
| `decision_ref` | exact bytes, 1–4096 | `AuditFact.decision_ref` |
| `role` | tag (§3) or null | `AuditFact.role`; null exactly when absent |
| `outcome` | tag (§3) | `AuditFact.outcome` |

- **Key:** (`installation_ref`, `connector_ref`, `ordinal`). The scope is the adapter's pair (C333-ADAPTER), the
  same pair that scopes its #270 slots. Two accepted units with the same five facts are two rows; nothing is
  deduplicated.
- **Bound:** every reference is nonempty and at most 4096 bytes, compared as exact bytes. Nothing is truncated,
  padded, normalized or coerced (C3).
- **No other column:** no time, operation or intent reference, generation, provider identity, session reference,
  digest, error, revoke result or hash. No foreign key to the credential relation and no cascade: removing a
  credential never removes history.
- **Checks:** the relation itself refuses a row that breaks §2 or §3 (tags, tuple, bounds, positive ordinal), so the
  store cannot hold a row the writer would refuse.

## 3. Tags and allowed rows

Tags are fixed ASCII strings equal to the header enumerator names, independent of their numeric values:

- `operation`: `configure_application`, `link_grant`, `disconnect_grant`;
- `role`: `broadcaster`, `bot`, or null;
- `outcome`: `application_configured`, `grant_linked`, `grant_replaced`, `grant_disconnected`.

| Operation | Role | Outcome | Intent in the context |
| --- | --- | --- | --- |
| `configure_application` | null | `application_configured` | absent |
| `link_grant` | `broadcaster` or `bot` | `grant_linked` | `link` |
| `link_grant` | `broadcaster` or `bot` | `grant_replaced` | `replace_account` |
| `disconnect_grant` | `broadcaster` or `bot` | `grant_disconnected` | absent |

**Provenance.** A session row's `principal_ref` is the in-unit decision's `account_ref` (the bound account, never
the session reference) and its `decision_ref` is that decision's `decision_ref` (C333-STAGE; never the pre-check's).
A console row's references are the header constants `console-operator` and `console-entitlement`. A console unit is
allowed only for the rows of the console overloads (state §3 "Console authority"): `configure_application`, and
`link_grant` for `broadcaster`. A session row never carries either console constant (collision policy: reject).

## 4. The management staging call (C2)

`GrantStore::stage_management(guards, writes, const ManagementContext &)` is the only call that stages a management
unit. `ManagementContext` holds `unit`, a `UnitAuthority` (session) or a `ConsoleUnit` (operation and role), and
`intent`, the recorded `AuthorizationIntent` of a link. The caller supplies no reference and no outcome. The
`GrantStore` default admits no unit and returns `not_started`: a store without durable audit cannot stage one.
`stage` is unchanged and stays the call for service units and for #333's raw component controls.

`Authorization` builds the context as follows; guards and writes are unchanged (state §4, §7 step 16, §8 step 3):

| Path | `unit` | `intent` |
| --- | --- | --- |
| `submit_application(SessionBinding, …)`: setup or change | `UnitAuthority{binding, configure_application, none, require_fresh}` | absent |
| `submit_application(ConsoleOperator, …)` | `ConsoleUnit{configure_application, none}` | absent |
| `complete_callback`, attempt with a recorded binding | `UnitAuthority{recorded binding, link_grant, role, no freshness}` | recorded |
| `complete_callback`, console-begun attempt | `ConsoleUnit{link_grant, broadcaster}` | recorded |
| `disconnect(SessionBinding, role)` | `UnitAuthority{binding, disconnect_grant, role, no freshness}` | absent |

**`SqliteGrantStore::stage_management` runs:**

0. **Before any unit**, on the calling thread: `stage`'s refusals (owner thread, unnamed slot, empty write), the
   context's shape (§3 table, the console rule, `intent` present exactly for `link_grant`) and the adapter's
   `installation_ref` and `connector_ref` (§2 bound). Any failure: `writer_terminal`, no unit (caller error, as
   R333I1-2).
1. **Audit head:** the writer verified v29 (§7), v30 (#1470), v31 (#484), v32 (#1262), v33 (#1574), v34 (#1616), v35 (#1682), v36 (#1875), v37 (#1588) or v38 (#445). Otherwise the unit rolls back before any
   statement.
2. **Guards:** state §3 step 1 (C333-AEAD unchanged).
3. **Authority:** for a `UnitAuthority`, `AuthorityPort::in_unit` exactly as in `stage`; no decision → commit with
   no writes, `denied` (C333-ORDER). A `ConsoleUnit` makes no call.
4. **Decision shape:** the decision's `operation` and `role` equal the context's, its `account_ref` and
   `session_ref` equal the binding's, `account_ref` and `decision_ref` meet §2's bound and §3's collision rule.
   Otherwise the unit ends with a work exception before any write.
5. **Stale:** a differing guard → commit with no writes, `stale`.
6. **Ordinal:** read the scope's highest ordinal; none → 1; at 9223372036854775807 the unit rolls back.
7. **Writes:** `stage_put` every write (C333-PUT unchanged).
8. **Row:** insert the derived row (§2–§3).
9. **Commit.** The result is a `StageOutcome` under C333-STAGE: a committed session unit carries its decision; a
   console unit carries none.

After a clean `committed` the service proceeds as the state contract says and records the `AuditPort` fact with
the same five values. Disconnect's revoke still follows the commit and does not revise the row.

## 5. Failure rules (C1, C3)

Every case maps through the state contract's writer matrix (§3); nothing below adds a `StageResult` or a refusal.

| Case | `StageResult` | Service | Store afterwards |
| --- | --- | --- | --- |
| `GrantStore` default (no durable audit) | `not_started`, no unit | `store_failed`; stays admitted | unchanged, no row |
| Step 0 refusal | `writer_terminal`, no unit | store-unavailable | unchanged |
| Below the audit head (step 1) | `rolled_back` | `store_failed`; stays admitted; service units still commit | unchanged |
| Step 3 denied, step 5 stale | `denied`, `stale` | as state §3 | no credential write, no row |
| Step 4 decision out of shape | `writer_terminal` (`rolled_back`/work_exception) | store-unavailable, no fact | unchanged |
| Ordinal exhausted (step 6) | `rolled_back` | `store_failed` | unchanged |
| A budget refusal of `stage_put`; a budget, statement or constraint error of a write or of the row insert, a key collision included; a commit error with a known rollback | `rolled_back` | `store_failed` | neither credentials nor row |
| Any other `stage_put` error or work exception | `writer_terminal` | store-unavailable, no fact | neither |
| `committed`/work_exception, a lost COMMIT acknowledgement, `outcome_unknown`, a dropped completion | `writer_terminal` | store-unavailable, no fact | both if the COMMIT landed, neither if not (C1); a restart reads the credentials back; no second row and no replay |
| `writer_unavailable` and admission refusals | as the matrix, C333-ADM, C333-FENCE | as state §3 | unchanged |

- **Timing.** The head check is inside the unit, so provider I/O that precedes the unit (the probe, the exchange)
  has run; an exchanged token is then cleaned up as after any `rolled_back` callback unit (state §7). No pre-I/O
  capability check is added.
- **Terminal results** never imply what is on disk. Tests resolve them by reading the reopened store.
- **No client text.** Nothing from a request, a provider response or an error reaches a row; a refusal carries only
  the existing `Refusal` value.

## 6. Confidentiality

A row holds exactly the eight values of §2. Never a client secret, token, code, `state`, raw query, callback URL,
session reference, digest, request, provider body, error text, raw SQL failure, or a hash or encoding of any of them.
The references come only from the adapter's construction, the in-unit decision and the console constants. Producers
are trusted for the nonsecrecy of their opaque references (scope report §2); tests use canaries with a positive
detector control. #270 records still hold encrypted credentials by design; this relation adds no secret.

## 7. Step v29 (963.2 Q4; statement: Correction C4 below)

> **2 January 2027 (#738):** the v29 step and its witness are history, a release has the relation. K25 of [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md) says what holds now.

- **Identity:** version 29, ID `twitch-management-audit-v1`, on predecessor v28 `connector-intake-holds-v1`
  (`api882_v28_identity`), placed next free after 28 (catalog L2). Constant `twitch963_v29_identity` beside the
  others in `sqlite_successor_catalog.hpp`.
- **Additive (K17 maintenance):** one new relation with its key; no older object, byte, digest or history row changes.
  Projection, index inventory, digest, running prefix, the four limits and both allowances are derived in code and
  sealed; the at-merge rows E00, E01, E14 and E38 and every test that pins the production list or its head move to
  the exact new values, independently derived, listed in the PR as revised baselines of equal strictness.
- **Witness and routing:** `CatalogWriterAccess::verified_v29`, exact; `routed_successor` and `rate_sync_relation`
  each gain the exact v29 term (the step keeps the v21-plus-additive schema and the rate-sync relation). Never a range.
- **Fresh stores and advance:** the catalog's existing rules (guarded advance, verification at N, fresh allowance).
- **Unchanged:** #333's v16 component controls and their manifest (963.2 Q4). Anything that would make an existing
  test easier to pass, or change `stage` beyond C2, is a STOP for the owner.
- The SQL statement is Correction C4 below; the projection and sealed values are derived from it.

*Correction C4 (963.6, #963 comment 7859250867).* The v29 statement, exactly these bytes. It adds two schema objects,
the table and `sqlite_autoindex_subathon_twitch_management_audit_1`. References are BLOB and tags TEXT; the §3
console-provenance rule is enforced by the writer only; an ordinary rowid table with no index beyond the key.

```sql
CREATE TABLE subathon_twitch_management_audit(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 connector_ref BLOB NOT NULL CHECK(typeof(connector_ref)='blob' AND length(connector_ref) BETWEEN 1 AND 4096),
 ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal>=1),
 operation TEXT NOT NULL CHECK(typeof(operation)='text' AND operation IN ('configure_application','link_grant','disconnect_grant')),
 principal_ref BLOB NOT NULL CHECK(typeof(principal_ref)='blob' AND length(principal_ref) BETWEEN 1 AND 4096),
 decision_ref BLOB NOT NULL CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096),
 role TEXT CHECK(role IS NULL OR (typeof(role)='text' AND role IN ('broadcaster','bot'))),
 outcome TEXT NOT NULL CHECK(typeof(outcome)='text' AND outcome IN ('application_configured','grant_linked','grant_replaced','grant_disconnected')),
 PRIMARY KEY(installation_ref,connector_ref,ordinal),
 CHECK((operation='configure_application' AND role IS NULL AND outcome='application_configured') OR
  (operation='link_grant' AND role IS NOT NULL AND outcome IN ('grant_linked','grant_replaced')) OR
  (operation='disconnect_grant' AND role IS NOT NULL AND outcome='grant_disconnected')))
```

## 8. Reader inventory method

At the branch head, before the catalog commit, run
`git grep -n -E 'verified_v28|api882_v28_identity|routed_successor|rate_sync_relation|current_head' -- server/src server/include`
and take the union with the R table of [connector-intake-holds-v1.md](connector-intake-holds-v1.md) §5 and the
scope report §5 list (plans, bundle access, row values, identity store, rule-chain host, intake holds, clock
checkpoint, `rule_chain_state.hpp`). Each exact-head gate gains v29 exactly; each normal reader entry gets one upgrade
control at v29; capability comments are kept current. The result is a numbered file review in the PR. The new
relation has one production reader, step 6's ordinal read; tests read it through an independent reader.

## 9. Examples

Synthetic values only (scope report §6): installation `inst-1`, connector `twitch-main`, account `acct-1`, session
`S1`, pre-check `pre-1`, in-unit decision `in-1`. "Row" means the full eight-value row read through an independent
reader after the store is reopened; "fact" means the `AuditPort` call. Each case starts from a known snapshot; counts
are deltas. Case IDs refer to the case table in the PR (A, B, M).

| # | Input | Expected | PR #960 | Case |
| --- | --- | --- | --- | --- |
| X1 | First setup, S1 fresh, in-unit `in-1`, `committed` | row (`inst-1`, `twitch-main`, 1, `configure_application`, `acct-1`, `in-1`, null, `application_configured`); one equal fact; `pre-1` stored nowhere | 2 | A1 |
| X2 | Credential change: new secret with both grants `02`; separately a new client ID | one row per unit at the next ordinal, as X1; grants `03` at g + 1 | 31, 32 | A4 |
| X3 | The stored pair resubmitted | probe only; no unit, no row, no fact | 33 | A5 |
| X4 | Setup denied at the pre-check or in the unit; probe failure; `rolled_back` | no row, no fact | 3, 4 | A2, A3 |
| X5 | Callback with recorded intent `link`, broadcaster, `committed` | row (…, `link_grant`, `acct-1`, `in-1`, `broadcaster`, `grant_linked`) | 8 | A7 |
| X6 | Recorded `replace_account`, same and a different user | as X5 with `grant_replaced` | 12 | A8 |
| X7 | Link in-unit `denied` after the exchange; `stale`; `rolled_back` | no row; token cleanup unchanged | 13, 17b, 17c | A9, A10 |
| X8 | `disconnect(S1, bot)` of `02`, `committed`; revoke 200, 400, 404, `outcome_unknown` | row (…, `disconnect_grant`, `acct-1`, `in-1`, `bot`, `grant_disconnected`) committed before the revoke request; the revoke result does not change it | 34 | A11 |
| X9 | Two accepted disconnects of a `03` grant with equal facts | two rows, ordinals n and n + 1 | 34 | A12, B18 |
| X10 | Disconnect `rolled_back`, `stale` or in-unit `denied` | no row, no revoke | 35 | A13 |
| X11 | Console setup; console broadcaster link | rows with `console-operator` and `console-entitlement`; no `AuthorityPort` call | — (#977) | A15 |
| X12 | Management unit `writer_terminal` after its COMMIT landed; separately after a rollback | after restart credentials and row both present, no fact, no second row; separately neither | 3, 35, 43 | A14, B16 |
| X13 | Authorization over a `GrantStore` that keeps the default `stage_management`; separately a store below v29 | `not_started`; separately `rolled_back`; both `store_failed`, no row; a refresh unit still commits | — | M6 |
| X14 | In-unit decision with another account, session, operation or role; empty or 4097-byte `decision_ref`; `account_ref` `console-operator` | `writer_terminal`, no write, no row | — | B19 |
| X15 | Adapter refs and in-unit refs of 1 and 4096 bytes; adapter ref of 0 or 4097 bytes | accepted, exact bytes; separately `writer_terminal` before any unit | — | B19 |
| X16 | Highest ordinal 9223372036854775807 in the scope | `rolled_back`, no write, no row; another scope unaffected | — | M5 |
| X17 | The row insert fails with a constraint error | `rolled_back`; neither credentials nor row | — | M5 |
| X18 | Refresh, marker, `03` write, `04` rewrite, loads, `begin_authorization` | no row | 21–25f | A17 |
| X19 | Canary secret, tokens, code, `state`, query, callback URL, session reference and digest on accepted and refused paths | no row byte contains any canary or its encoding; the detector finds a planted canary | 2 | B17 |
| X20 | Fresh store at v29; populated v28 store advanced, then reopened | empty relation; older objects, bytes and history unchanged; below-head refusal at v28 | — | M1, M2 |

**PR #960 cross-check.** Examples 2, 8 and 34 say "audit `confirmed`" (the known item V333-39); the header's
`AuditOutcome` reads them as `application_configured`, `grant_linked` (example 8's intent is `link`) and
`grant_disconnected`. "No audit" in examples 3, 4, 17b, 25f, 33, 35, 43 and 45 means no emitted fact (C1); in the
`writer_terminal` branches of 3, 35 and 43 a landed COMMIT holds its row. No example of PR #960 conflicts with
C1–C3 otherwise.
