# Durable rule-chain state and host recovery — draft revision 1

Task: [RULES-007 #776](https://github.com/Kernol12/subathon-bot-ai/issues/776), tier A.
Protected pin `26dc092e`. Authority: [specification](../specification.md) v0.45 §3.2
(parent/root IDs), §3.4 (one transaction, no blind replay), §6 and RULE-03 (limits,
cutoff, no duplicate rule processing), §8 and MILE-01 (immediate achievement,
sequential release), §16 restoration and OPS-04, §18 rows "Generated-event chain
reaches a configured limit" and "Server restarts during countdown/action queue",
DB-01. Upstream: the frozen #210 r3 contract
([freeze](https://github.com/Kernol12/subathon-bot-ai/issues/210#issuecomment-7066812204)),
corrections [153B/154A/155A](https://github.com/Kernol12/subathon-bot-ai/issues/210#issuecomment-7075094803)
and owner decision [130A](https://github.com/Kernol12/subathon-bot-ai/issues/210#issuecomment-7066471919).
This draft defines ownership, schema shape, limits, the recovery handoff and examples.
It contains no SQL bytes, tests or code. Open questions in §9 are not decided here.

## 1. State owners today

| Fact | Owner on main | Evidence |
| --- | --- | --- |
| Event identity, root, parent and cause of a chain event | In-memory `Context.history` of the core modeled owner; nothing durable | `core/include/subathon/core/rule_chain.hpp:47-67`, `:124-134` ("Durable state and authoritative recovery belong to RULES-007"); `core/src/rule_chain.cpp:283-292` |
| Recorded ancestry strings per plan and per hold | SQLite `subathon_plan_headers` (step 4) and `subathon_hold_causes` (step 6). Free strings: no FK between parent and event, no uniqueness of event_ref, no depth, order or cause | `server/src/sqlite_v22_catalog.cpp:968`, `:483` |
| Arrival identity of an input | SQLite `subathon_receipts` (step 2); every `PlanEvent` needs a nonzero receipt | `sqlite_v22_catalog.cpp:994`; `core/include/subathon/core/application_plan.hpp:13-23` |
| Application claim per input | SQLite `subathon_app_claims` PK(subject) and `subathon_app_operations` UNIQUE(operation_kind, receipt_id) (step 5) | `sqlite_v22_catalog.cpp:433`, `:445` |
| Per-event rule-pass claim and outcome | In memory only: a committed publication per anchor; begin refuses an acknowledged event | `core/src/rule_chain.cpp:708-722`, `:1126-1148` |
| Remaining budget and cutoff | In memory only: captured limits, admitted events and the first cutoff | `core/src/rule_chain.cpp:114-122`, `:283-292`, `:1139` |
| Unit latch on drop or uncertainty | In memory; a dropped unfinished unit latches `unresolved` | `core/src/rule_chain.cpp:582-593` |
| Restart selection | Supplied by the caller as `ModeledHistory`; RULES-005 restarts take a caller `RootSelection` | `rule_chain.hpp:135-139`; `server/include/subathon/server/rule_simulator.hpp:194-202` |
| Delayed milestone release | SQLite `subathon_milestone_groups` (step 12): `occurrence_ref`, `queue_order`, `released`, source operation | `sqlite_v22_catalog.cpp:835` |
| Authoritative host | `api_host` admits only an exact current v10 catalog; the production host is unimplemented | `server/src/api_host.cpp:1053-1063`; `server/AGENTS.md:5` |

No SQLite table holds a chain root, admission, event order or depth, rule-pass claim,
budget or cutoff. Losing the process loses them. That is the gap this task closes.

## 2. Dependency capabilities

| Capability | Status |
| --- | --- |
| Core chain operations and restoration checks (`open_chain`, `begin_*`, `reconcile_unit`) | Contracted (#210 r3), observed in `rule_chain.cpp` |
| Single writer, caller-owned work sessions, `outcome_unknown` fail-closes and never auto-reopens | Contracted ([writer transactions](writer-transactions-v1.md) WT09/WT19), observed |
| One writer per canonical path (lease) | Observed, `server/src/sqlite_writer.cpp:56-70`, `:958` |
| A fresh connection on the same file after the issuing connection closed sees exactly the committed transactions | Contracted by SQLite WAL with synchronous=FULL (DB-01, S60); recovery validation still open |
| Private compiled successor step under a stopped-writer lease | Observed for v23, `server/src/sqlite_v23_rebuild.hpp:110-128` |
| Milestone group release and skip state | Observed (steps 12, 13, 21) |
| Detecting that a store was restored from backup | Unknown. No shipped owner (see Q6) |
| Production host composition at the v24 head | Unknown. Not implemented (see Q3) |
| Provider behaviour | None relied on |

## 3. Schema successor

The protected head is v23 `exact-valuation-plan-revisions-rebuild-and-snapshots-v1`
(`server/src/v23_executor/step_data.cpp:691-698`). The successor is **v24
`rule-chain-state-v1`**, subject to Q1. It is additive: five new tables, no change
to an existing table, row or migration byte. All refs are BLOB of 1–4096 bytes, as in
the clock tables. Rows are immutable; the owner exposes no UPDATE or DELETE. FKs that
close a cycle inside one unit are DEFERRABLE INITIALLY DEFERRED.

| Table | Columns | Keys and checks |
| --- | --- | --- |
| `subathon_rule_chain_roots` | installation_ref, root_ref, normalized_occurrence_ref, admission_ref, admitted profile (maximum_depth, maximum_generated_events, active_roots, pending_events, owned_bytes), first_unit_ref | PK(installation_ref, root_ref); UNIQUE(installation_ref, normalized_occurrence_ref); UNIQUE(admission_ref). Profile integers positive and within uint32, owned_bytes within signed64; maxima at least 32/256. FK first unit |
| `subathon_rule_chain_events` | installation_ref, root_ref, event_ref, ordinal, depth, parent_ref, capture_ref, admitting unit_ref, cause_kind, named cause (rule_ref, rule_version, action_ref, action_version, position), milestone cause (source_unit_ref, occurrence_ref, occurrence_ordinal) | PK(installation_ref, root_ref, event_ref); UNIQUE(installation_ref, root_ref, ordinal). Ordinal 0 ⇔ depth 0 ⇔ parent and cause NULL ⇔ event_ref = root_ref. A child has depth = parent depth + 1, checked by the owner; FK parent within the same chain. Partial UNIQUE on the named cause with parent, and on (source_unit_ref, occurrence_ref) |
| `subathon_rule_chain_units` | installation_ref, root_ref, unit_ref, sequence, purpose (0 event_pass, 1 released_occurrences), anchor_ref, operation_scope, operation_ref, pass_format, pass_document | PK(installation_ref, root_ref, unit_ref); UNIQUE(installation_ref, root_ref, sequence), sequence from 1 without gaps. Partial UNIQUE(installation_ref, root_ref, anchor_ref) WHERE purpose=0. FK anchor event; FK operation (Q4). Pass present ⇔ purpose 0 |
| `subathon_rule_chain_occurrences` | installation_ref, root_ref, source_unit_ref, occurrence_ref, ordinal, parent_ref, unit_ref, disposition (0 admitted, 1 skipped, 2 cutoff, 3 retained_policy_exceeds_profile), event_ref, capture_ref | PK(installation_ref, root_ref, source_unit_ref, occurrence_ref); UNIQUE(…, source_unit_ref, ordinal). FK occurrence to `subathon_milestone_groups`; FK source unit (purpose 0) and recording unit (purpose 1). Disposition 0 requires the event row with the same cause |
| `subathon_rule_chain_cutoffs` | installation_ref, root_ref, last_event_ref, reason (0 depth, 1 count, 2 both), unit_ref | PK(installation_ref, root_ref): at most one cutoff per chain. FK last event and unit |

Mapping to the shipped core types, with no change to `rule_chain.hpp`:

- `ChainKey` = (installation_ref, root_ref). `RootBinding` = the ordinal-0 event row
  plus normalized_occurrence_ref. `ModeledHistory.admission` and `admitted_profile`
  come from the roots row. `blocked` is always empty on selection (decision D3).
- `AdmittedEvent` = an event row. `MilestoneOccurrence` = (source_unit_ref,
  occurrence_ref, occurrence_ordinal). Its ordinal is the zero-based rank by
  `queue_order` among the groups that the source unit's operation created.
- `Publication` = a unit row with its children (events by unit_ref, in ordinal
  order), occurrence rows by unit_ref, and the cutoff whose unit_ref it is.
  `Cutoff.root_capture` and `limits` come from the root event's capture.
- `pass_document` (format 1, at most 262144 bytes, the existing aggregate ceiling in
  `core/include/subathon/core/rule_definition.hpp:269-271`) encodes the
  `RuleCommittedPass` and the unit's ordered `NamedSuppression` list losslessly.
  The tests stage fixes its byte layout with independently written fixtures.
- Captured limits are not copied. `open_chain` derives them from the retained capture,
  so a missing capture yields `history_unavailable`, never a new budget.

### Writer, owner path and readers

The v24 step is applied by a private compiled owner that follows the v23 pattern: an
exact v23 pre-open witness, an update hold and a stopped-writer lease, one BEGIN
IMMEDIATE on the writer's owned connection, the additive statements, the projection
check and the history row. Caller manifests never carry it: the generic runner keeps
refusing manifests above v22 (`server/src/sqlite_migrations.cpp:509-516`). All chain
rows are written by one writer-owned repository that composes on the caller's work
session, in the same transaction as the unit's application effects, jobs and audit.
Recovery reads all of a chain in one read transaction on the writer's session.

Every existing reader of the catalog version, with one upgrade control each. Every
control starts from the protected v23 fixture, advances to v24 and then uses the
reader's normal entry point.

| # | Reader and marker check | At a v24 head today | Upgrade control |
| --- | --- | --- | --- |
| R1 | Writer-open recognition, sealed v22 prefix plus v23 digest and projection (`sqlite_writer.cpp:490-572`) | Refuses: history row 24 exceeds the manifest, `unsupported_version` (`server/src/sqlite_catalog_inspection.cpp:195-196`) | Opens governing at head 24. A v24 row with a changed digest refuses `catalog_mismatch` |
| R2 | Generic runner and generic advance, head must equal 22 (`sqlite_migrations.cpp:214-226`, `:509-516`) | Refuses before SQL | Unchanged: inspect and advance refuse, store bytes unchanged |
| R3 | v23 pre-open inspection (`server/src/sqlite_v23_rebuild.cpp:603-606` and its fixture access) | Refuses | Unchanged: refuses with no writes |
| R4 | Clock pre-open, v21 predecessor and exact v22 (`server/src/sqlite_clock_checkpoint.cpp:166-173`, `:229-236`) | Refuses `unsupported_version` | Unchanged: refuses with no writes |
| R5 | `verified_v22` in initial checkpoint staging (`server/src/sqlite_application_bundle.cpp:124`, `sqlite_writer.cpp:1299-1301`) | Refuses, as at v23 | Unchanged under #834: refuses with no rows |
| R6 | `verified_v23` selects the `valuation_format` column (`server/src/sqlite_application_bundle_access.cpp:194`, `server/src/sqlite_application_plans.cpp:446`, `:473`) | Exact `== 23` silently selects the pre-v23 column set | Must accept the v23 family. An exact-valuation revision written at v23 reads identically through audit, full and targeted reads after the advance |
| R7 | Seven marker readers that know only steps ≤21: milestone detail (`server/src/sqlite_milestone_detail.hpp:120-140`), interruption (`server/src/sqlite_milestone_interruption.cpp:105-118`), modifier activations (`server/src/sqlite_modifier_activations.cpp:228-241`), terminal partition with the review journal (`server/src/sqlite_terminal_partition.hpp:18-30`, `server/src/contribution_review_journal.hpp:51-60`), financial catalog (`server/src/sqlite_financial_catalog.hpp:20-35`), rate overrides (`server/src/sqlite_rate_overrides.cpp:636-650`) | Refuse, as they already do at v22 and v23 | Per reader: the same result on equal rows as at its highest accepted head. Ownership is Q2 |
| R8 | Host startup inspection, exact v10 (`api_host.cpp:1053-1063`) | Refuses | Per Q3 |

## 4. Limits

- Generation: per root, maximum depth and maximum generated events, defaults 32 and
  256 (§6, RULE-03; `rule_definition.hpp:192-196`), both positive
  (`core/src/rule_definition.cpp:420-421`). The root's capture fixes them for the
  life of the chain; later configurations never replace them (r3 G3, G9).
- Counting: every committed generated child counts, with or without matching rules.
  Root, audit, notice, repeats and refused offers do not count. The first committed
  child at depth = D or ordinal = N latches the one cutoff, reason `both` when both
  hold. The cutoff then stops generation for the whole root (r3 §3, G7).
- Profile: maxima at least 32/256 and positive ceilings (`core/src/rule_chain.cpp:53-56`).
  The runtime values are Q5. The admitted profile is retained per root.
- Rows per chain: at most N+1 event rows and N+1 event_pass units, at most one cutoff.
  Each release unit records at least one occurrence row, so release units never
  outnumber occurrence rows. Occurrence rows are bounded by the profile's
  pending_events and owned_bytes.
- Reads are preflighted against the profile before allocation. A chain that does not
  fit gives `capacity_hold`. It is never truncated into a smaller history.

## 5. Unit write sequence

One writer transaction per committed unit. In order: the roots row and the root event
row (first unit only), the unit row, the child event rows (ordinals contiguous with
the committed count), the occurrence rows, the cutoff row (first cutoff only), then
the application operation, effects, jobs, results and audit. The first cutoff also
writes one audit entry and one moderator notice job keyed by the cutoff identity.
No row from a unit survives its rollback. A rolled-back first unit leaves no
admission, so the next attempt for that occurrence is again a verified new root.
External delivery starts only from committed jobs (§3.4).

## 6. Host recovery handoff

The authoritative host composes recovery at startup before any queue turn:

1. The writer opens and recognizes v24 (R1). Owner inspection must report current.
   Otherwise the host refuses to serve and writes nothing.
2. For each roots row, select the whole chain in one read transaction and build
   `ModeledHistory`. Decode, contiguity or FK failures give `Unavailable`. A
   chain beyond the profile gives a capacity hold. Then call `open_chain`.
3. Derive pending work from committed rows only. Admitted events without an
   event_pass unit are resumed in ordinal order with `begin_event`. A released group
   (`released=1`, by `queue_order`) whose operation belongs to an event_pass unit of
   this chain and has no occurrence row is offered with `begin_occurrences` after the
   source unit is acknowledged (154A). An unreleased group stays `awaiting_release`.
4. A new root needs a durably pending intake whose normalized occurrence has neither
   a roots row nor an application operation. Only then is the selection
   `VerifiedNew`. A committed operation without a roots row gives `Unavailable`. That
   is retained facts absent: no new admission and no new budget.

Uncertain acknowledgement: a lost COMMIT or ROLLBACK acknowledgement makes the writer
`outcome_unknown` and closed. The latched unit publishes nothing. The host stops all
chain turns and restarts storage with a new writer on the same path once the lease is
released. A complete fresh selection then decides the outcome. If it holds the unit,
`reconcile_unit(committed)` returns the retained publication; nothing is requeued and
no second notice is sent. If the selection is complete and lacks the unit, the
issuing connection is closed and no restoration took place (Q6), that absence is the
known rollback (`UnitIdentity`). A fresh attempt then uses a new unit ref and repeats
every check. Absence in any other situation is not rollback evidence.

No blind replay: an event with a committed pass returns `duplicate_event` before any
mapper, authority or handler call. The partial UNIQUE on event_pass anchors protects
the same identity across restart. A rolled-back unit performed nothing, because its
jobs never committed. A known terminal occurrence returns its recorded disposition.

Delayed milestone release: achievements commit with the source unit (§8). Release is
a later milestone-owner commit. The chain then admits the occurrence in its own unit.
A crash between the two leaves a released group without an occurrence row. Recovery
offers it as a first offer, and the occurrence identity makes it idempotent.

Restoration (§16, OPS-04): after a restore, chains open but begin no unit until the
recovery decision, and new roots stay held. The detection capability is Q6.

Decisions: **D1** v24 is additive and owned by a private compiled step. **D2** chain
rows commit atomically with the unit's application effects. **D3** latches are not
persisted. A fresh process selects only committed facts, and a conflict-latched unit
is rolled back by the host (r3 G6b). **D4** captured limits come from the retained
capture, never from a copied column.

## 7. Examples

Fixtures reuse #210 r3 G1–G10 names. Limits D/N; observed depth/ordinal d/n. Each
example begins at a v24 store with the stated committed rows.

| ID | Input | Expected |
| --- | --- | --- |
| C1 · Committed restart | G3 committed through E2 (2/2 cutoff `both`), then a process restart | Open reports count 2 and cutoff (I,R), last E2, parent E1, cause (T,v1,emit-end,v1,0), limits 2/2. `begin_event(E2)` returns `duplicate_event`. No charge, row or notice |
| C2 · Pending child | Defaults. R's pass committed E1 (1/1). Crash before E1's pass | Restart resumes E1 with `begin_event`. R's effects are not repeated. Count stays 1 until E1's pass commits |
| C3 · Lost ack, committed | G6 E1 pass (+5, E2 2/2 count cutoff). COMMIT lands; acknowledgement lost | Unit `unresolved`, no publication. After the storage restart the selection holds the unit: net +5 once, E2 once, one cutoff audit, one notice |
| C4 · Lost ack, not committed | As C3, but COMMIT did not land | The fresh complete selection lacks the unit, which is known rollback. Count 1, no +5. A new unit ref commits +5 and E2 once |
| C5 · Unreadable history | A chain whose event ordinals have a gap, or whose pass document fails to decode | `Unavailable`, open gives `history_unavailable`. No begin, admission or budget |
| C6 · Retained facts absent | A v23 store advanced to v24 holds an operation for receipt K but no roots row | `Unavailable`, never `VerifiedNew`. No root, no generation, no reset count |
| C7 · New root after rollback | Pending receipt K with no operation and no roots row. Its first unit rolls back | No admission row remains. The retry is `VerifiedNew` with a fresh admission ref. Exactly one root (I,K) after commit |
| C8 · Root identity | A second root ref for the same (I, normalized occurrence) | Conflict through the UNIQUE key. A distinct occurrence opens a distinct root |
| C9 · Delayed release | G5: S and groups O1/O2 commit, D admitted; restart; O1 released | X1 (P,O1,0) admitted at depth 1, ordinal 2. O2 unreleased: no X2. After a restart X1 replays as `duplicate` |
| C10 · Crash after release | O1 `released=1` with no occurrence row at restart | Offered once as X1 after the source acknowledgement. Not offered before it (154A) |
| C11 · Skipped group | O2 skipped by its decision | Occurrence row disposition `skipped`, no event, count unchanged. Replay returns `skipped` |
| C12 · One cutoff | G7 A2 latches depth cutoff; B's offer later suppressed; restart | One cutoff row, one audit, one notice job. A later offer adds neither a row nor a notice |
| C13 · Profile reduced | G9 R admitted under 41/3 at 64/512. Restart under 40/512. New occurrence captured at 41/3 | R keeps 41/3 from its capture; its emit reports `retained_policy_exceeds_profile`. The new root gives `needs_reactivation`, no row |
| C14 · Event-pass claim | Two committing units for the same anchor E1 | The second violates the partial UNIQUE and rolls back whole. `begin_event` reports `duplicate_event` |
| C15 · Catalog | v23 fixture advanced by the private v24 owner; a v23-only binary opens the v24 store; a caller manifest with 24 steps | Upgrade controls R1–R8 hold. The v23 binary refuses `unsupported_version`. The manifest refuses `invalid_manifest` before SQL |
| C16 · Bounds | Defaults: root plus 256 children, then a 257th offer; separately a chain larger than owned_bytes | 257 event rows; the 257th is suppressed with no row. The oversized chain gives `capacity_hold`, not truncation |

## 8. Boundary

In scope: the v24 owner and tables, the writer-owned chain repository, the
recovery selector and the startup sequence of §6. Out of scope: the rule editor,
delivery workers, restoration itself (§16), and milestone groups created by target
edits or manual completion (Q8).

## 9. Open questions

1. **Catalog number.** v24 assumes no other step merges first, and only one migration
   runs at a time. A: claim v24 when the migration slot is granted and re-pin if
   another step lands first (recommended). B: reserve v24 now.
2. **Readers that refuse every head ≥22 (R7).** A: RULES-007 upgrades all seven. B: a
   separate prerequisite issue under #834 or its successor, because it blocks more than
   one task (recommended). C: defer production use of v24.
3. **Host catalog head (R8).** The shipped host accepts only v10. A: RULES-007 delivers
   the selector and startup sequence as a host-facing interface, and API-009 #294
   composes it (recommended). B: RULES-007 also moves host admission to v24.
4. **Owner level: application identity of a generated event.** Operations need a
   receipt (UNIQUE(operation_kind, receipt_id)), and children have none. A: internal
   receipts with a reserved origin, as `event-state-boundaries-v1` already lists
   non-support inputs (recommended). B: a new operation subject without a receipt
   (changes `subathon_app_operations` and its readers). C: record child effects under
   the parent's operation (breaks one operation per input). It also decides the
   operation of a release-only unit.
5. **Runtime profile.** The specification sets defaults but no maxima or ceilings.
   A: a compiled host profile. Its maxima equal the #210 fixture's 64/1024, and the
   tests stage proposes the ceilings for advisor approval (recommended). B: an
   operator-configured profile with validated bounds.
6. **Detecting restoration.** No owner tells the host that a store was restored, and
   rollback by absence depends on that. A: the restoration owner provides a durable
   restore marker, and RULES-007 holds chains when it is present (recommended). B: hold
   every chain on every startup until an operator decides.
7. **Repeated conflict.** r3 permits a fresh attempt after rollback of a
   conflict-latched unit. A: audit it and stop automatic attempts for that chain until
   restart or operator action (recommended). B: retry on the next queue turn.
8. **Edit-created groups.** Groups from target edits or manual completion have no
   chain source unit. A: they are not chain children; their roots belong to the
   milestone owners (recommended). B: attach them to the chain of the source score.

No change to money, score or time meaning is proposed. Q4 is the only proposed change
to the meaning of stored data in a merged contract.
