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
| L4 Hold state | Per installation: no Hold, or the exact current Hold reference; and the order position of the last committed L2 unit (none when there is none). Changed only by an L2 effect. | Current value; L2 keeps the history. |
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
A rejected `enqueue_work` admission (writer-transactions-v1 l.77–81), as for every
command after an S6 `outcome_unknown` since the writer is then terminal, runs no body:
Unavailable before shape and authority, no producer call; the command writes nothing
and leaves the ID as it was.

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
   - no L1 row in a complete journal and no L2 or L3 names the ID: unused, run
     fresh (l.735–738; trace l.217);
   - used: S2's retained-disclosure check, else Denied with no detail (l.739–740);
   - used, intent or result-size bounds unproved: Unavailable (l.741–756);
   - used and changed: Conflict, before any owner effect (l.757–760; trace l.216);
   - used and exact: L2, L3 and the retained result bytes proved, else Unavailable
     with no second effect (trace l.181–183, l.218); then replay (S4; l.763–773).
6. **Fresh checks** by the S5 preview (trace l.290–292): owner-observation
   reference (Stale), exact head or Hold and next head (Stale), Cancel start facts
   (Unavailable), eligibility (Stale), Hold reference issuance (Unavailable).
7. **One writer unit** (S5) stages L1, L2, L3 and the L4 change only for an `applied`
   preview. A body that completes normally on a usable transaction ends with
   `commit()`, read-only when nothing is staged, and returns its disposition:
   `applied`, `replay` with the retained result, or the refusal kind (sibling
   `.cpp:1793–1798` at C0); a failed BEGIN, a sticky SQL, budget or protocol
   failure, or a body exception (including a journal read failing during
   execution) ends through the writer's terminal outcome (writer-transactions-v1
   l.114–119, l.140–153), and S5's known-rollback and `outcome_unknown` rules apply.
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
  checked calls mutate as they decide, `cancel` `:365–398`, `resume` `:399–416`;
  legacy calls apply only when `committed`, `:42–45`, `.hpp:67–80`).
- **Owner fence.** From the preview until the completion is applied, the owner makes
  no other mutation of that producer (admit, advance, restart, resolve or other
  command); arrivals are buffered in order and admitted after, so the producer waits
  one durable unit. The body records the previewed outcome on the owner before
  `s.commit()`; only `applied` stages L1–L3 and the L4 change, with L2 and L4 from
  `hold_after`. So `committed` without a value implies a recorded preview whenever the
  body reached step 6, and staged L1 exists exactly when that preview is `applied`.
- **On completion** (owner turn), `acknowledged()` (`committed`, `none`, value
  present; sibling `:13–16`) with `applied` runs the checked call with the preview's
  request, observed owner reference and admission (turn, authority, start facts); its
  outcome and resulting Hold must equal the preview, else Mismatch. When the outcome
  and resulting Hold equal the preview, the reply publishes the committed applied
  result, the same bytes L1 retains, and the ID is used. `replay` publishes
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
  - **absent**: no L1 entry and no L2 or L3 names the ID, authoritative only after
    the writer resolved the unit. The original command is not applied; the ID is
    unused and an exact retry runs as a fresh command (S3);
  - **unavailable**: anything else; nothing is published. Before the restart the fence
    stays, and an exact retry meanwhile is Unavailable at S3 step 4. After a restart,
    a partial unit is integrity loss, so that ID is Unavailable at S3 step 5; recovery
    and progression follow S7 alone. The S6 fence is in-memory and ends at the restart.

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
  The committed read proves that each L2 it uses is bound to its L1 entry (S1
  "Bound to its L1 entry"); if any L2's L1 is missing, recovery is unauthenticated:
  Unavailable, no Hold claimed, progression blocked (E20). There is no full L3 or
  result scan: an L1 whose L3 or result cannot be proved is Unavailable for that ID
  only, at the S3 step 5 exact bullet, as in E04.
  Startup also proves that every L1 of that installation has its L2 (S1 'a used
  ID always has its L2 and L3'), and that L4 equals the Hold result of the
  installation's last committed L2 (no Hold when there is none). A missing L2 or a
  disagreeing L4 makes recovery unauthenticated, as above. At S3 step 5, a missing
  L1 means unused only when no L2 or L3 names that ID; otherwise that ID alone is
  Unavailable (a partial unit). C2 chooses the proofs (enforced integrity or a
  check); there is still no L3 or result scan at startup.
  Startup uses a record only when it agrees with the records it is bound to. Each
  L2 matches its L1's command kind and exact intent (S2). A cancel L2 removes the
  L1's exact expected head, and its Hold result is one the L1's after-cancel choice
  allows: `continue_queue` clears the Hold; `hold` keeps the existing Hold or
  issues a new one (`event_announcement_producer.cpp:255–268` at C0). A resume L2
  clears the L1's exact expected Hold reference. Any disagreement makes recovery
  unauthenticated, as above; C2 chooses the proof.
- **Known fresh initialization** is only a first start or a new installation, proved by L5
  (trace l.273–274, l.283): empty, no Hold, no speculative recovery Hold. After a later
  process loss, the L2 history from L5 to the last unit, which L4 names, must be provably
  complete: C2 gives it a gap-free order between both ends, or an equivalent proof. A gap,
  an L2 outside it, or a history not proved complete, makes recovery unauthenticated, as
  above. In a proved history, no L4 Hold means no Hold, and the queue comes from the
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

Examples: E01–E20 are in [event-announcement-storage-v1-examples.md](event-announcement-storage-v1-examples.md).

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
   with each L2's binding to its L1; each L2 agreeing with its L1's kind and
   intent; each L1's L2 present, L4 agreeing with the last L2 (ordering of L2
   included), and per-ID proof that no L2 or L3 exists without its L1; and where
   L5 is written for a new installation or first start.
6. Foreign-key binding to the installation, immutability of L1–L3 after commit,
   and corruption handling (fail closed).
7. Retention or pruning of L1–L3, if any, keeping the L2 history from L5 to the last unit provably complete.
8. The migration step, catalog version and any existing-reader upgrade, in the
   migration queue under advisor 832.34 item 4.

**Schema evidence.** No relation in the current storage catalog holds these
records: `git grep -i announcement` over `server/src/sqlite_*`, `server/src/v2*`
and the catalog and migration sources at C0 finds nothing. The sibling journal
requires a milestone track and its kinds 1–3 (trace l.168–172). C1 therefore does
not claim that no schema change is needed.
