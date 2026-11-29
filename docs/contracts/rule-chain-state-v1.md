# Durable rule-chain state and host recovery — draft revision 2

Task: [RULES-007 #776](https://github.com/Kernol12/subathon-bot-ai/issues/776), tier A.
Protected pin `26dc092e`. Authority: [specification](../specification.md) v0.45 §3.2,
§3.4, §6 with RULE-03, §8 with MILE-01 and MILE-03 to MILE-07, §16 with OPS-02 and
OPS-04, the §18 rows "Generated-event chain reaches a configured limit" and "Server
restarts during countdown/action queue", and DB-01 with S61. Upstream sources: the
frozen #210 r3 ([freeze](https://github.com/Kernol12/subathon-bot-ai/issues/210#issuecomment-7066812204))
with corrections 153B, 154A and 155A and owner decision 130A; the successor extension
point proposed by #872 in PR #941 at `f0446bfa`. Contract only: no SQL, tests or code.

## Corrections r1→r2

1. [776.1] The step is "next free after the current head", bound at the migration slot. #872 takes v24, so this is vN ≥ v25.
2. [776.12] vN enters only via `sqlite_successor_catalog()` (one guarded entry); production gated by 609.16 and #855; §2 marks where observed.
3. [776.2] #867 routes readers R4, R5 and R7 at v22+; #776 adds only its own vN identity.
4. [776.3] RULES-007 delivers the §6 selector and startup sequence; API-009 #294 composes them; host v10 is out of scope.
5. [776.4] Children and release-only units get internal receipts with a reserved origin (§3.3); (b) is settled by [16].
6. [776.5] Compiled maxima 64/1024; a configuration above them is refused, typed, with no mutation.
7. [776.6] RULES-007 defines and reads a durable restore marker and holds chains while present; the restore owner writes it.
8. [776.7] A conflict is audited, and automatic attempts stop until restart or operator action.
9. [776.8] Groups from target edits or manual completion are not chain children; #240 owns their roots.
10. [776.9] The proof fails (§5); an additive `prepare_unit` keeps r3 unchanged.
11. [776.10] Captures are retained in the existing retained-context store (§3.2).
12. [776.11] Rollback needs a positive witness; absence is uncertain and held. Attempt rows added (§5); restore marker also holds.
13. [776.13] Durable order is the committed unit sequence; restart order, group-state mapping and startup scope in §6.
14. [R776-10] `MilestoneOccurrence.source` is the source event_pass unit ref, the ordinal its queue_order rank (§3.1); C9 uses U1 for G5's P.
15. [R776-11] Chain tables are authoritative for ancestry; plan-header and hold-cause strings are checked against them in the same transaction.
16. [776.14] An internal receipt carries the configuration and modifier context captured at the child's admission, retained and immutable like any receipt's (spec l.243, l.140, l.257, l.260); C23.
17. [Q3] A child capture never takes its own rate snapshot; a child valuing the root's money uses the root contribution's recorded valuation (l.140).
18. [776.15a] Released-group automation runs before pending children, because that is the committed unit sequence (C9).
19. [776.15b] Chains held in Review or Defer do not count in `active_roots` (RULE-03: the affected chain, not the server); own notice-only ceiling (776.16 = A, §4); C22.
20. [776.15c] An open attempt after a crash holds the chain.
21. [Q2] The operator chooses Resume or End chain, both permissioned and audited; there is no automatic choice (l.243; sibling rule l.508); §6.
22. [Q4] Re-earning after a reset runs automation only for actions not yet performed, unless an authorized replay is recorded (MILE-07, l.648); §6.

## 1. State owners today

| Fact | Owner on main | Evidence |
| --- | --- | --- |
| Chain identity, root, parent and cause | Core modeled owner, in memory | `core/include/subathon/core/rule_chain.hpp:47-67`, `:124-134`; `core/src/rule_chain.cpp:283-292` |
| Ancestry strings per plan and per hold | `subathon_plan_headers` (step 4) and `subathon_hold_causes` (step 6). The strings are unchecked | `server/src/sqlite_v22_catalog.cpp:968`, `:483` |
| Arrival identity, nonzero by DDL CHECK | `subathon_receipts` and `subathon_receipt_attempts` (step 2) | `sqlite_v22_catalog.cpp:991-994` |
| Application claim | `subathon_app_claims` PK(subject_kind, subject_id); operations UNIQUE(operation_kind, receipt_id) | `sqlite_v22_catalog.cpp:433`, `:445` |
| Rule-pass claim, budget, cutoff and latch | In memory: `Context` and the commit path | `core/src/rule_chain.cpp:283-292`, `:582-593`, `:708-722`, `:1126-1148` |
| Captured rule configuration and input | No durable owner. Only `rule_simulator*` uses them | §3.2 |
| Restart selection | Supplied by the caller | `rule_chain.hpp:135-139`; `server/include/subathon/server/rule_simulator.hpp:194-202` |
| Group release, skip and hold | Milestone groups and decisions (steps 12, 13 and 21) | `sqlite_v22_catalog.cpp:835`; `server/src/milestone_group_decisions.cpp:88-114` |
| Authoritative host | `api_host` admits exact v10 only; the production host is unimplemented | `server/src/api_host.cpp:1053-1063`; `server/AGENTS.md:5` |

## 2. Dependency capabilities

| Capability | Status, and the head or fixture where it was observed |
| --- | --- |
| Core chain operations and restoration checks | Contracted (r3). Observed in core tests, with no catalog |
| Writer reports a known rollback as `rolled_back`; `outcome_unknown` fail-closes | Contracted ([writer transactions](writer-transactions-v1.md) l.133-136, WT09). Observed in writer tests; not observed at vN |
| An acknowledged COMMIT is durable (WAL, synchronous=FULL) | Contracted by DB-01 and S61. Platform validation is open |
| A missing unacknowledged commit did not commit | **Not established** (DB-01). Never relied on |
| One writer per path | Observed on main (`server/src/sqlite_writer.cpp:56-70`, `:958`) |
| `sqlite_successor_catalog()` | Proposed (#941 `f0446bfa`), not shipped. Gated by 609.16 and #855 |
| Group release, skip, hold and stop state | Observed at heads ≤21 only (`server/src/sqlite_milestone_detail.hpp:118-140` refuses ≥22). At vN it needs #867 |
| Clock recovery at restart (§18) | Observed at v21 and v22 only (R4, R5). At vN it needs #867, #834 and #318 |
| Retained-context store | Observed on main, with no head check (`server/src/sqlite_retained_context.cpp`) |
| Rate snapshot behind a root capture's `arrival_rates` | Unknown at vN. A child capture takes none [17] |
| Restore-marker writer; reset cancellation (MILE-07) | Unknown, not shipped |
| Provider behaviour | None relied on |

## 3. Schema successor vN `rule-chain-state-v1`

vN is additive: new tables only, and no change to any existing table, row or
migration byte. Refs are BLOB of 1–4096 bytes, matching the text bound in
`core/include/subathon/core/rule_definition.hpp:269`. Rows are insert-only. FKs that
close a cycle inside one unit are DEFERRABLE INITIALLY DEFERRED. `_x` abbreviates
`subathon_rule_chain_x`, and `…` stands for (installation_ref, root_ref).

| Table | Columns | Keys and checks |
| --- | --- | --- |
| `_roots` | installation_ref, root_ref, normalized_occurrence_ref, admission_ref, admitted profile (depth, count, active_roots, pending_events, owned_bytes), first_unit_ref | PK(…); UNIQUE(installation_ref, normalized_occurrence_ref); UNIQUE(admission_ref). Profile maxima between 32/256 and 64/1024; other fields positive uint32 or int64 |
| `_events` | …, event_ref, ordinal, depth, parent_ref, capture_ref, unit_ref, cause_kind, named cause (rule_ref, rule_version, action_ref, action_version, position), milestone cause (source_unit_ref, occurrence_ref, occurrence_ordinal), receipt_id | PK(…, event_ref); UNIQUE(…, ordinal); UNIQUE(receipt_id). Ordinal 0 ⇔ depth 0 ⇔ no parent and no cause ⇔ event_ref = root_ref. The parent is in the same chain. Partial UNIQUE on the named cause with the parent, and on the milestone cause |
| `_attempts` | …, unit_ref, purpose, anchor_ref, normalized_occurrence_ref (first unit only) | PK(…, unit_ref). Committed before the unit's work (§5) |
| `_closures` | …, unit_ref, kind (0 rolled_back, 1 resumed, 2 abandoned), decision_ref | PK; FK attempt. Kind 0 only after a writer-reported rollback, with decision_ref NULL; kinds 1 and 2 need an audited operator decision [21] |
| `_units` | …, unit_ref, sequence, purpose (0 event_pass, 1 released_occurrences), anchor_ref, receipt_id, operation_scope, operation_ref, pass_format, pass_document | PK(…, unit_ref); FK attempt; UNIQUE(…, sequence) with no gaps; partial UNIQUE(…, anchor_ref) WHERE purpose=0. Pass ⇔ purpose 0. The operation is required |
| `_occurrences` | …, source_unit_ref, occurrence_ref, ordinal, parent_ref, unit_ref, disposition (0 admitted, 1 skipped, 2 cutoff, 3 retained_policy_exceeds_profile), event_ref, capture_ref | PK(…, source_unit_ref, occurrence_ref); UNIQUE(…, source_unit_ref, ordinal). FKs to the group and the units. Disposition 0 ⇔ an event row with that cause |
| `_cutoffs` | …, last_event_ref, reason (0 depth, 1 count, 2 both), unit_ref | PK(…): at most one per chain |
| `subathon_restore_markers` and `_clearances` | marker_ref; marker_ref, decision_ref | PK marker_ref; clearance FK to marker |

### 3.1 Mapping onto r3, with no change to existing declarations

`ChainKey` is (installation_ref, root_ref). `RootBinding` is the ordinal-0 event row
plus normalized_occurrence_ref. `admission` and `admitted_profile` come from the roots
row. `AdmittedEvent` is an event row. `Publication` is a unit row with its events,
occurrences and cutoff. An open attempt (§6) gives `blocked`. `pass_document` encodes
the `RuleCommittedPass` and the ordered `NamedSuppression` list losslessly; its bound
is a tests-stage proposal (§4).

`MilestoneOccurrence` is (source_unit_ref, occurrence_ref, ordinal) [14]. A unit
links exactly one operation. One operation stages its groups in one call, with
consecutive `queue_order` (`server/src/sqlite_milestone_groups.cpp:557-587`). The
ordinal i is that group's zero-based rank. The unit transaction checks that rank i
carries the milestone of the host-visible `completed_prefix[newly_completed_begin + i]`.
A mismatch is a conflict.

### 3.2 Capture retention [776.10]

Captures reuse the retained-context store. Identity is (kind, exact bytes)
([retained context](retained-context-v1.md) l.12-17). Records are immutable with no
delete (l.15, l.95), matching accounting retention (§13). Readers treat documents as
opaque or reach them only via owner link rows (`server/src/sqlite_application_bundle_access.cpp:267`;
`server/src/sqlite_reference_capture.cpp:659-672`; `server/src/sqlite_milestone_target_edits.cpp:906`;
`server/src/contribution_review_reconciliation_budget.hpp:35`).
A rule capture is stored as two records. A configuration record holds the validated
`RuleConfiguration`. A linked arrival-context record holds the facts, authors,
valuations and snapshot ref. `capture_ref` names the context record. A child capture
has no snapshot; any valuation of the root's money is the root contribution's recorded
valuation as a `RuleExplicitValuation` [17]. The tests stage fixes the document format.
A missing record gives `history_unavailable`.

### 3.3 Internal receipts [776.4]

- **Origin:** provider `subathon.internal`, the installation as source account,
  namespace `rule-chain.event` or `rule-chain.release`, the event or unit ref as ID.
  Written only through the receipt repository and its allocator
  (`server/src/sqlite_receipts.cpp:625-646`), with one attempt of disposition 0.
- **Context [16]:** `configuration_ref` and `modifier_context_ref` name the context
  captured at the child's (or release unit's) admission, as of the parent unit's
  committed state, so a modifier the parent activated for subsequent events applies.
- **(a)** Every connector and intake write path refuses the reserved provider:
  `server/src/receipt_intake.cpp:5`, `server/src/reference_intake.cpp:280`, `sqlite_receipts.cpp:777-830`,
  `server/include/subathon/server/streamelements_astro.hpp:44` (C21).
- **(c)** Child plan headers and hold causes use the child's internal receipt for their NOT NULL
  `receipt_id` and `source_receipt_id`. Existing rows keep their meaning.

(b) Every reader of `subathon_receipts` and `subathon_receipt_attempts`:

| Readers | Use | Internal receipt |
| --- | --- | --- |
| By receipt_id: `sqlite_row_values_p.hpp:159`, `sqlite_plan_reader_p.hpp:47`, `sqlite_selected_metadata_p.hpp:129-176`, `reference_intake_p.hpp:208`, `sqlite_reference_capture.cpp:710`, `:827`, `diagnostics_authority.cpp:41`, `sqlite_connector_intake_recovery.cpp:183-193`, `sqlite_receipts.cpp:225-300`, `:656` | Reached from a link that names the receipt | Correct |
| Provider-identity dedup: UNIQUE key, `reference_intake.cpp:289`, `sqlite_receipts.cpp:603-612` | Exact provider tuple | Excluded by (a) |
| Connector joins: `sqlite_connector_intake_read.cpp:67-68`, `sqlite_connector_intake_receipt.cpp:249`, `connector_intake_start.cpp:1007` | Start from intake or contribution rows | Excluded: no such row exists |
| Attempt counts: `sqlite_receipts.cpp:647-660`; managed ordinal ≤1025 | Per receipt | Correct: one attempt |
| Statistics, retention and privacy projections | None shipped | Future readers must exclude the reserved origin |
| **Modifier arrival context**: `server/src/modifier_capture.cpp:136-142`, `:259`; `server/src/modifier_stacking.cpp:62-66`; `server/src/sqlite_application_holds.cpp:739` | The receipt's `configuration_ref` and `modifier_context_ref` select the modifiers for credited time and score | Correct under [16]: the context captured at the child's admission |

### 3.4 Catalog step and readers

vN is one entry in `sqlite_successor_catalog()`, applied by the guarded advance from
an exactly authenticated predecessor head. Caller manifests above v22 stay refused
(`server/src/sqlite_migrations.cpp:509-516`). The chain repository composes on the
caller's session. Each control advances a populated store from the protected
predecessor to vN, then uses the reader's normal entry.

| # | Reader | At vN without this step | Upgrade control |
| --- | --- | --- | --- |
| R1 | Writer recognition, derived from the successor list (`sqlite_writer.cpp:490-572`) | `unsupported_version` (`server/src/sqlite_catalog_inspection.cpp:195-196`) | Recognizes vN; a changed digest gives `catalog_mismatch` |
| R2 | Generic runner (`sqlite_migrations.cpp:214-226`, `:509-516`) and `server/dev/main.cpp:134` | Refuses before SQL | Unchanged; store bytes unchanged |
| R3 | v23 pre-open (`server/src/sqlite_v23_rebuild.cpp:603-606`) | Refuses | Unchanged |
| R4, R5 | Clock pre-open (`server/src/sqlite_clock_checkpoint.cpp:166-173`, `:229-236`); `verified_v22` staging (`server/src/sqlite_application_bundle.cpp:124`) | Refuse | Routed by #867, #834 and #318; vN identity only [3] |
| R6 | `verified_v23` (`sqlite_application_bundle_access.cpp:194`, `server/src/sqlite_application_plans.cpp:446`, `:473`) | `== 23` selects the pre-v23 columns | Accepts the authenticated v23+ family; an exact-valuation revision reads the same |
| R7 | The ≤21 marker readers: milestone detail, interruption, modifier activations, terminal partition with the review journal, financial, rate overrides (`sqlite_milestone_detail.hpp:120-140` and r1 §3) | Refuse | Routed by #867; vN identity only [3]; same result on equal rows |
| R8 | Host v10 inspection (`api_host.cpp:1053-1063`) | Refuses | Out of scope [4] |

## 4. Limits

- **Generation:** per-root depth and count, defaults 32/256 (§6, RULE-03), positive
  (`core/src/rule_definition.cpp:420-421`), fixed by the root's capture.
- **Maxima:** 64/1024 [6]. `check_generation_policy` returns `exceeds_profile`
  (`rule_chain.hpp:188-189`), and the configuration owner keeps the old configuration.
- **Counting and cutoff:** as in r3 §3; the first committed child at a limit latches one cutoff.
- **Rows per chain:** N+1 event rows and N+1 event_pass units at most; one cutoff; one
  open attempt at a time (r3 single in-flight unit). Occurrence rows are bounded by
  the profile.
- **Release units:** the core accepts a release unit with no occurrence
  (`valid_occurrences`, `rule_chain.cpp:379`). The repository refuses it, and the
  tests stage covers the refusal.
- **Held chains [19]:** a chain whose only remaining work is held (Review or Defer
  groups, an open attempt, or a restore marker) is not an open context and is not in
  `active_roots`. It reopens by keyed lookup when its release or decision commits. Its
  retained bytes and pending events count against a separate held ceiling. Each upward
  crossing writes one audited notice, again after usage falls back below it (not one-shot
  per process). The ceiling enforces nothing: it refuses, delays and drops nothing, and new
  roots never consult it. A held group adds no chain row: `awaiting_release` records no
  disposition (`core/src/rule_chain.cpp:1079-1080`) and no unit begins while held.
- **For tests-stage proposal and advisor approval [6]:** the pending_events,
  owned_bytes, active_roots and held ceilings, the pass_document bound, and the
  per-chain closure-row ceiling.
- **Reads:** preflighted before allocation; an oversized chain gives `capacity_hold`, never truncation.

## 5. Unit protocol

Proof attempt: `finish_unit(committed)` still refuses after staging: capacity rolls
back (`core/src/rule_chain.cpp:1239`, `:1245`), `awaiting_named` is unresolved
(`:1224`), and a pass mismatch or `valid_pass` failure is a conflict (`:1226-1229`).
The modeled owner calls it before applying effects (`server/src/rule_simulator.cpp:999-1015`),
and the host cannot rebuild the publication without duplicating core logic. The proof fails.

Additive core operation: `prepare_unit(const Unit&, const std::optional<RuleStagedPass>&)
-> UnitResult`. It mutates nothing. It returns exactly what `finish_unit(committed)`
would return, provided no other chain operation runs and `other_usage` is unchanged;
one queue turn guarantees both. Existing signatures, callers and frozen assertions
are unchanged.

Sequence, all in one queue turn:
1. Commit the attempt row; a lost acknowledgement fail-closes the writer.
2. `prepare_unit`. A non-`Publication` result rolls back with no unit rows; a conflict is audited [8].
3. Write every row derived from the prepared `Publication` (class R776-1: pass document, child
   events and internal receipts, occurrences, cutoff, cutoff audit and notice job), with the
   operation, effects and jobs. Then COMMIT.
4. `finish_unit` with the writer outcome: `committed` returns the same `Publication`; a
   writer-reported `rolled_back` is the positive witness (closure kind 0, then
   `reconcile_unit(UnitIdentity)` for a latched unit); `outcome_unknown` stays unresolved.

Nothing is written after commit.

## 6. Host recovery handoff

Startup finishes before any queue turn:
1. vN is recognized (R1) and inspection reports current. Otherwise the host refuses
   and writes nothing.
2. If a restore marker has no clearance, every chain stays held and closed, and no root is
   admitted [7].
3. Only non-terminal chains with runnable work are opened [13]. A chain is terminal
   when it has an abandoned closure, or when every event row has its event_pass unit,
   every group of its source units has an occurrence row and no attempt is open. Held
   chains stay closed and outside `active_roots` [19].

Selection reads one chain in one read transaction into `ModeledHistory`. An attempt
with neither a unit row nor a closure row gives `blocked = unresolved`: uncertain,
never rolled back [12, 20]. Decode, contiguity or FK failures give `Unavailable`.
The operator decides [21]:
- **Resume** writes closure kind 1. The pass then runs as a fresh attempt exactly
  once, under the duplicate-processing guard (`duplicate_event`, partial UNIQUE).
- **End chain** writes closure kind 2. The attempt is abandoned, the chain becomes
  terminal, generation stops and committed effects stay.

Group states map onto `OccurrenceState` (`milestone_group_decisions.cpp:88-114`):

| Group state | `OccurrenceState` |
| --- | --- |
| `released=1` | `released` |
| Skip: choice 2, resolution 1 or refund policy 2 | `skipped` |
| Stop cancellation committed before admission (step-21 cancellations) | `skipped` |
| Reset cancellation (MILE-07, unshipped) | `skipped` |
| Review or Defer hold, or ready with `released=0` | `awaiting_release` |
| Re-earned after reset; automation already performed; no recorded authorized replay (MILE-07) [22] | `skipped` |
| Absent group row | conflict |

Restart order [13]: first the released groups that have no occurrence row, by
`queue_order`, each after its source unit's acknowledgement (154A); then the pending
event passes, by ordinal. Ordinals follow the committed unit sequence.

A new root is `VerifiedNew` only when its intake is durably pending and its
normalized occurrence has no roots row, no operation and no open attempt. An operation
without a roots row gives `Unavailable`, so no new budget is granted.

No blind replay: a committed pass gives `duplicate_event`; a rolled-back unit performed
nothing, because its jobs never committed; after a crash there is either an open attempt,
which holds, or none, and work starts only after the attempt is acknowledged.

Limitation: a store copied in by hand, outside the restore owner, is unsupported.

## 7. Examples

The r3 G1–G10 names are reused. D/N is the depth/count limit and d/n the observed
value. Every example starts from a store at vN.

| ID | Input | Expected |
| --- | --- | --- |
| C1 · Committed restart | G3/G10: E2's pass committed, with U refused by cutoff, captures CR and CE2; restart | Count 2; cutoff (I,R) with last E2, parent E1, cause (T,v1,emit-end,v1,0), 2/2 `both`. `begin_event(E2)` gives `duplicate_event`; no row and no notice |
| C2 · Pending child | R's pass committed E1 (1/1); crash before E1's attempt | E1 resumes. R's effects are not repeated |
| C3 · Lost ack, committed | G6 E1 pass: +5, and E2 at 2/2 with count cutoff. COMMIT lands; its acknowledgement is lost | Unresolved, no publication. After restart the unit row exists: +5 once, E2 once, one audit, one notice |
| C4 · Lost ack, absent | As C3, but no unit row after restart; then Resume, or End chain | The open attempt holds `unresolved`: no begin, no budget. Resume: +5 once. End chain: no +5, terminal, earlier effects kept |
| C5 · Unreadable | An ordinal gap, or an undecodable pass | `history_unavailable`; no admission |
| C6 · Facts absent | Upgraded store with an operation for receipt K and no roots row | `Unavailable`, never `VerifiedNew` |
| C7 · Known rollback | Root R_K's first unit; the writer reports `rolled_back` | Closure kind 0, no roots row. The retry is `VerifiedNew`: one root (I,R_K) |
| C8 · Root identity | A second root ref for the same (I, occurrence) | UNIQUE conflict |
| C9 · Delayed release | G5 with defaults: unit U1 commits S, O1 and O2 and admits D; O1 released; crash; restart | X1 (U1,O1,0) first, at depth 1 and ordinal 2; then D's pass, with N at ordinal 3. O2 is not released: no X2 |
| C10 · Crash after release | O1 released with no occurrence row; separately, an open release attempt | Offered once, after U1's acknowledgement. With the open attempt: held |
| C11 · Group states | O2 under Skip; under Review; stopped before admission | `skipped`, `awaiting_release`, `skipped`. No event; a replay gives the same result |
| C12 · One cutoff | G7: A2 hits the depth cutoff; B suppressed; restart | One cutoff row, one audit, one notice |
| C13 · Maxima | Activate 65/3 or 2/1025; R retained at 41/3 | `exceeds_profile`, the old configuration kept; R keeps 41/3 |
| C14 · Pass claim | The repository receives a second event_pass unit for E1 (host fault) | The partial UNIQUE fails; the whole unit rolls back |
| C15 · Catalog | Advance to vN; a predecessor binary opens it; a caller manifest above v22 | R1–R8 controls hold; `unsupported_version`; `invalid_manifest` before SQL |
| C16 · Bounds | Root plus 256 children, then a 257th; separately an oversized chain | 257 rows, the 257th suppressed; `capacity_hold` |
| C17 · Prepare | `prepare_unit` returns P; then a capacity variant; then a conflict variant | P commits and `finish_unit` returns P. Capacity: rollback, no rows. Conflict: audited, automatic attempts stop |
| C18 · 153B | A named-action capacity hold | The whole unit rolls back: no refusal, child or cutoff row. A checked retry follows once capacity is reported |
| C19 · Restore | A marker without a clearance | All chains held; no roots admitted. After clearance, §6 applies |
| C20 · OPS-02 rollback | The pre-update backup is restored after the vN advance | The restored store is recognized at its head; its marker gives C19 |
| C21 · Reserved origin | A connector receipt with provider `subathon.internal` | Refused at intake; no row |
| C22 · Startup scope | `active_roots` 1: a terminal chain, a chain held on a Review group O, and a new root; later O released; held usage then reaches its ceiling | Neither stored chain opens; the new root takes the slot. The held chain reopens when O's release commits. The ceiling emits one audit notice and refuses nothing |
| C23 · Child modifier | Root R (60 s award) activates M ×2 for subsequent contributions only and emits E1; E1's rule awards 60 s; no cap | R is credited 60000 ms (its arrival context has no M). E1's receipt carries its admission context with M: E1 is credited 120000 ms |

## 8. Boundary

In scope: vN, the chain repository, `prepare_unit`, the selector and §6. Out of scope: restoration,
marker writing, host composition [4], R4/R5/R7 routing (#867), edit/manual groups [9], editor, delivery.

## 9. Resolved questions

Q1 (child modifier context) is settled by [16], Q2 (uncertain attempts) by [21], Q3
(child rate snapshots) by [17] and Q4 (re-earning) by [22]. No question remains open.
