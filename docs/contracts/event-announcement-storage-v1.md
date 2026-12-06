# #832 event announcement management storage, logical contract v1

Tier A, contract stage C1 under advisor decision 832.34. This is the "separate
logical storage contract" that
[event-announcement-management-v1.md](event-announcement-management-v1.md)
(the trace, sha256 `a5095c52…943e1b`) names as a gate at l.189–190. It states
records, ordering and outcomes only. It contains no SQL, table DDL, codec or
migration. Those are C2 ("independently reviewed unbound SQL", trace l.189–190)
and the migration (S10). Traced main is `3887b432`; source cites below are at C0
`8561d59a` unless marked `at 3887b432`.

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
  durable credit (trace l.220). Its legacy void entry points stay unchanged. Its
  one addition is the S5 preview (advisor 832.37 Q3, 832.38).
- **Retained arrivals** and public presentation restart stay with their existing
  owners (trace l.209–210). Recovery takes the arrivals for `Producer::restart`
  (`event_announcement_producer.hpp:92` at `3887b432`, `:108` at C0) through a
  port, a fake in tests; their production supplier is an unowned dependency,
  #1194 (advisor 832.37 Q2). This contract adds no second copy of the queue.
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

Steps 1–7 run in order inside the one writer work body (S5), so no other owner work
runs between check and commit (writer-transactions-v1 l.34, l.68–74). The first
deciding step sets the body's disposition; step 8 runs on the completion's owner turn.
A rejected `enqueue_work` admission (l.77–81), as for every command after an S6
`outcome_unknown` since the writer is then terminal, runs no body: Unavailable before
shape and authority, no producer call; the command writes nothing and leaves the ID as
it was.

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
4. **Fence.** An unresolved S6 fence or the S7 unrecovered state (also after an S5
   mismatch) gives Unavailable before the journal lookup, even for an exact retry
   (trace l.271, l.290).
5. **Journal lookup** by installation and operation ID (trace l.175–183), in the
   sibling `journal()` order (`sqlite_milestone_interruption.cpp` at C0):
   - read cannot be completed: Unavailable. It cannot establish an unused ID;
   - no L1 row in a complete journal: unused, run fresh (l.735–738; trace l.217);
   - used: S2's retained-disclosure check, else Denied with no detail (l.739–740);
   - used, intent or result-size bounds unproved: Unavailable (l.741–756);
   - used and changed: Conflict, before any owner effect (l.757–760; trace l.216);
   - used and exact: L2, L3 and the retained result bytes proved, else Unavailable
     with no second effect (trace l.181–183, l.218); then replay (S4; l.763–773).
6. **Fresh checks** by the S5 preview (trace l.290–292): owner-observation
   reference (Stale), exact head or Hold and next head (Stale), Cancel start facts
   (Unavailable), eligibility (Stale), Hold reference issuance (Unavailable).
7. **One writer unit** (S5) stages L1, L2, L3 and the L4 change only for an `applied`
   preview. Every body ends with `commit()`, read-only when nothing is staged, and
   returns its disposition: `applied`, `replay` with the retained result, or the
   refusal kind (sibling `.cpp:1793–1798` at C0).
8. **Publish** only from the unit's terminal outcome (S5, S6).

## S4 · Replay

An exact used ID returns the retained result bytes. It does not re-derive state,
call the producer, or write L2 or L3 again (trace l.126, l.177–179). It still
requires step 2 in the current turn (trace l.251–253) and S2's retained
disclosure check. If that check fails, the result is Denied with no detail. A
replay also needs a complete journal read (step 5).

## S5 · One writer unit and known rollback

- L1, L2, L3 and the L4 change commit together in one writer unit, or none of
  them does (trace l.185–186). The unit is one `enqueue_work` item with one
  transaction attempt (writer-transactions-v1, "One transaction attempt").
- Commit success is the writer's confirmed `committed` outcome. Neither checked
  admission nor the legacy `ManagementCommit::committed` flag supplies it (trace
  l.71–73, l.222–227).
