# #832 event announcement management storage, logical contract v1

Tier A, contract stage C1 under advisor decision 832.34. This is the "separate
logical storage contract" that
[event-announcement-management-v1.md](event-announcement-management-v1.md)
(the trace, sha256 `a5095c52…943e1b`) names as a gate at l.189–190. It states
records, ordering and outcomes only. It contains no SQL, table DDL, codec or
migration. Those are C2 ("independently reviewed unbound SQL", trace l.189–190)
and the migration (S10). Traced main is `3887b432`; cites below give the line at
that commit and at C0 `8561d59a` where they differ.

## S0 · Boundaries

- **#832 owns** the durable operation-ID journal, the durable Cancel and Resume
  effect, its audit record, the durable Hold, and the proof of fresh
  initialization for event announcement management (trace l.168–190, l.268–275).
- **#294 keeps** Host registration, the issuer of the owner-observation
  reference, routing, registration of the three operation keys in the product
  catalog (trace l.191–202) and the real owner-turn adapter (trace l.203–208).
  This contract uses them only as inputs.
- **The merged component** (#905, `AnnouncementManagement` in
  `server/src/event_announcement_producer.hpp:164`) stays the checked in-memory
  transition. Its `applied` certifies the serialized producer effect and gives no
  durable credit (trace l.220). Its legacy void entry points stay unchanged.
- **Retained arrivals** and public presentation restart stay with their existing
  owners (trace l.209–210). After process loss they supply the arrivals that
  `Producer::restart` takes (`event_announcement_producer.hpp:92` at `3887b432`,
  `:108` at C0). This contract adds no second copy of the queue.
- The milestone interruption journal is a precedent, not storage for these
  commands (trace l.168–172). Its form is followed where 832.2 points to it.

## S1 · Logical records

| Record | Logical content | Lifetime |
| --- | --- | --- |
| L1 operation entry | Key: installation and operation ID. Bound: command kind (cancel or resume), the canonical exact intent (S2), the echoed owner-observation reference, actor and authority custody (the authority decision reference the grants were evaluated under), and the retained result. | Written once, only with an applied effect. Never rewritten. |
| L2 effect | Cancel: the exact removed head identity and the Hold result (new Hold with its reference, same Hold kept, or Hold cleared). Resume: the exact Hold reference cleared. Bound to its L1 entry. | Written in the same unit as L1. |
| L3 audit | Installation, operation key (`event.announcement.management.cancel` or `.resume`, trace l.196–198), operation ID, actor and authority custody, target (head identity or Hold reference), after-cancel choice, and the applied outcome. Non-secret references only. | Written in the same unit as L1. |
| L4 Hold state | Per installation: no Hold, or the exact current Hold reference. Changed only by an L2 effect. | Current value; L2 keeps the history. |
| L5 initialization proof | Per installation: the committed fact that announcement management began empty with no Hold. | Written once at first start or new installation. |

Only an applied command writes. A refusal, an unavailable result, a stale result
and a conflict write no record of any kind (trace l.253–256: refuse "before …
journal lookup or write"; the sibling writes its journal only on the committed
path, `sqlite_milestone_interruption.cpp:1073`, `:1135`, `:1270` at C0). So an operation ID is
"used" exactly when an L1 entry exists, and a used ID always has its L2 and L3.

## S2 · Operation ID and canonical intent

- An operation ID is scoped to the installation, as in the sibling journal key
  (installation, track, operation). Its exact intent is:
  - Cancel: the exact expected head `EventAnnouncementAction`, and the
    after-cancel choice. Omission means hold (trace l.58), so omitted and explicit
    hold are the same intent.
  - Resume: the exact expected Hold reference, and either the exact expected next
    action or the explicit empty queue (trace l.59–60).
  - Both: the command kind and the echoed owner-observation reference (trace l.56).
- A retry is exact when its kind and every intent field above are equal to the
  bound ones. Any difference is a changed intent (trace l.109–110, l.179, l.216).
- Actor and authority custody are recorded, not compared for exactness. A replay
  discloses the retained result only when the current disclosure authority
  qualifies the retained custody, following the sibling's
  `CommandAuthority::discloses_retained`
  (`sqlite_milestone_interruption.hpp`, used at `.cpp:739` at C0).

## S3 · Order of a durable command

One serialized owner turn evaluates these steps in order. The first step that
decides ends the command.

