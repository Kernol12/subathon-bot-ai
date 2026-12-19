# Twitch authorization clarifications, slice 1

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333) slice 1, Tier A, tests and
implementation stages. Numbered clarifications of contract r11 (PR #960 §2 and
[the state contract](twitch-authorization-state-v1.md)), decided by advisors 333.29 to 333.53. Each one makes an
implied header entry, or a case that the contract leaves unmapped, explicit. C333-UNREAD and C333-UNLOADED each
add one header value, `ApplicationState::unreadable` and `ApplicationState::unknown`. The last two sections list the
numbered corrections of the contract texts: #333's (1–9) and #963's (C1–C3, owner item DZ).

## C333-REG: registered scopes per consumer

Decided by advisor 333.29 (P2). Basis: PR #960 §2, "Consumers register the required scopes per role".

`register_required_scopes(GrantRole, std::string_view consumer, ScopeSet)`; a role's registered set is the union
over consumers; each consumer's call replaces its own set.

## C333-STAGE: the stage result carries the in-unit decision

`GrantStore::stage` returns `StageOutcome{StageResult result; std::optional<ManagementDecision> decision;}`
instead of a bare `StageResult`, so the audit fact's `decision_ref` comes from the in-unit check (reading
R333-P3, advisor 333.29; state §3: the pre-check "only avoids needless I/O").

`decision` is present exactly when a management unit with an authority check returns `committed`; it is absent for loads, for units without authority, and for every non-`committed` result. A `committed` management unit without a decision is a protocol-error completion and maps to `writer_terminal` (§3 matrix), because the service could not emit a correct audit fact.