- **Preview** (advisor 832.37 Q3, 832.38). Step 6 calls a new const
  `AnnouncementManagement::preview_cancel` or `preview_resume`, private to
  `server/src`. It runs the checked call's checks with no mutation (authority
  refresh on a local copy) and returns `{ CheckedManagementOutcome outcome;
  std::optional<std::string> hold_after; }`: for cancel with hold, the existing
  Hold or else the reference `issue_reference` would issue, without incrementing;
  absent for `continue_queue`, for resume, and whenever `outcome` is not
  `applied`. If issuance would fail, `outcome` is `unavailable`, as in the checked
  call (producer `.cpp` at C0: `:112–120`, `:255–268`, `:365–396`, `:390–391`;
  checked calls mutate as they decide, `:241–281`, `:365–398`; legacy calls
  apply only when `committed`, `:42–45`, `.hpp:67–80`).
- **Owner fence.** From the preview until the completion is applied, the owner makes
  no other mutation of that producer (admit, advance, restart, resolve or other
  command); arrivals are buffered in order and admitted after, so the producer waits
  one durable unit. The body records the previewed outcome on the owner before
  `s.commit()`; only `applied` stages L1–L3 and the L4 change, with L2 and L4 from
  `hold_after`. So `committed` without a value implies a recorded preview, and staged
  L1 exists exactly when that preview is `applied`.
- **On completion** (owner turn), `acknowledged()` (`committed`, `none`, value
  present; sibling `:13–16`) with `applied` runs the checked call with the preview's
  request, observed owner reference and admission (turn, authority, start facts); its
  outcome and resulting Hold must equal the preview, else Mismatch. `replay` publishes
  the retained result (S4) and a refusal that refusal, with no producer call. A known
  rollback (`rolled_back`, `not_started`, or a known-uncommitted error in the writer's
  outcome matrix) makes no producer call and replies Unavailable: for an `applied`
  preview no L1–L4 change, queue and Hold as before, not applied, ID unused (trace
  l.128, l.187); otherwise this command writes nothing and leaves the ID as it was.
  `outcome_unknown` is the S6 fence.
- **`committed` with `work_exception` or a protocol error** is applied only when the
  recorded preview is `applied`: L1–L4 are durable, the ID is used, the checked call
  runs as above, and the reply is Unavailable with no success payload and no "not
  applied" claim; only an exact retry's replay (S3 step 5, then S4) publishes the
  retained result (writer-transactions-v1 l.125, l.155–159, l.177–178; as RP07, R08,
  AS11 of reference-application-adapters-v1, sqlite-rate-overrides-v1,
  sqlite-account-sessions-v1). Otherwise Unavailable, no producer call; this command
  writes nothing and leaves the ID as it was.