1. **Owner and turn.** The trusted current installation owner and an admitted
   owner turn exist. Otherwise Unavailable (trace l.160; closing C6-N3).
2. **Authority.** Command grant and `management.read` for that installation, in
   that turn (trace l.248–256). Known denial gives Denied (component refused),
   unestablished gives Unavailable, with no head, Hold or retained detail. Mixed
   results use the merged component's precedence: any unestablished grant gives
   Unavailable before a known denial
   (`event_announcement_producer.cpp:350–362` at C0; C6-N2).
3. **Shape.** A malformed command gives InvalidInput (refused), after authority
   (trace l.277–279).
4. **Journal lookup** by installation and operation ID (trace l.175–183):
   - read cannot be completed: Unavailable. It cannot establish an unused ID;
   - used and exact: replay the retained result (S4);
   - used and changed: Conflict, before any owner effect (trace l.216);
   - used, but its L2, L3 or retained result cannot be proved: Unavailable, and no
     second effect (trace l.181–183, l.218);
   - unused in a complete journal: continue as a fresh command (trace l.217).
5. **Fresh checks** as in the trace, l.290–292: owner-observation reference
   (Stale), exact head or Hold and next head (Stale), Cancel start facts
   (Unavailable), eligibility (Stale), Hold reference issuance (Unavailable).
6. **One writer unit** (S5) stages L1, L2, L3 and the L4 change, then commits.
7. **Publish** only from the unit's terminal outcome (S5, S6).

## S4 · Replay

An exact used ID returns the retained result bytes. It does not re-derive state,
call the producer, or write L2 or L3 again (trace l.126, l.177–179). It still
requires step 2 in the current turn (trace l.251–253) and S2's retained
disclosure check. If that check fails, the result is Denied with no detail. A
replay also needs a complete journal read (step 4).

## S5 · One writer unit and known rollback

- L1, L2, L3 and the L4 change commit together in one writer unit, or none of
  them does (trace l.185–186). The unit is one `enqueue_work` item with one
  transaction attempt (writer-transactions-v1, "One transaction attempt").
- Commit success is the writer's confirmed `committed` outcome. Neither checked
  admission nor the legacy `ManagementCommit::committed` flag supplies it (trace
  l.71–73, l.222–227).
