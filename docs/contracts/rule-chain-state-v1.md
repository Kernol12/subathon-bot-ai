# Durable rule-chain state and host recovery — draft revision 6

Task: [RULES-007 #776](https://github.com/Kernol12/subathon-bot-ai/issues/776), tier A. Protected pin `26dc092e`. Authority:
[specification](../specification.md) v0.45 §3.2, §3.4, §6 with RULE-03, §8 with MILE-01 and MILE-03 to MILE-07, §16 with OPS-02 and
OPS-04, the §18 rows "Generated-event chain reaches a configured limit" and "Server restarts during countdown/action queue", and DB-01
with S61. Upstream sources: the frozen #210 r3 ([freeze](https://github.com/Kernol12/subathon-bot-ai/issues/210#issuecomment-7066812204))
with corrections 153B, 154A and 155A and owner decision 130A; the shared successor mechanism owned by #943 (historical proposal: #872 in PR #941 at `f0446bfa`) [58].
Contract only: no SQL, tests or code.

Numbered corrections: [1]–[62] in the PR #938 description; [63] (gate G776-2) in §3.3 and §5, and [64] in §3.4, both under
776.79–776.87; [65] (730.6 and 730.9 of 1 Dec, §6 step 1 and `advance()`), [66] (1026.1, what `start()`'s `unavailable` means), [67] (1026.3, [65]'s text after RULES-008), [68] (1026.3, the recovery executable), [69] (1026.4, the authority port), [70] (1026.12, staged groups from the group owner), [71] (1026.12, the RCN1 notice document), [72] (1026.12, §3.3 Context: MCA1 and RCF1), [73] (1026.13, the readers say unavailable), [74] (1026.12, `begin_disposition`), [75] (1026.13, stopped automatic attempts), [76] (1026.13, unreadable history in Recovery review), [77] (1026.13, decision permission and audit), [78] (1026.14, withheld and undispatched jobs), [79] (1026.17, a qualified `resume`), [80] (1026.17, the causes of stopped attempts), [81] (R1026b2-2, chains the core will not open) [82] (1026.17, decision writes that do not start) [83] (T1026b2-F11, resume acts only on a current offer) and [84] (1026.24, a chain held by an unavailable group owner) in [rule-chain-state-v1-corrections.md](rule-chain-state-v1-corrections.md).

## 1. State owners today

| Fact | Owner on main | Evidence |
| --- | --- | --- |
| Chain identity, root, parent and cause | Core modeled owner, in memory | `core/include/subathon/core/rule_chain.hpp:47-67`, `:124-134`; `core/src/rule_chain.cpp:283-292` |
| Ancestry strings per plan and per hold | `subathon_plan_headers` (step 4) and `subathon_hold_causes` (step 6); unchecked | `server/src/sqlite_v22_catalog.cpp:968`, `:483` |
| Arrival identity, nonzero by DDL CHECK | `subathon_receipts` and `subathon_receipt_attempts` (step 2) | `sqlite_v22_catalog.cpp:991-994` |
| Application claim | `subathon_app_claims` PK(subject_kind, subject_id); operations UNIQUE(operation_kind, receipt_id) | `sqlite_v22_catalog.cpp:433`, `:445` |
| Rule-pass claim, budget, cutoff and latch | In memory: `Context` and the commit path | `core/src/rule_chain.cpp:283-292`, `:582-593`, `:708-722`, `:1126-1148` |
| Captured rule configuration and input | No durable owner; only `rule_simulator*` uses them | §3.2 |
| Restart selection | Supplied by the caller | `rule_chain.hpp:135-139`; `server/include/subathon/server/rule_simulator.hpp:194-202` |
| Group release, skip and hold | Milestone groups and decisions (steps 12, 13 and 21) | `sqlite_v22_catalog.cpp:835`; `server/src/milestone_group_decisions.cpp:88-114` |
| Authoritative host | `api_host` admits exact v10 only; the production host is unimplemented | `server/src/api_host.cpp:1053-1063`; `server/AGENTS.md:5` |

## 2. Dependency capabilities

| Capability | Status, and the head or fixture where it was observed |
| --- | --- |
| Core chain operations and restoration checks | Contracted (r3). Observed in core tests, with no catalog |
| Writer reports a known rollback as `rolled_back`; `outcome_unknown` fail-closes | Contracted ([writer transactions](writer-transactions-v1.md) l.133-136, WT09). Observed in writer tests; not at vN |
| An acknowledged COMMIT is durable (WAL, synchronous=FULL) | Contracted by DB-01 and S61; platform validation open |
| A missing unacknowledged commit did not commit | **Not established** (DB-01); never relied on |
| One writer per path | Observed on main (`server/src/sqlite_writer.cpp:56-70`, `:958`) |
| `sqlite_successor_catalog()` | Owned by #943 (historical proposal #941 `f0446bfa`), not shipped; gated by 609.16 and #855 [58] |
| Group release, skip, hold and stop state | Observed at heads ≤21 only (`server/src/sqlite_milestone_detail.hpp:118-140` refuses ≥22); at vN it needs #867 |
| Clock recovery at restart (§18) | Observed at v21 and v22 only (R4, R5); at vN it needs #834 and #318 |
| Rate snapshot behind a root capture's `arrival_rates` | Unknown at vN; a child capture takes none [17] |
| Pre-vN SRA1/SRC1 documents translated into a `RuleConfiguration` | Unknown; no shipped producer [47] |
| Restore-marker writer; reset cancellations and replays (MILE-07) | Unknown, not shipped; RULES-007 defines the rows |
| Ending a held delivery job | Not available: `DeliveryJobState` has no ended state (`server/include/subathon/server/delivery_jobs.hpp:22-28`); follow-up [#942](https://github.com/Kernol12/subathon-bot-ai/issues/942) [44, 58] |
| Provider behaviour | None relied on |

## 3. Schema successor vN `rule-chain-state-v1`

vN is additive: new tables only, with no change to any existing table, row or migration byte. Refs are BLOB of 1–4096 bytes
(`core/include/subathon/core/rule_definition.hpp:269`). Rows are insert-only. FKs that close a cycle inside one unit are
DEFERRABLE INITIALLY DEFERRED. `_x` is `subathon_rule_chain_x`, and `…` is (installation_ref, root_ref). **Installation-wide keys
[25]:** (installation_ref, normalized_occurrence_ref), (installation_ref, admission_ref), the global receipt_id,
(installation_ref, configuration_ref), group occurrence_ref, the operation key and marker_ref. All other refs are per chain.

| Table | Columns | Keys and checks |
| --- | --- | --- |
| `_roots` | …, normalized_occurrence_ref, admission_ref, admitted profile (depth, count, active_roots, pending_events, owned_bytes), first_unit_ref | PK(…); UNIQUE(installation_ref, normalized_occurrence_ref); UNIQUE(installation_ref, admission_ref). Profile maxima between 32/256 and 64/1024; other fields positive uint32 or int64 |
| `_events` | …, event_ref, ordinal, depth, parent_ref, capture_ref, unit_ref, cause_kind, named cause (rule_ref, rule_version, action_ref, action_version, position), milestone cause (source_unit_ref, occurrence_ref, occurrence_ordinal), receipt_id | PK(…, event_ref); UNIQUE(…, ordinal); UNIQUE(receipt_id). Ordinal 0 ⇔ depth 0 ⇔ no parent and no cause ⇔ event_ref = root_ref. FK parent in the chain; the owner checks depth = parent depth + 1 [34]. Partial UNIQUE on the named cause with the parent, and on the milestone cause |
| `_attempts` | …, unit_ref, purpose, anchor_ref; for a first unit also receipt_id and normalized_occurrence_ref | PK(…, unit_ref). FK receipt. Committed before the unit's work (§5) |
| `_closures` | …, unit_ref, kind (0 rolled_back, 1 resumed, 2 abandoned), decision_ref | PK; FK attempt. Kind 0 after a writer-reported rollback, with decision_ref NULL. Kinds 1 and 2 need an audited operator decision. Kind 2 only after a first unit commits [24, 43] |
| `_units` | …, unit_ref, sequence, purpose (0 event_pass, 1 released_occurrences), anchor_ref, receipt_id, operation_scope, operation_ref, pass_format, pass_document | PK(…, unit_ref); FK attempt; FK anchor event [34]; UNIQUE(…, sequence) with no gaps; partial UNIQUE(…, anchor_ref) WHERE purpose=0; UNIQUE(receipt_id). Pass ⇔ purpose 0. The operation is required |
| `_occurrences` | …, source_unit_ref, occurrence_ref, ordinal, parent_ref, unit_ref, disposition (0 admitted, 1 skipped, 2 cutoff, 3 retained_policy_exceeds_profile), event_ref, capture_ref | PK(…, source_unit_ref, occurrence_ref); UNIQUE(…, source_unit_ref, ordinal); UNIQUE(installation_ref, occurrence_ref). FKs group and units. Disposition 0 ⇔ an event row with that cause |
| `_cutoffs` | …, last_event_ref, reason (0 depth, 1 count, 2 both), unit_ref | PK(…); FK last event and unit [34] |
| `_configurations` | installation_ref, configuration_ref, document | PK; the same ref holds the same bytes (else conflict) |
| `_captures` | …, capture_ref, configuration_ref, document | PK(…, capture_ref); FK configuration |
| `_ends` | …, kind (0 operator, 1 capture_limit), decision_ref, unit_ref | PK(…, kind), append-only [51]. Kind 0 needs an audited decision; one decision may cover a batch [40] |
| `_cancellations`, `_replays`, `_reearnings` | …, event_ref, kind (0 applied, 1 pending, 2 void), unit_ref, decision_ref; installation_ref, milestone_ref, reset_ref, decision_ref; installation_ref, occurrence_ref, reset_ref, authorized | Audited, append-only. Cancellations: PK(…, event_ref, kind); kind 0 FKs its cancellation unit [56, 60]. Replays: PK(installation_ref, milestone_ref, reset_ref) [57]. Re-earnings: PK(installation_ref, occurrence_ref), written in the re-earned achievement's commit [62] |
| `subathon_restore_markers` and `_clearances` | marker_ref; marker_ref, decision_ref | PK marker_ref; clearance FK to marker |

### 3.1 Mapping onto r3, with no change to existing declarations

`ChainKey` is (installation_ref, root_ref). `RootBinding` is the ordinal-0 event row plus normalized_occurrence_ref. `admission`
and `admitted_profile` come from the roots row. `AdmittedEvent` is an event row. `Publication` is a unit row with its events,
occurrences and cutoff. An open attempt gives `blocked`. `pass_document` encodes the `RuleCommittedPass` and the ordered
`NamedSuppression` list losslessly; its bound is a tests-stage proposal (§4). `MilestoneOccurrence` is (source_unit_ref,
occurrence_ref, ordinal) [14]. One operation stages its groups in one call, with consecutive `queue_order`
(`server/src/sqlite_milestone_groups.cpp:557-587`). Ordinal i is the group's zero-based rank. The unit transaction checks that
rank i carries the milestone of `completed_prefix[newly_completed_begin + i]`; a mismatch is a conflict.

### 3.2 Capture tables [23]

The retained-context store caps documents at 262144 bytes (`server/include/subathon/server/sqlite_retained_context.hpp:33`), but a valid
configuration may hold 262144 string bytes plus 4096 list entries (`rule_definition.hpp:269-271`). `_configurations` holds each validated
`RuleConfiguration` once; `_captures` holds the `RuleCapturedInput` facts, authors, valuations and snapshot ref. Each document is bounded
by S + F·E (S = 262144, E = 4096, `rule_definition.hpp:269-270`; F, the codec's per-entry framing, fixed by the tests stage); larger is
`resource_limit` (C16). Missing rows give `history_unavailable`. A child capture has no snapshot [17].
A root's capture is the arrival-time RuleConfiguration resolvable for its receipt (prerequisite #944); if none resolves, the root is held as in C27 and no credit is decided on this path. [50] ([#944](https://github.com/Kernol12/subathon-bot-ai/issues/944))

### 3.3 Internal receipts [776.4]

- **Origin [25, 52]:** provider `subathon.internal`, installation as source account, namespace `rule-chain.event` or
  `rule-chain.release`; only through the receipt repository and allocator (`server/src/sqlite_receipts.cpp:625-646`), one
  attempt of disposition 0. The opaque ID is the 64-byte lowercase hex SHA-256 of the length-prefixed (namespace, root_ref,
  event_ref or unit_ref): within the 4096-byte `reference_bytes` of every receipt reader (`server/include/subathon/server/sqlite_receipts.hpp:14`,
  `sqlite_receipts.cpp:121-126`, `:603-612`). The chain row keeps the full tuple; a digest already bound to another tuple is a
  typed conflict, never an alias. Every other key derived from a chain tuple into an installation-wide field uses the same
  rule (C36). **[63]** The key is the 64-byte lowercase hex SHA-256 of the tuple's fields in the order given. The namespace
  is the first field, as its ASCII bytes with no terminator, as in [52] and 776.50. Each byte-string field is written with
  `Encode::b` (a u32 big-endian byte length, then its bytes; `contribution_review_wire.hpp:54-66`). An integer field is
  written with `Encode::u32` alone (4 raw big-endian bytes, no length prefix), as the sibling `distinct_id` writes its
  ordinal (`contribution_review_domain.hpp:44`):
  - every `_units` row's `operation_ref`: (namespace `rule-chain.operation`, root_ref, unit_ref). Worked example: root_ref
    `root-1`, unit_ref `unit-2`; input `00000014 72756c652d636861696e2e6f7065726174696f6e 00000006 726f6f742d31
    00000006 756e69742d32`; key `7e59367fb05390bc3c850f3b97da46a649b22a89279c3b9871a255d33c198c34`;
  - the cutoff notice job ref: (namespace `rule-chain.cutoff-notice`, root_ref, ordinal), where ordinal is the
    `_events.ordinal` of the cutoff's `last_event_ref`, an integer field. Worked example: root_ref `root-1`, ordinal 3;
    input `00000018 72756c652d636861696e2e6375746f66662d6e6f74696365 00000006 726f6f742d31 00000003`; key
    `27458e150565f685abbffb471d343b601b9390d36076c42ca0309aa359445861`. It is read back through the
    shipped job owner's read path, `SqliteDeliveryJobStore::lookup(DeliveryJobKey{<the cutoff unit's operation key>,
    <notice job ref>})` (`server/include/subathon/server/delivery_jobs.hpp:132`, 776.85), not through a RULES-007 read.
  - **Operation scope [63], 776.88:** every RULES-007 operation key, for a child unit, a root's first unit and the cutoff
    unit that carries the notice job, has `operation_scope` = installation_ref. This applies the existing rule that the
    operation key is installation-wide (§3, l.49-51). The framed tuples are injective, and the namespace separates the
    hash inputs of the operation, notice and [52] receipt families. A digest already bound to a different tuple is a typed
    conflict under the rule above, never an alias. The future API scope gate (#294) must not admit caller operation refs into
    the `installation_ref` scope (I776K-10, V776K-3). The installation in C12's "(I,R,3)" enters through this scope of the notice job's operation
    key. A root's first unit writes its own operation under the same derivation and reuses no intake operation: a
    `VerifiedNew` root has no operation (§6), and C6 and C20 treat an operation without a roots row as `Unavailable`.
- **Context [16, 37, 48]:** at child or release-unit admission RULES-007 retains, as of the authoritative cut of the admitting unit's queue turn (including its earlier staged effects; for a release child, the release unit's own turn, also after a restart) [53], the configuration owner's existing document for the configuration in force (SRC1 on main, `server/src/reference_capture_values.cpp:468`; retained idempotently by ref) and a new MCA1 arrival-context record linked to it (`server/src/modifier_capture_codec.cpp:13`). Each is ≤262144 bytes (`sqlite_retained_context.hpp:33`). The internal receipt, its attempt and any child hold cause reference them; their readers check role and links only (`server/src/sqlite_connector_intake_receipt.cpp:186-191`, `server/src/intake_recovery_codec.cpp:76-82`, connector paths only; `server/src/sqlite_application_holds.cpp:727-740`; `modifier_stacking.cpp:62-66`). A child operation's `app_states.configuration_ref` keeps its existing state meaning; `intake_entries` and `reference_initial_captures` are never written for children. Over the limit: a named child gets known refusal `child_capture_resource_limit`; a release refuses before `begin_occurrences` [46]; both audit and write `_ends` kind 1 (C26, C34).
- **Pre-vN roots [38, 47]:** the root capture is built at the first unit from the receipt's existing retained refs; if no `RuleConfiguration` resolves, the intake stays held in Recovery review and no credit is decided. A real translation codec is a separate configuration-owner prerequisite, needed only to support a production pre-vN store.
- **(a)** Every connector and intake write path refuses the reserved provider:
  `server/src/receipt_intake.cpp:5`, `server/src/reference_intake.cpp:280`,
  `sqlite_receipts.cpp:777-830`, `server/include/subathon/server/streamelements_astro.hpp:44` (C21).
- **(c)** Child plan headers and hold causes use the child's internal receipt for their
  NOT NULL `receipt_id` and `source_receipt_id`. Existing rows keep their meaning.

(b) Every reader of `subathon_receipts` and `subathon_receipt_attempts`:

| Readers | Use | Internal receipt |
| --- | --- | --- |
| By receipt_id: `sqlite_row_values_p.hpp:159`, `sqlite_plan_reader_p.hpp:47`, `sqlite_selected_metadata_p.hpp:129-176`, `reference_intake_p.hpp:208`, `sqlite_reference_capture.cpp:710`, `:827`, `diagnostics_authority.cpp:41`, `sqlite_connector_intake_recovery.cpp:183-193`, `sqlite_receipts.cpp:225-300`, `:656` | Reached from a link that names the receipt | Correct |
| Provider-identity dedup: UNIQUE key, `reference_intake.cpp:289`, `sqlite_receipts.cpp:603-612` | Exact provider tuple | Excluded by (a); unique across chains by [25] |
| Connector joins: `sqlite_connector_intake_read.cpp:67-68`, `sqlite_connector_intake_receipt.cpp:249`, `connector_intake_start.cpp:1007` | Start from intake or contribution rows | Excluded: no such row exists |
| Attempt counts: `sqlite_receipts.cpp:647-660`; managed ordinal ≤1025 | Per receipt | Correct: one attempt |
| Statistics, retention and privacy projections | None shipped | Future readers must exclude the reserved origin |
| Modifier arrival context: `server/src/modifier_capture.cpp:136-142`, `:259`; `server/src/modifier_stacking.cpp:62-66`; `server/src/sqlite_application_holds.cpp:739` | Selects the modifiers for credited time and score | Correct under [16] |

### 3.4 Catalog step and readers

> **2 January 2027 (#738):** the identities, routing and host admission of format 1 in this section and in §6 are history, and the
> fixture list with them. The release has this schema, and the host starts on the last release. K25 of [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md) says what holds now.

vN is one entry in `sqlite_successor_catalog()`, applied by the guarded advance from an exactly authenticated predecessor head. Caller
manifests above v22 stay refused (`server/src/sqlite_migrations.cpp:509-516`). The chain repository composes on the caller's session. Each
control advances a populated store from the protected predecessor to vN, then uses the reader's normal entry.
**[64]** vN is v25, appended by L2 on RATES-015's v24 (776.81). Routing at the RULES-007 head is this task's own (776.64):
`verified_rules007` resolves the entry at the verified head from `sqlite_successor_catalog().entries` and holds only when that
entry's ID and step digest both equal one of two named identities, the production RULES-007 literal or the rules_007 fixture vN
identity (the `verified_entry` pattern of 872.23; 776.84), and every gate that includes `verified_v24` (`routed_successor`, the plan and bundle gates) also holds at it. The R7
readers below are therefore routed by this step at vN; the fixture list and controls are K19 in
[sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md).

| # | Reader | At vN without this step | Upgrade control |
| --- | --- | --- | --- |
| R1 | Writer recognition, derived from the successor list (`sqlite_writer.cpp:490-572`) | `unsupported_version` (`server/src/sqlite_catalog_inspection.cpp:195-196`) | Recognizes vN; a changed digest gives `catalog_mismatch` |
| R2 | Generic runner (`sqlite_migrations.cpp:214-226`, `:509-516`) and `server/dev/main.cpp:134` | Refuses before SQL | Unchanged; store bytes unchanged |
| R3 | v23 pre-open (`server/src/sqlite_v23_rebuild.cpp:603-606`) | Refuses | Unchanged |
| R4, R5 | Clock pre-open (`server/src/sqlite_clock_checkpoint.cpp:166-173`, `:229-236`); `verified_v22` staging (`server/src/sqlite_application_bundle.cpp:124`) | Refuse | Routed by #834 and #318; vN identity only [3] |
| R6 | `verified_v23` (`sqlite_application_bundle_access.cpp:194`, `server/src/sqlite_application_plans.cpp:446`, `:473`) | `== 23` selects the pre-v23 columns | Accepts the authenticated v23+ family; an exact-valuation revision reads the same |
| R7 | The ≤21 marker readers: milestone detail, interruption, modifier activations, terminal partition with the review journal, financial, rate overrides (`sqlite_milestone_detail.hpp:120-140` and r1 §3) | Refuse | Routed by #867; vN identity only [3]; same result on equal rows |
| R8 | Host v10 inspection (`api_host.cpp:1053-1063`) | Refuses | Out of scope [4] |

## 4. Limits

- **Generation:** per-root depth and count, defaults 32/256 (§6, RULE-03), positive
  (`core/src/rule_definition.cpp:420-421`), fixed by the root's capture.
- **Maxima:** 64/1024 [6]. `check_generation_policy` returns `exceeds_profile` (`rule_chain.hpp:188-189`); the old configuration stays.
- **Counting and cutoff:** as in r3 §3. The first committed child at a limit latches one cutoff.
- **Rows per chain:** N+1 event rows and N+1 event_pass units at most; one cutoff; one open attempt at a time (r3
  single in-flight unit); occurrences bounded by the profile. The repository refuses a release unit with no
  occurrence, which the core would accept (`valid_occurrences`, `rule_chain.cpp:379`).
- **Held chains [19, 28]:** a chain whose only remaining work is held (Review or Defer groups, an open attempt, a
  restore marker) is not open and not in `active_roots`; it reopens by keyed lookup when its release or decision commits.
  A held group adds no row (`core/src/rule_chain.cpp:1079-1080`).
- **Notice-only ceilings [19, 27]:** held bytes and pending events, and closure rows, each have a ceiling. Each upward
  crossing writes one audited notice, again after usage falls below. They enforce nothing: no refusal, delay or drop,
  and new roots never consult them. Closure rows grow by one per automatic attempt: after a conflict at most one per
  restart or operator action (776.7); a 153B retry only after the owner reports capacity. An action owner's
  `RulePassFailure::numeric_hold` follows the writer rollback policy. It gets one automatic retry, then
  `automatic_attempts_stopped` (cause `writer_rollback`) until Resume (advisor 1121.2), with one exception (#1783,
  revision 6). If a pause at application stopped a previously eligible phase-2 intake first unit, the end of the last
  pause reason wakes intake. At the next unpaused turn, release those stops in receipt order for one further attempt each
  under the original rules and current checks. A new pause can hold them again. Keep prior closures. This makes no operator
  decision. Every way in which the last pause reason ends gives this signal; a later producer, such as a scheduled end,
  must give it too (C44–C48).
- **Tests-stage proposals [6]:** the pending_events, owned_bytes, active_roots, held and closure ceilings, F and the pass bound.
- **Reads:** preflighted before allocation. An oversized chain gives `capacity_hold` and is never truncated.

## 5. Unit protocol

The proof fails: `finish_unit(committed)` still refuses after staging. Capacity rolls back (`core/src/rule_chain.cpp:1239`,
`:1245`), `awaiting_named` is unresolved (`:1224`), and a pass mismatch or `valid_pass` gives conflict (`:1226-1229`). The
modeled owner calls it before effects (`server/src/rule_simulator.cpp:999-1015`); the host cannot rebuild the publication
without duplicating core logic. Additive: `prepare_unit(const Unit&, const std::optional<RuleStagedPass>&) -> UnitResult`
mutates nothing and returns what `finish_unit(committed)` returns for the same unit and the same staged pass, which the host
passes to both [27]. That holds while no other chain operation runs and `other_usage` is unchanged, which one queue turn
guarantees. Existing signatures, callers and frozen assertions are unchanged. In one queue turn:

1. Commit the attempt row.
2. Run `prepare_unit`. If it returns anything but a `Publication`, ROLLBACK the work; a further transaction writes
   closure kind 0 and, for a conflict, the audit [8]. If that transaction is lost, the attempt stays open (C17).
3. Write all rows derived from the `Publication` (pass document, children with internal receipts, occurrences, cutoff,
   cutoff audit, and the notice job keyed by the digest [52, 63] of the stable cutoff identity, chain and last-child ordinal [34]) with the
   operation, effects and jobs; then COMMIT. Before it, `MilestonePort::stage()` records the milestones that an event pass
   reached, also in the first pass of an accepted contribution (#1771, revision 5;
   [application origin](sqlite-milestone-target-edits-v1.md)). `staged()` and `uncertified_roots()` leave out exactly the groups
   named `rule-chain.achieved:<operation_ref>:<track position>` of their own operation that are released and have no action.
   Every other group counts as before. The result of the unit stays `rule-chain.unit-result.v1` with an empty document.
4. Run `finish_unit` with the writer outcome. `committed` returns the same `Publication`. A writer-reported `rolled_back` is the positive
   witness [54]: call `finish_unit(rolled_back)` and write closure kind 0 in its own transaction. Call `reconcile_unit(UnitIdentity)`
   only if `finish_unit` returned a latch (`Unresolved` or `Conflict`); after `RolledBack` the core has cleared the unit
   (`core/src/rule_chain.cpp:1206-1208`, `:1120-1124`) and reconciliation would give `Conflict` (`:1257-1258`). This applies to
   step 2's ROLLBACK and to first passes, later passes and release units (C7, C17). On `outcome_unknown` the writer fail-closes: the host stops all
   chain turns and the unit stays unresolved until a process restart with a new writer runs §6 [34]. Nothing is written after commit.

## 6. Host recovery handoff

Startup finishes before any queue turn:
1. The verified head is in the exact set `verified_rules007 || verified_v26` and is the successor list's last entry
   [65]. Otherwise the host refuses (`unsupported_version`) and writes nothing. Each later step appends its own witness.
2. A restore marker without a clearance holds generation and outbound dispatch in every chain [29]. Intake and
   each root's first unit (its own credit) continue; children are admitted but not run (C19). Recovery review lists
   the held chains and their pending work; after clearance they run once, in committed unit order [36].
3. Only non-terminal chains with runnable work are opened [13]. A chain is terminal when it has an `_ends` kind 0 row, or when every event
   has its pass unit or a cancellation, no attempt is open, and every group of its source units has an occurrence row (the groups that §5
   step 3 leaves out do not count; not required with an `_ends` row) [45]. Held chains stay closed [19]. Open first-unit
   attempts are also selected by receipt, with no roots row [24].

Selection reads one chain in one read transaction into `ModeledHistory`. An attempt with no unit row and no closure row gives
`blocked = unresolved`: uncertain, never rolled back [12, 20]. Decode, contiguity or FK failures give `Unavailable`. The operator
decides; every decision is permissioned and audited (C4, C24). **Resume** (kind 1; not offered under a pending reset cancellation [60]) runs the pass once as a fresh attempt under the
duplicate guard. **End chain** (kind 2 plus an `_ends` kind 0 row), only after the first unit has committed, makes the chain
terminal and keeps committed effects [21]; Recovery review can also end held chains, singly or in a batch [40]. A first-unit
attempt offers only Resume, or stays held and listed in Recovery review [43].

Group states onto `OccurrenceState` (`milestone_group_decisions.cpp:88-114`):

| Group state | `OccurrenceState` |
| --- | --- |
| `released=1`, without a stop cancellation committed before admission [32] | `released` |
| Skip (choice 2, resolution 1 or refund policy 2); a stop cancellation before admission (step 21); reset cancellation (MILE-07) | `skipped` |
| Review or Defer hold, or ready with `released=0` | `awaiting_release` |
| Re-earned after a reset [22, 33, 42, 57]: an earlier occurrence for the same `milestone_ref` has a committed pass with ≥1 accepted action, and no `_replays` row for this milestone and reset when the re-earned occurrence is evaluated. A cancelled or action-less earlier occurrence does not count. The replay cutoff is the re-earned achievement's commit [62]: that transaction writes `_reearnings` with `authorized` = whether the replay row had already committed, and projection reads only that pin. A replay row after the achievement commit, before or after the skip row, has no effect and is audited; a later wish is an ordinary manual action. Limitation: a partly performed occurrence is skipped whole | `skipped` |
| An admitted occurrence child of a reset milestone without a committed pass (l.282) | cancelled [56]: the reset transaction writes an attempt, a cancellation `_units` row and a `_cancellations` row. The unit's pass lists every rule the child's capture selects, each with `RuleStop{0, handler_refusal, "reset_cancelled"}` (accepted empty and no stop for a zero-action rule). This uses only the r3 types `RuleCommittedPass` and `RuleStop`; `valid_pass` accepts it (`core/src/rule_chain.cpp:244-251`); the frozen `G10RetainedHistoryRestoresExactCutoffAndFinishedClaims` (`tests/acceptance/rules_004/generation_tests.cpp:183-200`, `:254-270`) restores a pass made only of a position-0 `handler_refusal` stop as a finished claim. Core then counts the event as passed (`rule_chain.cpp:561`), so it neither runs nor holds capacity (C38). An open chain's retained view is replaced by reopening from the durable selection after the reset commits and before its next turn, so live capacity and duplicate checks see the cancellation at once [61] (C38b) |
| An admitted event of a reset milestone whose attempt is open (no unit, no closure) [60] | pending: `_cancellations` kind 1, no cancellation pass, so `check_history` sees only the blocked unit (`rule_chain.cpp:544-555`). A commit witness (its unit row) voids it (kind 2), keeping the pass and its effects (l.282). A rollback witness (closure kind 0) applies it (cancellation unit and kind 0). With no witness, Recovery review offers only "apply the reset cancellation", which writes closure kind 2, the cancellation unit and kind 0 in one transaction; Resume is not offered (C40-C43) |
| Absent group row | conflict |

Restart order [18, 55]: groups without an occurrence row that are released or terminally skipped (Skip with `released=0`, a stop
or reset cancellation), by `queue_order`, each after its source unit's acknowledgement (154A); then pending event passes, by
ordinal. A skipped group is projected through `offer_occurrence_child(skipped)` in a release unit (C37).

A new root is `VerifiedNew` only when its intake is pending and its normalized occurrence has no roots row, no
operation and no open attempt. An operation without a roots row gives `Unavailable`, so no new budget is granted.
A root's capture is the arrival-time RuleConfiguration resolvable for its receipt (prerequisite #944); if none resolves, the root is held as in C27 and no credit is decided on this path. [50] ([#944](https://github.com/Kernol12/subathon-bot-ai/issues/944))

No blind replay: a committed pass gives `duplicate_event`. A rolled-back unit performed nothing, because its jobs never committed.
Work starts only after its attempt is acknowledged. A store copied in by hand, outside the restore owner, is unsupported.

## 7. Examples

r3 G1–G10 names are reused; D/N is the limit and d/n the observed value. Each example starts at vN.

| ID | Input | Expected |
| --- | --- | --- |
| C1 · Committed restart | G3/G10: E2's pass committed, with U refused by cutoff, captures CR and CE2; restart | Count 2; cutoff (I,R) with last E2, parent E1, cause (T,v1,emit-end,v1,0), 2/2 `both`. `begin_event(E2)` gives `duplicate_event`; no row, no notice |
| C2 · Pending child | R's pass committed E1 (1/1); crash before E1's attempt | E1 resumes; R's effects are not repeated |
| C3 · Lost ack, committed | G6 E1 pass: +5, and E2 at 2/2 with count cutoff. COMMIT lands; the acknowledgement is lost | Unresolved; chain turns stop. After restart the unit row exists: +5 once, E2 once, one audit, one notice |
| C4 · Lost ack, absent | As C3, with no unit row after restart; then Resume, or End chain | `unresolved` holds: no begin, no budget. Resume: +5 once. End chain: no +5, terminal, earlier effects kept |
| C5 · Unreadable | An ordinal gap, an undecodable pass, or a missing capture row | `history_unavailable`; no admission |
| C6 · Facts absent | Store with an operation for receipt K and no roots row | `Unavailable`, never `VerifiedNew` |
| C7 · Known rollback | Root R_K's first unit; the writer reports `rolled_back`; separately a later pass and a release unit | `finish_unit(rolled_back)` returns `RolledBack`; no `reconcile_unit`; closure kind 0; no roots row. The retry is `VerifiedNew`: one root (I,R_K). Same core result for the later pass and the release unit |
| C8 · Root identity | A second root ref for the same (I, occurrence) | UNIQUE conflict |
| C9 · Delayed release | G5 with defaults: U1 commits S, O1 and O2 and admits D; O1 released; crash; restart | X1 (U1,O1,0) first, at depth 1, ordinal 2; then D's pass, N at ordinal 3. O2 unreleased: no X2 |
| C10 · Crash after release | O1 released, no occurrence row; separately, an open release attempt | Offered once, after U1's acknowledgement; with the open attempt, held |
| C11 · Group states | O2 under Skip; Review; released, then stopped before admission; re-earned M1 after X1 committed a pass with at least one accepted action [59] | `skipped`, `awaiting_release`, `skipped`, `skipped`; no event; a replay gives the same result |
| C12 · One cutoff | G7: A2 hits the depth cutoff; B suppressed; restart | One cutoff row, one audit, one notice keyed (I,R,3) |
| C13 · Maxima | Activate 65/3 or 2/1025; R retained at 41/3 | `exceeds_profile`, old configuration kept; R keeps 41/3 |
| C14 · Pass claim | The repository receives a second event_pass unit for E1 (host fault) | The partial UNIQUE fails; the whole unit rolls back |
| C15 · Catalog | Advance to vN; a predecessor binary opens it; a caller manifest above v22 | R1–R8 controls hold; `unsupported_version`; `invalid_manifest` before SQL |
| C16 · Bounds | Root plus 256 children, then a 257th; an oversized chain; a capture over S + F·E | 257 rows, the 257th suppressed; `capacity_hold`; `resource_limit` |
| C17 · Prepare | `prepare_unit` returns P; a capacity variant; a conflict variant; a crash before the closure commit | P commits and `finish_unit` gets the same staged pass and returns P. Capacity: ROLLBACK, then closure kind 0. Conflict: closure plus audit, automatic attempts stop. Crash: open attempt, operator decides |
| C18 · 153B | A named-action capacity hold | Whole unit rolled back; closure kind 0; no refusal, child or cutoff row. One retry after capacity is reported |
| C19 · Restore | A marker without a clearance; a new receipt arrives; existing chain R has a pending child | The new root's first unit commits its credit and admits children without running them. R's child pass and all job dispatch wait. After clearance, §6 applies |
| C20 · OPS-02 rollback | The pre-update backup at the predecessor head is restored after the vN advance; later the store is advanced again | Chain rows and operations after the update are lost. After the re-advance, receipts that have operations give C6; pending intakes give `VerifiedNew` |
| C21 · Reserved origin | A connector receipt with provider `subathon.internal` | Refused at intake; no row |
| C22 · Startup scope | `active_roots` 1: a terminal chain, a chain held on Review group O, and a new root; O released while the new root is open; then the new root becomes terminal | Neither stored chain opens; the new root takes the slot. The held chain's reopen gets `capacity_hold` and succeeds on retry after the slot frees. A ceiling crossing gives one notice and refuses nothing |
| C23 · Child modifier | Root R (60 s award) activates M ×2 for subsequent events and emits E1; E1's rule awards 60 s; no cap | R credited 60000 ms (its arrival context has no M). E1's receipt carries its admission context with M: 120000 ms |
| C24 · First-unit crash | Receipt K's first attempt open, no roots row; restart | Selected by receipt; held and listed in Recovery review; not `VerifiedNew`; no credit decided; End chain not offered |
| C28 · First-unit resume | C24, then Resume; then a second Resume of the same attempt | First: closure kind 1, credit applied once, one root. Second: duplicate guard, no second credit or root |
| C25 · Restore then clearance | Marker without clearance; receipt K arrives, root R_K credits 60 s and emits E1 and E2 with a chat job; then Recovery review clears the marker | Before clearance: R_K credited 60000 ms once, E1 and E2 present but inert, no job dispatched, both listed in Recovery review. After clearance: E1 then E2 run once each, in committed unit order, and the job dispatches once |
| C26 · Capture limit | E1's admission context would exceed 262144 bytes | Known refusal, audit, `_ends` kind 1: no further named offer and no release unit; no E1 row; admitted children still run; the server and other roots continue |
| C27 · Pre-vN intake | Intake pending from before vN, whose retained refs are SRA1/SRC1; first unit after the advance | No `RuleConfiguration` resolves: held and listed in Recovery review, no credit decided, no root [47] |
| C29 · Admitted, not passed | X1 admitted, reset before its pass; M1 re-earned | X1 cancelled; the new occurrence is admitted and runs once |
| C30 · Replay authorized | X1's pass accepted 1 of 2 actions; reset with a `_replays` row; M1 re-earned | Admitted and run once [57] |
| C30b · Replay too late | As C30, but the reset has no replay; M1 re-earned (pin `authorized` 0); a `_replays` row then commits (a) before the delayed projection, or (b) after the skip row | Skipped in both; each late row has no effect and is audited [57, 62] |
| C31 · Batch end | Two held chains ended in one Recovery review decision | Two `_ends` rows with one decision ref; both terminal; effects kept |
| C32 · Fully cancelled | Reset cancels O1 unstarted (skipped, no child); M1 re-earned | The new occurrence is admitted and runs once |
| C33 · Stop, then restart | C26 with E2 admitted but not passed; one run continues, a second restarts first | Both runs pass E2 once with equal credit; the chain is terminal only after E2's pass [45] |
| C34 · Over-limit release | O1 released; X1's admission context would exceed 262144 bytes | No release unit begins; `_ends` kind 1 in its own transaction with an audit; no occurrence row [46] |
| C35 · Two ends | C26's chain with an `_ends` kind 1 row, not yet terminal; then operator End chain | Two `_ends` rows (kinds 1 and 0), both kept in the audit; the chain is terminal [51] |
| C36 · Bounded identity | Root ref of 4096 bytes, child ref of 4096 bytes | Opaque ID of 64 bytes; it round-trips through the receipt readers; a digest bound to another tuple gives a typed conflict [52] |
| C37 · Skip before projection | O1 skipped by its decision; crash before its occurrence row | At restart the skip is selected and projected once: `skipped` row, no event; the chain reaches terminal [55] |
| C38 · Cancelled sibling | Pending ceiling 2: X1 cancelled at reset, runnable E1 offers a named child | Reopen counts X1 as passed; E1's offer is not `capacity_hold`; E1's credit commits [56] |
| C38b · Cancelled, no restart | As C38 with the chain open and no restart | After the reset commits the view is reopened before E1's turn: `begin_event(X1)` gives `duplicate_event`, E1's offer is not `capacity_hold`, E1's credit commits [61] |
| C39 · Expired before release | ×2 active at U1's commit, expires before O1's release unit admits X1; X1's rule awards 60 s | X1 is credited 60000 ms; also after a restart before the release [53] |
| C40 · Reset over open attempt | X1's attempt open after a crash; X2 admitted, not passed; reset M1 and M2 | X1 pending (kind 1), X2 cancelled; `open_chain` succeeds with no conflict; other X1-chain units wait (`in_flight_hold`) until X1 resolves; other chains proceed [60] |
| C41 · Pending, commit witness | C40, X1's unit row is present after restart | Kind 2 void; X1's pass and effects kept [60] |
| C42 · Pending, rollback witness | C40, closure kind 0 for X1's attempt | Cancellation unit and kind 0; X1 never runs [60] |
| C43 · Pending, no witness | C40 with neither; then the operator applies the cancellation | Held, Resume not offered; after the decision closure kind 2, cancellation unit and kind 0; the chain proceeds [60] |
| C44 · Pause before the credit | Receipts 1, 2 and 3 captured while the timer runs (phase 2, +5000 ms each, 80000 ms left); a pause stops each after U1 and U2; the last pause reason ends | No restart and no decision: U3 of each commits in receipt order, 85000, 90000, 95000 ms; one claim and one effect each; the kind 0 closures stay |
| C45 · Second pause | As C44 with receipt 1, but a new pause begins before the next turn; later it ends too | During the second pause still stopped at 80000 ms with two closures; then U3 commits once, 85000 ms |
| C46 · Restart while paused | As C44 with receipt 1; restart during the pause; the pause ends | The new host closes U3 and U4 and stops again; then U5 commits once, 85000 ms |
| C47 · Another cause | Receipt 1's award overflows int64 while the timer runs, so it stops after U1 and U2; then a pause begins and ends | Still stopped until Resume; no further attempt |
| C48 · Received during the pause | Receipt 1 arrives during the pause (phase 3); the pause ends | Still waits for its review; no attempt and no credit |

## 8. Boundary and questions

In scope: vN, the chain repository, `prepare_unit`, the selector and §6. Out of scope: restoration, marker writing, host composition [4],
R4/R5/R7 routing, edit and manual groups [9], the editor and delivery. Q1 is settled by [16], Q2 by [21] and [24], Q3 by [17] and Q4 by
[22], [33] and [42]. Q5, the first-unit operator choice, is settled by [43]. Ending a single held job is a follow-up [44].