- **Mismatch** (advisor 832.39 Q2): Unavailable, no success payload, no "not applied"
  claim. That installation's producer enters the S7 unrecovered state: every later
  management read and command for it, an exact retry of that ID included (no replay
  while memory disagrees), is Unavailable at S3 step 4; no admit, advance or restart.
  Only a process restart ends it, through S7 recovery from L2/L4/L5 and the port (in
  production Unavailable until #1194).
- If the audit (L3) or any other part cannot be staged, the unit rolls back. It
  never commits the effect without its audit (trace l.219).
- After a confirmed commit, the producer state equals the committed L2 and L4.
  An applied Continue then advances in the same turn when qualified (trace
  l.80–81). A Resume clears the Hold even without elapsed and starts nothing
  until a qualified turn (trace l.76–79, l.127).

## S6 · Unknown acknowledgement and exact readback

- If the unit's outcome is `outcome_unknown`, the effect may already be
  committed (trace l.129). The command replies Unavailable, with no success
  payload and no "not applied" claim. The owner treats management as Unavailable
  and blocks progression and management mutation for that installation until
  readback decides (trace l.187–188, l.272–273).
- The writer's fail-close is terminal (writer-transactions-v1 l.179, l.186–187);
  whether a new writer may resume is left to later contracts (l.192–195), an
  unowned dependency. So the fence stays until a process restart, the only way S6
  leads into S7; an exact retry then resolves through S3 step 5 after S7 recovery.
- **Exact readback** (by installation and operation ID) has the outcomes of the S7
  read plus the S3 step 5 lookup after a process restart; no second adoption, no
  unsolicited publication:
  - **applied**: L1 with its L2, L3 and retained result, proved as one unit; S7
    adopted L2 and L4, and only an exact retry's replay (S4) publishes the result. No
    second effect or audit is written (trace l.215);
  - **absent**: no L1 entry, authoritative only after the writer resolved the
    unit. The original command is not applied; the ID is unused and an exact
    retry runs as a fresh command (S3);
  - **unavailable**: anything else, including a partial unit. The fence stays and
    nothing is published. An exact retry meanwhile is Unavailable at S3 step 4.

## S7 · Process loss and fresh initialization

- In-place restart keeps the live owner and its Hold (trace l.132–145). It is not
  process loss and needs no readback.
- After process loss, a fresh owner restores an installation only from an exact
  committed read of its L4, L5 and committed L2 removed-head identities, with the
  S0 port's arrivals. Recovery drops every arrival a committed L2 removed, so a
  cancelled head is never restored (advisor 832.37 Q1 A).
- **Authenticated recovery** means that exact committed read, completed on an
  admitted writer or reader for that installation, plus the supplied arrivals.
  Without it, an authorized management read reports Unavailable. It claims
  neither a Hold nor an empty queue, and progression and management mutation
  stay blocked (trace l.270–273, l.282; advisor 832.7 B1). This holds in
  production until #1194; the physical binding of L1–L5 does not wait for it.
- **Known fresh initialization** is only a first start or a new installation,
  proved by L5 (trace l.273–274, l.283): empty, no Hold, no speculative recovery
  Hold. After a later process loss, L5 proves only that the history is complete
  from a known empty start: no L4 Hold means no Hold, and the queue comes from the
  filtered arrivals. Neither "L5 and no L4 Hold" nor missing records is a fresh start.
- Recovered state adopts the exact stored Hold reference. Requests that echo a
  pre-loss owner-observation reference are Stale when #294 issues a different
  reference to the new owner (trace l.286–289).

## S8 · Fresh authentication (closing finding C6-N5)

Cancel and Resume are audited (L3; spec l.349) and need no fresh authentication. Audited as a sensitive operation (spec l.349) does not by itself require fresh authentication; freshness (l.353, l.685) applies to the account changes of l.347 and AUTH-05, as in http-api-timer-commands-v1 l.32–34.

## S9 · Trace row map

| Trace row | Clause | Example |
| --- | --- | --- |
| l.126 exact replay after applied command | S3 step 5, S4 | E01 |
| l.127 exact Resume with no elapsed sample | S5 last item | E08 |
| l.128 known rollback | S5 | E05 |
| l.129 unknown commit acknowledgement | S6 | E06 |
| l.215 replay after lost acknowledgement and confirmed readback | S6 applied, S4 | E07 |
| l.216 same ID with changed after-cancel choice | S2, S3 step 5 | E02 |
| l.217 authenticated unused ID, complete journal | S3 step 5 | E03 |
| l.218 used ID with missing retained result | S3 step 5 | E04 |
| l.219 audit cannot be staged | S5 | E09 |
| l.220 component-only typed result | S0 | E14 |

## Examples

"Both grants" means command grant and `management.read`, current in the turn.
"Basis" means the exact head, Hold and owner-observation reference checks of S3
step 6. Heads H1, H2, Hold reference K1, operation IDs O1, O2. The table has 24 rows.

| ID | Inputs | Outcome | Storage effect | Audit | Cite |
| --- | --- | --- | --- | --- | --- |
| E01 | O1 Cancel H1 hold applied and committed. Exact retry of O1, both grants | Retained result replayed; no producer call | None | None added | S4; trace l.126 |
| E02 | O1 committed as Cancel H1 hold. Retry O1 as Cancel H1 continue_queue | Conflict before owner effect | None | None | S2, S3.5; l.216 |
| E03 | O2 unused, journal read complete, both grants, basis holds, no Hold | Applied; producer Hold equals the preview's `hold_after` | L1, L2 (H1 removed, new Hold `hold_after`), L4 | One L3 | S3, S5; l.217 |
| E04 | O1 has L1 but its retained result cannot be proved; exact retry of O1, both grants | Unavailable | None; no second effect | None | S3.5; l.218 |
| E05 | E03 inputs, unit rolls back with a known outcome | Unavailable; not applied; no producer call | None; queue and Hold as before | None | S5; l.128 |
| E05b | E03 inputs, unit `committed` with `work_exception` | Unavailable; no success payload, no "not applied" claim; producer applied; O2 used | L1, L2, L4 | One L3 | S5 |
| E06 | E03 inputs, unit ends `outcome_unknown` | Command replies Unavailable, no success or "not applied" claim; management Unavailable; progression blocked | Unknown until readback | Unknown until readback | S6; l.129 |
| E07 | E06, process restart, S7 recovery complete, journal has O2 applied; exact retry of O2 | Retained result replayed | Adopt L2/L4; nothing new | None added | S6, S7, S4; l.215 |
| E07b | E06, process restart, S7 recovery complete, journal has no O2; exact retry of O2 | Runs fresh; Applied if basis holds | As E03 | One L3 | S6, S7 |
| E07c | E06, no restart, or recovery read unavailable; exact retry of O2 | Unavailable (admission rejected while the writer is terminal; otherwise S3 step 4); nothing published | None | None | S3, S6 |
| E08 | Resume K1 with empty queue expected, both grants, no elapsed sample | Applied; no start until a qualified turn | L1, L2 (K1 cleared), L4 no Hold | One L3 | S5; l.127 |
| E09 | E03 inputs, L3 cannot be staged | Unavailable; no credited effect | Rollback; none | None | S5; l.219 |
| E10 | Command grant allowed, `management.read` denied, O1 used | Denied before lookup; no retained detail | None | None | S3.2; l.259 |
| E11 | Both grants, O1 used, exact or changed intent, retained custody not qualified by current disclosure | Denied with no detail; no replay, no Conflict, no integrity Unavailable | None | None | S2, S3.5, S4 |
| E12 | Process loss; no authenticated read of L2/L4/L5, or no arrivals supplied | Authorized read Unavailable; Cancel/Resume Unavailable at S3 step 4, after authority and shape | None | None | S7; l.282 |
| E13 | First start or new installation, proved by L5 | No Hold, empty queue; no recovery Hold | None | None | S7; l.283 |
| E13b | Process loss; L5, L4 holds K1, L2 removed H1; port supplies H1, H2 | Hold K1; queue H2; H1 stays removed | None | None | S7 |
| E13c | Process loss; L5, no L4 Hold, no L2; port supplies H2 | No Hold; queue H2; not a fresh start | None | None | S7 |
| E14 | Component `applied`, no writer unit | No durable replay credit; O-ID stays unused | None | None | S0; l.220 |
| E15 | Journal read for O2 cannot complete | Unavailable; not treated as unused | None | None | S3.5; l.183 |
| E16 | Both grants, malformed choice | InvalidInput (refused) | None | None | S3.3; l.277–279 |
| E17 | Cancel by an actor with a valid but older session, both grants | Not refused for freshness; normal S3 | As S3 | As S3 | S8 |
| E18 | E03 inputs; on `committed`, the checked call's outcome or Hold differs from the preview | Unavailable; producer in the S7 unrecovered state until a process restart; a later exact retry of O2 is Unavailable at S3 step 4 | L1, L2, L4 | One L3 | S3.4, S5 |
| E19 | O2 unused, journal read complete, both grants, basis fails | Stale; read-only commit; no producer call | None; nothing written | None | S3.6, S5 |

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
   (S3 step 5).
5. The exact committed read of L4, L5 and the L2 removed-head identities (S7),
   and where L5 is written for a new installation or first start.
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