- **Known rollback** (`rolled_back`, `not_started`, or a known-uncommitted error
  in the writer's outcome matrix) leaves no L1, L2, L3 or L4 change. The
  producer's queue and Hold stay as they were before the command, so no
  uncredited effect remains in memory. The command is not applied, reports
  Unavailable, and its ID stays unused (trace l.128, l.187).
- If the audit (L3) or any other part cannot be staged, the unit rolls back. It
  never commits the effect without its audit (trace l.219).
- How the owner keeps the producer from running ahead of the commit (for example,
  applying the checked transition only after a confirmed commit, in the same
  owner turn) is an implementation choice. The observable rule is the one above.
- After a confirmed commit, the producer state equals the committed L2 and L4.
  An applied Continue then advances in the same turn when qualified (trace
  l.80–81). A Resume clears the Hold even without elapsed and starts nothing
  until a qualified turn (trace l.76–79, l.127).

## S6 · Unknown acknowledgement and exact readback

- If the unit's outcome is `outcome_unknown`, the effect may already be
  committed (trace l.129). The owner publishes no success and no failure for the
  command. It treats management as Unavailable and blocks progression and
  management mutation for that installation until readback decides (trace
  l.187–188, l.272–273).
- The writer fail-closes on `outcome_unknown` (writer-transactions-v1,
  "Completion outcome matrix"). Readback therefore runs only on a writer that the
  storage recovery owner has admitted again. Until then the fence stays.
- **Exact readback** is keyed by installation and operation ID and returns one
  of:
  - **applied**: L1 with its L2, L3 and retained result, proved as one unit. The
    owner adopts L2 and L4 and publishes the retained result. No second effect or
    audit is written (trace l.215);
  - **absent**: no L1 entry, authoritative only after the writer resolved the
    unit. The original command is not applied; the ID is unused and an exact
    retry runs as a fresh command (S3);
  - **unavailable**: anything else, including a partial unit. The fence stays and
    nothing is published.
- An exact retry that arrives while the fence stands is Unavailable after step 2.

## S7 · Process loss and fresh initialization

- In-place restart keeps the live owner and its Hold (trace l.132–145). It is not
  process loss and needs no readback.
- After process loss, a fresh owner restores an installation only from an exact
  committed read of its L4 and L5 together with the retained arrivals from their
  owner (S0). A head removed by a committed L2 is never restored.
- **Authenticated recovery** means that exact committed read, completed on an
  admitted writer or reader for that installation. Without it, an authorized
  management read reports Unavailable. It claims neither a Hold nor an empty
  queue, and progression and management mutation stay blocked (trace
  l.270–273, l.282; advisor 832.7 B1).
- **Known fresh initialization** needs L5 and no L4 Hold. Management then starts
  empty with no Hold, and no speculative recovery Hold is created (trace
  l.273–274, l.283). The absence of records is not proof of fresh initialization.
- Recovered state adopts the exact stored Hold reference. Requests that echo a
  pre-loss owner-observation reference are Stale when #294 issues a different
  reference to the new owner (trace l.286–289).

## S8 · Fresh authentication (closing finding C6-N5)

Cancel and Resume are audited (L3; spec l.349) and need no fresh authentication.

- Spec l.347 names the changes that require fresh authentication: ownership,
  login-method and recovery-setting changes. Decision AUTH-05 (spec l.883) records
  fresh authentication "for sensitive account changes". Spec l.353 and l.685
  define what counts as fresh. Cancel and Resume are none of these changes.
- The milestone sibling's Stop and Resume admission has no freshness gate
  (`sqlite_milestone_interruption.cpp:1180–1188` at `3887b432`, `:1302–1311` at
  C0). The merged timer-commands contract reads the specification the same way
  (http-api-timer-commands-v1.md:32–34).
- The trace's "sensitive-operation audit record" (l.186) names the audit, not a
  freshness requirement. The commands still need a valid session and both
  current grants at execution (spec l.348; trace l.248–256).

## S9 · Trace row map

| Trace row | Clause | Example |
| --- | --- | --- |
| l.126 exact replay after applied command | S3 step 4, S4 | E01 |
| l.127 exact Resume with no elapsed sample | S5 last item | E08 |
| l.128 known rollback | S5 | E05 |
| l.129 unknown commit acknowledgement | S6 | E06 |
| l.215 replay after lost acknowledgement and confirmed readback | S6 applied, S4 | E07 |
| l.216 same ID with changed after-cancel choice | S2, S3 step 4 | E02 |
| l.217 authenticated unused ID, complete journal | S3 step 4 | E03 |
| l.218 used ID with missing retained result | S3 step 4 | E04 |
| l.219 audit cannot be staged | S5 | E09 |
| l.220 component-only typed result | S0 | E14 |

## Examples

"Both grants" means command grant and `management.read`, current in the turn.
"Basis" means the exact head, Hold and owner-observation reference checks of S3
step 5. Head H1, Hold reference K1, operation IDs O1, O2.

| ID | Inputs | Outcome | Storage effect | Audit | Cite |
| --- | --- | --- | --- | --- | --- |
| E01 | O1 Cancel H1 hold applied and committed. Exact retry of O1, both grants | Retained result replayed; no producer call | None | None added | S4; trace l.126 |
| E02 | O1 committed as Cancel H1 hold. Retry O1 as Cancel H1 continue_queue | Conflict before owner effect | None | None | S2, S3.4; l.216 |
| E03 | O2 unused, journal read complete, both grants, basis holds | Applied | L1, L2 (H1 removed, new Hold), L4 | One L3 | S3, S5; l.217 |
| E04 | O1 has L1 but its retained result cannot be proved | Unavailable | None; no second effect | None | S3.4; l.218 |
| E05 | E03 inputs, unit rolls back with a known outcome | Unavailable; not applied | None; queue and Hold as before | None | S5; l.128 |
| E06 | E03 inputs, unit ends `outcome_unknown` | No success published; management Unavailable; progression blocked | Unknown until readback | Unknown until readback | S6; l.129 |
| E07 | E06, then readback applied; exact retry of O2 | Retained result replayed | Adopt L2/L4; nothing new | None added | S6, S4; l.215 |
| E07b | E06, then readback absent after resolution; exact retry of O2 | Runs fresh; Applied if basis holds | As E03 | One L3 | S6 |
| E07c | E06, readback unavailable | Fence stays; retry Unavailable | None | None | S6 |
| E08 | Resume K1 with empty queue expected, both grants, no elapsed sample | Applied; no start until a qualified turn | L1, L2 (K1 cleared), L4 no Hold | One L3 | S5; l.127 |
| E09 | E03 inputs, L3 cannot be staged | Unavailable; no credited effect | Rollback; none | None | S5; l.219 |
| E10 | Command grant allowed, `management.read` denied, O1 used | Denied before lookup; no retained detail | None | None | S3.2; l.259 |
| E11 | Both grants, retained custody not qualified by current disclosure | Denied with no detail | None | None | S2, S4 |
| E12 | Process loss; no authenticated read of L4/L5 | Authorized read Unavailable; Cancel/Resume Unavailable | None | None | S7; l.282 |
| E13 | Process loss; L5 present, no Hold | Empty, no Hold; no recovery Hold | None | None | S7; l.283 |
| E13b | Process loss; L4 holds K1, retained arrivals read | Hold K1 restored; removed heads stay removed | None | None | S7 |
| E14 | Component `applied`, no writer unit | No durable replay credit; O-ID stays unused | None | None | S0; l.220 |
| E15 | Journal read for O2 cannot complete | Unavailable; not treated as unused | None | None | S3.4; l.183 |
| E16 | Both grants, malformed choice | InvalidInput (refused) | None | None | S3.3; l.277–279 |
| E17 | Cancel by an actor with a valid but older session, both grants | Not refused for freshness; normal S3 | As S3 | As S3 | S8 |

## S10 · What C2 and the migration must provide

This contract does not decide any of these:

1. The physical relations for L1–L5, their keys, and the uniqueness of
   (installation, operation ID); whether L1 or L3 reuse an existing relation
   (for example `subathon_app_audit`) or add new ones.
2. The canonical byte form of the S2 intent and of the retained result, with
   size bounds within the writer limits.
3. A readback by installation and operation ID that proves L1, L2, L3 and the
   result as one unit and returns applied, absent or unavailable (S6).
4. A proof that the journal read is complete, so that "unused" is authoritative
   (S3 step 4).
5. The exact committed read of L4 and L5 for process-loss recovery (S7), and
   where L5 is written for a new installation or first start.
6. Foreign-key binding to the installation, immutability of L1–L3 after commit,
   and corruption handling (fail closed).
7. Retention or pruning of L1–L3, if any.
8. The migration step, catalog version and any existing-reader upgrade, in the
   migration queue under advisor 832.34 item 4.

**Schema evidence.** No relation in the current storage catalog holds these
records: `git grep -i announcement` over `server/src/sqlite_*`, `server/src/v2*`
and the catalog and migration sources at C0 finds nothing. The sibling journal
requires a milestone track and its kinds 1–3 (trace l.168–172). C1 therefore does
not claim that no schema change is needed.

## Cite drift (traced `3887b432` → C0 `8561d59a`)

| Cite | At 3887b432 | At C0 | Drift |
| --- | --- | --- | --- |
| Sibling `access()` (trace l.250 "708–712") | 708–712 | 789–793 | Moved; same text |
| Sibling `admission()` (trace l.250 "1178–1186") | 1180–1188 | 1302–1311 | Moved; trace range starts two lines early at 3887b432; same text |
| `OwnerTurn`, `ManagementCommit` (`event_announcement_producer.hpp`) | 58, 67 | 58, 67 | None |
| `CheckedManagementOutcome`, `AnnouncementManagement` | absent | 80, 164 | Added by #905 |
| `CancelStuckEventAnnouncement`, `ResumeEventAnnouncementQueue` (`event_announcement.hpp`) | 80, 87 | 80, 87 | None |
| `CommandDispatcher::execute` (`api_host.hpp`) | 232, 239 | 291, 298 | Moved |
| `Producer::restart` (`event_announcement_producer.hpp`) | 92 | 108 | Moved |
| Sibling journal writes (`insert_journal` calls) | 959, 1015, 1148 | 1073, 1135, 1270 | Moved |
| Sibling `discloses_retained` call in `journal()` | 664 | 739 | Moved |
| Component `refuse()` (`event_announcement_producer.cpp`) | absent | 350–362 | Added by #905 |
| `ResumeRechecksCommandAuthorityAndNeedsQualifiedStartTurn` | 532 | 532 | None |