*Correction C2 (owner item DZ, #963 comment 7858987159):* `GrantStore::stage_management` returns the same
`StageOutcome` under the same rule. A session unit's decision comes from its `UnitAuthority`; a console unit has no
authority check and carries no decision.

## C333-CB: `submit_application` takes the setup context

`submit_application` takes `const ConnectorSetupContext &`, like `guidance` and `begin_authorization`.
It reads the configured `installation_callback_url` from that context on each call, never a URL retained
from an earlier `guidance` call. Basis: state §4 "Callback URL" ("Without one, `submit_application` and
`begin_authorization` refuse `callback_unconfigured`").

## C333-STATE: the authorization `state` encoding

Decided by advisor 333.32. State §7 fixes "32 random bytes, base64url" without fixing the padding.

`state` is the unpadded base64url encoding (RFC 4648 §5, no `=`) of 32 random bytes: exactly 43 characters from `[A-Za-z0-9_-]`. The callback compares the received `state` byte for byte with the recorded value; any other form, including a padded or standard-Base64 variant of the same bytes, is a mismatch (D2: ignored).

## C333-WB: a failing non-busy BEGIN

Decided by advisor 333.31. Neither the writer matrix nor state §3 maps these completions.

`not_started` with a work error of `sql_failure` or `result_limit` (a failing BEGIN that is not busy) is the "unit never began" row: `not_started` (loads: `load_failed`), recoverable. A writer that is unusable afterwards is reported by the next unit's completion under the existing rows.

## C333-ADM: writer admission refusals

Decided by advisor 333.33. State §3 maps only `shutting_down`; `writer-transactions-v1.md` defines the others.

**C333-ADM.** A writer admission refusal (the unit is never admitted; nothing runs or lands) maps as follows: `queue_full` → `not_started` (loads: `load_failed`), recoverable, never retried inside the same call; `not_open` → `writer_unavailable` (loads: `writer_unavailable`), store-unavailable until restart; `shutting_down`, `wrong_thread` and `invalid_work` → `writer_terminal`.

## C333-FENCE: a fenced writer's `busy` admission

Decided by advisor 333.38 (C1097-2); its M13 seam rows by 333.39 (Q2).

**C333-FENCE.** A writer admission refusal `busy` (the writer is fenced by a successor advance or a v23 stopped-writer rebuild; the unit is never admitted, nothing runs or lands) maps like `queue_full` under C333-ADM: `not_started` (loads: `load_failed`), recoverable, never retried inside the same call. Any other admission refusal that neither C333-ADM nor this clarification names maps to `writer_terminal`.

## C333-V11Q: when a loaded `04`'s V11 rewrite is staged

Decided by advisor 333.34. State §5 says the V11 write is staged, without fixing when.

**C333-V11Q** — A loaded `04`'s V11 write of `03`{refresh_uncertain} at g + 1 is a follow-up flow (§5 l.209): `start()` classifies the role `uncertain` and queues it, and the first `maintain` turn for that role stages it. A queued follow-up that is not yet staged is neither a flow in flight nor a held service unit for §4 single-flow admission (l.151). If a credential change commits first, the later staging fails its guard (`stale`) and reconciles to the stored `03` (l.175–176, §3).

## C333-ADAPTER: the #270-backed `GrantStore`

Decided by advisors 333.35 and 333.36 (R4-Q1). State §3 defines the adapter's units, loads and outcome matrix
without its construction or its calling thread.

**C333-ADAPTER.** `SqliteGrantStore` (`detail/twitch_sqlite_grant_store.hpp`) implements `GrantStore` over one
`SqliteWriter`, one provisioned #270 `CredentialKey`, an `installation_ref`, a `connector_ref` and the
`AuthorityPort` whose `in_unit` it calls inside each management unit. Each slot's #270 scope is
`{installation_ref, twitch, connector_ref, InstallationSubject, slot}` (records "Scope and slots").

- **Threads.** `writer-transactions-v1.md` l.41–44: "Construct, open, execute and destroy it on the
  authoritative Qt command/state thread. Drogon/connector threads marshal owned commands to that owner; foreign
  submission is rejected before SQL access". The adapter is constructed and destroyed on the writer's owner
  thread. `stage` and `load` are called on the authorization thread, a thread other than that owner: each call
  marshals exactly one unit to the owner, admits it there with `enqueue_work`, and blocks until its completion,
  while the owner's event loop runs.
- **A call on the owner thread** admits no unit (it could only wait for itself) and returns `writer_terminal`
  (loads: `writer_terminal`), under the matrix's protocol-error row.
- The writer, the key and the authority port outlive the adapter.
- *Correction C2 (owner item DZ, #963 comment 7858987159):* the adapter also implements `stage_management`, with
  the same threads and the same unit plus the audit-head check and the audit row of
  [twitch-management-audit-v1.md](twitch-management-audit-v1.md) §4–§5, scoped by its `installation_ref` and
  `connector_ref`.

## C333-ORDER: authority before a stale guard

Decided by advisor 333.35 (R4-Q2).

> C333-ORDER — In a management unit the authority check (step 2) runs whether or not a guard differed in step 1. If it fails, the unit commits with no writes and returns `denied`, even when a guard also differs; only when it passes does a differing guard return `stale`. A no-authority unit returns `stale` for a differing guard.

## C333-AEAD: an unreadable guarded slot

Decided by advisor 333.36 (R4-Q3, correcting 333.35).

> C333-AEAD — Inside `stage`, a guarded slot whose #270 load returns `CredentialError` cannot be shown equal to its guard: the unit commits with no writes and returns `stale` (C333-ORDER still applies first: a failed authority check returns `denied`). The record is preserved. The reconcile that follows `stale` loads the slot as `SlotUnreadable`, and the role stays `uncertain`, and its operations refuse `credential_unreadable`, as in example 36. A `load` of such a slot is unchanged: `SlotUnreadable` (records l.101, example 36).

Corrected by advisor 333.39 (Q7); see correction 6 below.

## C333-PUT: a `stage_put` refusal

Decided by advisor 333.35 (R4-Q4).

> C333-PUT — Inside a unit, a #270 `stage_put` budget refusal (`resource_limit`) or a propagating `SqliteWorkFailure` budget, statement or constraint error ends the unit as a clean known rollback: `rolled_back`. Any other `CredentialError` from `stage_put` is raised as a work exception: `writer_terminal`.

## C333-UNREAD: unreadable slots beyond the target role

Decided by advisor 333.39 (Q1). It is the contract part of C333-1 (PR #960 closing review): cases 1, 2 and 5 are
named here, case 3 by C333-AEAD, and case 4 by `SlotUnreadable` in the header.

> **C333-UNREAD.** (1) A slot that #270 loads but TWA1 decoding refuses is `SlotUnreadable`, the same as a #270 load error (records l.101). (2) An unreadable application slot makes `guidance().state` = `unreadable` (a new `ApplicationState` value; `store_available` stays true) and `report()`'s installation projection `unknown`; `submit_application` and `begin_authorization` refuse `credential_unreadable` before any I/O. (3) A unit that guards or reads a slot that is unreadable refuses `credential_unreadable` before any provider I/O: a callback loads the other role's slot at admission, before the token exchange, and on `SlotUnreadable` refuses with the attempt consumed and no exchange; step 15's identity comparison stays after the exchange. A credential change refuses at step 2, before the probe. In every case the record is preserved and nothing is revoked (state l.139–141).

## C333-CID: the client-ID defence on load

Decided by advisor 333.39 (Q5; C333-3). State §4 l.180–181 leaves open whether a rewrite is staged.

> **C333-CID.** a grant whose `client_id` differs from the stored application's is classified `reauthorization_required{application_changed}`; no rewrite is staged and the stored record is unchanged; no lease and no provider request.

## C333-EXP: the persisted expiry

Decided by advisor 333.39 (Q6; C333-4).

> **C333-EXP.** a link or refresh-result `02` stores the validation's confirmed expiry in `expires_utc_ms`; a `04` marker and a clear keep the stored bytes unchanged; the service never reads the field for leasing.

## C333-DUP: duplicate JSON members

Decided by advisor 333.39 (Q9). State §1 and §4 fix the fields of validate and token bodies, not repeated members.

> **C333-DUP.** Validate gives `mismatch{field}` on the first duplicated named field, and a token body is inadmissible (`provider_unclassified`). Both fail closed.

## C333-UNLOADED: an application slot not yet read

Decided by advisor 333.42 (R333I3-5). State §5 l.187 ("a `load_failed` … is never read as a missing slot") and
§4's store-unavailable refusal already cover the behaviour; this adds the projection, as the sibling C333-UNREAD
(2) does.

> **C333-UNLOADED.** Until the application slot has been read by a clean committed load, the application is not known. (1) `guidance().state` = `unknown`, a new `ApplicationState` value, additive like `unreadable`; `store_available` is true after `load_failed` (the service stays admitted and retries) and false under store-unavailable (§3). (2) `report()`'s installation projection is `unknown`. (3) `submit_application` and `begin_authorization` refuse `store_failed` before any I/O, after the `AuthorityPort` pre-check (state §4), never `application_missing`. A later clean load replaces all three with the loaded state.

## C333-EMPTY: empty callback parameter values

Decided by advisor 333.47 (C333I3-2), as a contract correction. PR #960 §4 l.179 ("malformed, duplicate or empty
parameters" → `invalid_input`) conflicts with l.158–159 and example 7 (333.16): a role without registered scopes
sends `scope=` present and empty, "and the link proceeds", and whether Twitch echoes an empty `scope` is unknown
(G-3).

**C333-EMPTY.** l.179's "empty parameters" covers every parsed callback parameter (state §7 step 2) except
`scope`. An empty `scope` value is accepted at step 2 and has no effect: the callback's `scope` carries no
decision (§1 ignores response `scope` fields; step 13 validates against the recorded `ScopeSet`). Every other
empty value stays literal: an empty `state`, `code`, `error` or `error_description` gives `invalid_input` at
step 2, before the state lookup, so nothing is consumed and nothing is exchanged.

## Corrections of the contract texts (implementation stage)

Numbered for the review packets. Each quotes the old and the new text.

1. **C333P2A-2** (PR #1077 closing review), state §4 "Callback URL". Old: "D1 states no redirect-URL rules, so none
   are checked." New: "D1 states no redirect-URL rules, so none are checked. `submit_application` checks the
   callback before the probe (C333P2A-2)."
2. **C333-5** (PR #960 closing review), state §4 "Single-flow admission" and §8 step 1. §4, old: "A management
   flow refuses `store_failed` before any I/O while another flow is in flight, while a service unit is held, or
   while store-unavailable. Callbacks are admitted by §7 steps 3 and 5." New: "A management flow refuses
   `store_failed` before any I/O while another flow is in flight, while a service unit is held, or while
   store-unavailable; its `AuthorityPort` pre-check comes first (`denied` before `store_failed`; PR §4; C333-5).
   Callbacks are admitted by §7 steps 3 and 5." §8 step 1, old: "Admission and the `AuthorityPort` pre-check
   (`store_failed` or `denied`)." New: "The `AuthorityPort` pre-check, then admission (`denied` before
   `store_failed`; C333-5)." Callbacks keep §7's order.
3. **I333-REJECTED-WORDING** (R333R-6), state §2 `rejected` and records "Tags". Old: "a 200 validation that does
   not match the stored grant". New: "a 200 validation that does not match the stored grant, outside §6's
   refresh-result row" (records: "outside the state contract §6's refresh-result row"). Ex. 22 and §6 l.226 govern.
4. **V333P1-5** (C333-6).
   - State header, old: "(contract r10 draft; decisions 333.19 split, 333.21 slice, 333.22 credentials,
     333.23–333.25 writer and authority)." New: "(contract r11; decisions 333.19 split, 333.21 slice, 333.22
     credentials, 333.23–333.28 writer and authority)."
   - State header, old: "**Clarifications** C333-STAGE, C333-CB, C333-STATE, C333-WB, C333-ADM and C333-V11Q:
     [twitch-authorization-clarifications-v1.md](twitch-authorization-clarifications-v1.md)." New: "**Clarifications and corrections** (C333-REG to
     C333-DUP, advisors 333.29–333.39): [twitch-authorization-clarifications-v1.md](twitch-authorization-clarifications-v1.md)."
   - Records header, old: "(contract r10, advisor decisions 333.15, 333.21 and 333.22)." New: "(contract r11,
     advisor decisions 333.15, 333.21 and 333.22; clarifications in
     [twitch-authorization-clarifications-v1.md](twitch-authorization-clarifications-v1.md))."
   - `docs/tasks/TWITCH-001.md`, old: "Work type: contract" and "The contract is the proposed public header plus
     the examples table in the PR description." New: "Work type: implementation" and "The contract is the public
     header and the examples table of [PR #960](https://github.com/Kernol12/subathon-bot-ai/pull/960), with three contract files:", followed by the three lines
     "- [twitch-authorization-state-v1.md](../contracts/twitch-authorization-state-v1.md) (behaviour);",
     "- [twitch-authorization-records-v1.md](../contracts/twitch-authorization-records-v1.md) (persisted bytes);"
     and "- [twitch-authorization-clarifications-v1.md](../contracts/twitch-authorization-clarifications-v1.md)
     (numbered clarifications and corrections)." (R333I0-4: quoted, correction 9).
5. **C333P1-3 with I333-V11Q-CONSOLIDATE.** This file now holds every #333 clarification: C333-REG, -STAGE, -CB,
   -STATE, -WB, -ADM, -FENCE, -V11Q, -ADAPTER, -ORDER, -AEAD, -PUT, -UNREAD, -CID, -EXP and -DUP.
   - State §5 `04` row, old: "`uncertain`; stage `03`{refresh_uncertain} at g + 1 (V11). Once committed,
     `reauthorization_required{refresh_uncertain}`". New: "`uncertain`; stage `03`{refresh_uncertain} at g + 1
     (V11, queued as a follow-up: C333-V11Q). Once committed, `reauthorization_required{refresh_uncertain}`".
   - Records "Decoding", old: "Every refusal maps to the service's `credential_unreadable`." New: "Every refusal
     maps to the service's `credential_unreadable` (C333-UNREAD)."
6. **C333-AEAD** (advisor 333.39, Q7). Old: "the role becomes `credential_unreadable` as in example 36". New: "the
   role stays `uncertain`, and its operations refuse `credential_unreadable`, as in example 36".
7. **C333-EMPTY** (advisor 333.47), numbered in PR #1117: the section "C333-EMPTY: empty callback parameter values"
   above, correcting PR #960 §4 l.179.
8. **R333I3-2** (advisor 333.53), the public header `twitch_authorization.hpp`, `HttpRequest::form_body`. Old:
   "secrets only here, erased after the call". New, verbatim: "A secret or token is only here or in a header value
   (the validate request's Authorization); both are erased after the call (correction 8, R333I3-2)."; the
   parenthesised suffix is the citation. The probe's and every grant flow's validate request carries the token in
   its `Authorization` header, not the form body.
9. **R333I0-4** (advisor 333.53; carried from the I0 re-check). Correction 4 now quotes the three task-file lines
   instead of describing them (above). The state contract header, old: "**Clarifications and corrections**
   (C333-REG to C333-DUP, advisors 333.29–333.39)". New: "**Clarifications and corrections** (C333-REG to
   C333-EMPTY, advisors 333.29–333.53)". This file's preamble, old: "decided by advisors 333.29 to 333.47". New:
   "decided by advisors 333.29 to 333.53". I4 should have applied this correction: it was the first I-PR to edit this
   file after I3 carried it; I5 applies it (333.53).

## Corrections by #963 (durable management audit)

Owner item DZ, answered "DZ: 1 A. 2 A. 3 A." and recorded in advisor decision 963.2 (#963 comment 7858987159). The
storage they govern is [twitch-management-audit-v1.md](twitch-management-audit-v1.md). Each is applied in place.

- **C1 (DZ 1 A): the row commits with the credentials.** State §3 "Audit" gains the paragraph "*Correction C1 …*":
  the emitted fact stays clean-only; the durable row is written in the same transaction as the credential writes, so
  a landed COMMIT holds both and a rollback neither; no second insert and no replay; "no audit" in an example means
  no emitted fact. Old text: the "Audit" paragraph alone, unchanged.
- **C2 (DZ 2 A): one management staging call.** State §3 "Units" gains the paragraph "*Correction C2 …*", and
  C333-STAGE and C333-ADAPTER above each gain one C2 sentence. Old: "A write is `GrantStore::stage(guards, writes,
  authority)`" for every unit. New: every management unit, session or console, goes through
  `GrantStore::stage_management` with a typed `ManagementContext`; the store derives the row's references; the
  `AuditPort` fact stays separate; `stage` keeps its contract for service units and component controls. Header:
  `ConsoleUnit`, `ManagementContext` and `GrantStore::stage_management` (default `not_started`) in
  `twitch_authorization.hpp`, the override in `detail/twitch_sqlite_grant_store.hpp`; no existing signature changes.
- **C3 (DZ 3 A): refusal before any change.** State §3 "Management units" gains the paragraph "*Correction C3 …*". Old:
  the four refusing results only. New: a missing audit capability or an out-of-shape context, decision or row is
  refused before anything changes, through the existing matrix as the audit contract §5 maps it; no truncation and no
  client text.
- **C4 (963.6, #963 comment 7859250867): the v29 statement.** [The audit contract](twitch-management-audit-v1.md) §7
  gains "*Correction C4 …*" with the exact `CREATE TABLE subathon_twitch_management_audit` statement. Old: "no SQL
  text here" and the statement left to the implementation commit. New: the statement is contract text, and the
  K17 values are derived from it.
