# #832 event announcement management storage, unbound SQL v1

Tier A, contract stage C2 under advisor decision 832.34 item 3: the "independently reviewed unbound SQL" that the
trace [event-announcement-management-v1.md](event-announcement-management-v1.md) (C0, sha256 `a5095c52…943e1b`)
names as a gate at l.189–190, for S10 items 1–7 of the logical contract
[event-announcement-storage-v1.md](event-announcement-storage-v1.md) (C1). It binds to no catalog version and no
migration step (§10). Cites are `file:line` at main `bf6a4484`; `C1 l.n` names C1. A source file named without a
directory is under `server/src/`. Each statement is one exact UTF-8 value without a terminal `;`. In the §1, §5 and §6
blocks a blank line separates statements and a statement keeps its line breaks; in the §2, §4 and §10 blocks each line
is one statement. §7 (proofs) and §12 (capabilities and evidence) are in
[event-announcement-storage-sql-v1-proofs.md](event-announcement-storage-sql-v1-proofs.md).

## §1 Relations (S10 item 1)

Five new relations hold L1–L5. **Neither L1 nor L3 reuses an existing relation:** the milestone journal
(`server/src/sqlite_milestone_interruption_schema.hpp:24–31`) keys on a milestone track and kinds 1–3 (C1
l.297–298), and `subathon_app_audit` has a foreign key to `subathon_app_operations` (`sqlite_v22_catalog.cpp:429`),
whose rows this unit does not own.

```sql
CREATE TABLE subathon_announcement_initialization(installation BLOB NOT NULL PRIMARY KEY
CHECK(typeof(installation)='blob' AND length(installation)>0) REFERENCES subathon_account_installation(installation_ref))

CREATE TABLE subathon_announcement_operations(installation BLOB NOT NULL REFERENCES subathon_announcement_initialization(installation),
operation BLOB NOT NULL CHECK(typeof(operation)='blob' AND length(operation) BETWEEN 1 AND 4096),
kind INTEGER NOT NULL CHECK(typeof(kind)='integer' AND kind IN (1,2)), choice INTEGER NOT NULL CHECK(typeof(choice)='integer' AND choice IN (0,1,2)),
target BLOB NOT NULL CHECK(typeof(target)='blob'), next BLOB CHECK(next IS NULL OR (typeof(next)='blob' AND length(next) BETWEEN 40 AND 49219 AND substr(next,1,1)=X'01')),
observed BLOB NOT NULL CHECK(typeof(observed)='blob' AND length(observed) BETWEEN 1 AND 4096), actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 4096),
decision BLOB NOT NULL CHECK(typeof(decision)='blob' AND length(decision) BETWEEN 1 AND 4096),
result BLOB NOT NULL CHECK(typeof(result)='blob' AND result=CASE kind WHEN 1 THEN X'010101' ELSE X'010201' END),
CHECK((kind=1 AND choice IN (1,2) AND next IS NULL AND length(target) BETWEEN 40 AND 49219 AND substr(target,1,1)=X'01') OR (kind=2 AND choice=0 AND length(target) BETWEEN 1 AND 4096)),
PRIMARY KEY(installation,operation), UNIQUE(installation,operation,kind,choice,target),
FOREIGN KEY(installation,operation) REFERENCES subathon_announcement_effects(installation,operation) DEFERRABLE INITIALLY DEFERRED,
FOREIGN KEY(installation,operation) REFERENCES subathon_announcement_audit(installation,operation) DEFERRABLE INITIALLY DEFERRED)

CREATE TABLE subathon_announcement_effects(installation BLOB NOT NULL, operation BLOB NOT NULL,
position INTEGER NOT NULL CHECK(typeof(position)='integer' AND position>0), kind INTEGER NOT NULL, choice INTEGER NOT NULL, target BLOB NOT NULL,
hold_result INTEGER NOT NULL CHECK(typeof(hold_result)='integer'), hold_after BLOB CHECK(hold_after IS NULL OR (typeof(hold_after)='blob' AND length(hold_after) BETWEEN 1 AND 4096)),
CHECK((kind=1 AND choice=1 AND hold_result IN (1,2) AND hold_after IS NOT NULL)
OR (kind=1 AND choice=2 AND hold_result=3 AND hold_after IS NULL) OR (kind=2 AND choice=0 AND hold_result=3 AND hold_after IS NULL)),
PRIMARY KEY(installation,operation), UNIQUE(installation,position),
FOREIGN KEY(installation,operation,kind,choice,target) REFERENCES subathon_announcement_operations(installation,operation,kind,choice,target))

CREATE TABLE subathon_announcement_audit(installation BLOB NOT NULL, operation BLOB NOT NULL,
operation_key BLOB NOT NULL CHECK(typeof(operation_key)='blob'), kind INTEGER NOT NULL, choice INTEGER NOT NULL, target BLOB NOT NULL,
actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 4096), decision BLOB NOT NULL CHECK(typeof(decision)='blob' AND length(decision) BETWEEN 1 AND 4096),
outcome INTEGER NOT NULL CHECK(typeof(outcome)='integer' AND outcome=1), CHECK(operation_key=CASE kind
WHEN 1 THEN CAST('event.announcement.management.cancel' AS BLOB) WHEN 2 THEN CAST('event.announcement.management.resume' AS BLOB) END),
PRIMARY KEY(installation,operation),
FOREIGN KEY(installation,operation,kind,choice,target) REFERENCES subathon_announcement_operations(installation,operation,kind,choice,target))

CREATE TABLE subathon_announcement_state(installation BLOB NOT NULL PRIMARY KEY REFERENCES subathon_announcement_initialization(installation),
hold BLOB CHECK(hold IS NULL OR (typeof(hold)='blob' AND length(hold) BETWEEN 1 AND 4096)),
last_position INTEGER CHECK(last_position IS NULL OR (typeof(last_position)='integer' AND last_position>0)),
FOREIGN KEY(installation,last_position) REFERENCES subathon_announcement_effects(installation,position))
```

- **L1 `…_operations`.** The primary key (installation, operation ID) allows one entry per ID. The deferred keys to
  L2 and L3 let no L1 commit without both.
- **L2 `…_effects` and L3 `…_audit`.** The same primary key, so one of each per L1 (carry item 1), and an agreement
  key on (installation, operation, kind, choice, target) that requires the L1. L2's `position` is its unique
  positive order. L3 holds non-secret references only.
- **L4 `…_state` and L5 `…_initialization`.** L4 holds `hold`, and `last_position` of the last unit (NULL when
  there is none); its key requires that unit's L2. L5 is the committed fact of an empty start with no Hold.

**Codes.** `kind`: 1 cancel, 2 resume. `choice`: 1 hold, 2 continue_queue, 0 for resume. `hold_result`: 1 issued,
2 kept, 3 cleared. `target`: the cancel's expected head, which L2 removes, or the resume's expected Hold, which L2
clears. `next`: the resume's expected next head, or NULL for the explicit empty queue. `observed`: the echoed
owner-observation reference. `actor` and `decision`: the custody of C1 l.38.

## §2 Triggers: immutability, order and initialization (S10 items 5, 6)

```sql
CREATE TRIGGER subathon_announcement_initialization_no_update BEFORE UPDATE ON subathon_announcement_initialization BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_initialization_no_delete BEFORE DELETE ON subathon_announcement_initialization BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_operations_no_update BEFORE UPDATE ON subathon_announcement_operations BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_operations_no_delete BEFORE DELETE ON subathon_announcement_operations BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_effects_no_update BEFORE UPDATE ON subathon_announcement_effects BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_effects_no_delete BEFORE DELETE ON subathon_announcement_effects BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_audit_no_update BEFORE UPDATE ON subathon_announcement_audit BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_audit_no_delete BEFORE DELETE ON subathon_announcement_audit BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_state_no_delete BEFORE DELETE ON subathon_announcement_state BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_effects_order BEFORE INSERT ON subathon_announcement_effects WHEN NEW.position IS NOT (SELECT coalesce(last_position,0)+1 FROM subathon_announcement_state WHERE installation=NEW.installation) BEGIN SELECT RAISE(ABORT,'announcement order'); END
CREATE TRIGGER subathon_announcement_state_advance BEFORE UPDATE ON subathon_announcement_state WHEN NEW.installation IS NOT OLD.installation OR NEW.last_position IS NOT coalesce(OLD.last_position,0)+1 OR NEW.hold IS NOT (SELECT hold_after FROM subathon_announcement_effects WHERE installation=NEW.installation AND position=NEW.last_position) BEGIN SELECT RAISE(ABORT,'announcement order'); END
CREATE TRIGGER subathon_announcement_new_installation AFTER INSERT ON subathon_account_installation BEGIN INSERT INTO subathon_announcement_initialization(installation) VALUES(NEW.installation_ref); INSERT INTO subathon_announcement_state(installation,hold,last_position) VALUES(NEW.installation_ref,NULL,NULL); END
CREATE TRIGGER subathon_announcement_initialization_no_replace BEFORE INSERT ON subathon_announcement_initialization WHEN EXISTS(SELECT 1 FROM subathon_announcement_initialization WHERE installation=NEW.installation) BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_operations_no_replace BEFORE INSERT ON subathon_announcement_operations WHEN EXISTS(SELECT 1 FROM subathon_announcement_operations WHERE installation=NEW.installation AND operation=NEW.operation) BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_effects_no_replace BEFORE INSERT ON subathon_announcement_effects WHEN EXISTS(SELECT 1 FROM subathon_announcement_effects WHERE installation=NEW.installation AND operation=NEW.operation) BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_audit_no_replace BEFORE INSERT ON subathon_announcement_audit WHEN EXISTS(SELECT 1 FROM subathon_announcement_audit WHERE installation=NEW.installation AND operation=NEW.operation) BEGIN SELECT RAISE(ABORT,'announcement record'); END
CREATE TRIGGER subathon_announcement_state_no_replace BEFORE INSERT ON subathon_announcement_state WHEN EXISTS(SELECT 1 FROM subathon_announcement_state WHERE installation=NEW.installation) BEGIN SELECT RAISE(ABORT,'announcement record'); END
```

- **Immutability.** L1, L2, L3 and L5 accept no UPDATE or DELETE, and L4 accepts no DELETE. REPLACE conflict
  resolution deletes without a DELETE trigger, so each `_no_replace` trigger refuses an insert whose primary key
  exists; L1's second key contains it, and L3–L5 have no other. L2's second key (installation, position) is outside
  `effects_no_replace`: `effects_order` refuses an insert at any position up to L4. At L4 + 1, which §4 never leaves
  filled, a REPLACE leaves the removed L2's L1 without its L2, so COMMIT fails on the deferred key L1→L2 unless the
  work advances L4 and inserts an L2 for that L1 again. W1–W3, `…_new_installation` and §10 insert new keys only.
- **Order.** An L2 insert takes position L4 + 1. An L4 update keeps its installation, advances by exactly one and
  carries the Hold of the L2 at its new position.
- **Initialization.** L5 and the empty L4 row commit with the installation row. That table is a singleton that is
  never deleted, and its `installation_ref` never changes (`sqlite_account_sessions.cpp:1064–1067`, `:1088`). An
  existing installation gets both rows from the migration (§10). So L5 exists only from an empty start, and L1 and
  L4 cannot exist without it (their keys).

## §3 Canonical bytes and bounds (S10 item 2)

- **Exact intent (S2).** L1's tuple (`kind`, `choice`, `target`, `next`, `observed`). Omitted and explicit hold both
  store `choice` 1. A retry is exact when each value is byte-equal (`IS`). Actor and decision are not compared
  (C1 l.62).
- **Head form H** of an `EventAnnouncementAction` (`server/include/subathon/server/event_announcement.hpp:13–19`,
  `core/include/subathon/core/rule_actions.hpp:17–32`):
  - H = `01` ‖ S(event_ref) ‖ O(parent_ref) ‖ S(root_ref) ‖ (`00` | `01` ‖ K(cause)) ‖ K(action) ‖
    S(presentation_version_ref).
  - S(x) is a big-endian u32 length of 0–4096 followed by the bytes. The upper bound 4096 is C2's. For
    `presentation_version_ref` the lower bound is 1 (`event_announcement_producer.cpp:29`). O(x) = `00` | `01` ‖ S(x).
  - K = S(rule_ref) ‖ S(rule_version) ‖ S(action_ref) ‖ S(action_version) ‖ big-endian u64 `position`.
  - H is injective and 40–49,219 bytes long.
- **References.** The operation ID, Hold, owner observation, actor and decision are raw bytes, 1–4096 each. The
  bound is C2's, as the sibling's (`server/src/sqlite_milestone_interruption_detail.hpp:24`).
- **Retained result.** 3 bytes: `01` ‖ kind ‖ `01` (applied). Only an applied unit writes (C1 l.44–48).
- **Over a bound.** §1's CHECKs keep every stored value within its bound, so a value over its bound never equals a
  stored one. Q1 binds NULL for an operation ID, `target`, `next` or `observed` over its bound (counts 0, or exact
  flag 0, §5), and R2 skips an arrival whose H is over its bound (§6). The only over-bound failure is then a fresh
  command's unit: encoding fails as in the sibling's `Frame::raw` (`sqlite_milestone_interruption.cpp:431–433`)
  before W1 runs. The body ends in the writer's terminal outcome: a known rollback, so the command is Unavailable and
  nothing is written (C1 l.108–111), or `outcome_unknown` and the S6 fence (writer-transactions-v1 l.174–179). No
  new outcome is added.
- **Writer limits** (`server/include/subathon/server/sqlite_writer.hpp:48–55`; writer-transactions-v1 l.218–225).
  With an installation of at most 4096 bytes (`server/include/subathon/server/sqlite_account_sessions.hpp:34`), Q1
  and W1–W4 bind at most 266,820 value bytes (a maximal cancel) in 5 statements. Q1 returns one row of at most 4,313
  value bytes. Recovery's limits are in §7 P9 of the proofs file (§12 evidence).

## §4 The writer unit (S5)

After Q1 reports the ID unused and the preview is `applied`, the body runs W1–W4 and then `commit()`.
`hold_after` is the preview's. `hold_result` is 1 for a cancel with hold whose preview issues a Hold, 2 when the
preview keeps the Hold in force, and 3 otherwise. W2 binds, in order: operation ID, kind, choice, target,
`hold_result`, `hold_after`, installation.

```sql
INSERT INTO subathon_announcement_operations(installation,operation,kind,choice,target,next,observed,actor,decision,result) VALUES(?,?,?,?,?,?,?,?,?,?)
INSERT INTO subathon_announcement_effects(installation,operation,position,kind,choice,target,hold_result,hold_after) SELECT s.installation,?,coalesce(s.last_position,0)+1,?,?,?,?,? FROM subathon_announcement_state s WHERE s.installation=? RETURNING position
INSERT INTO subathon_announcement_audit(installation,operation,operation_key,kind,choice,target,actor,decision,outcome) VALUES(?,?,?,?,?,?,?,?,1)
UPDATE subathon_announcement_state SET hold=?,last_position=coalesce(last_position,0)+1 WHERE installation=? RETURNING last_position
```

W2 and W4 must each return exactly one row, and the two values must be equal; otherwise the body throws. A missing
L4 row, a constraint, a trigger or a deferred key at COMMIT is an SQL failure. The work then ends in the writer's
terminal outcome: a known rollback, or `outcome_unknown` and the S6 fence when the rollback cannot be established
(writer-transactions-v1 l.174–179). So L1–L4 commit together or not at all, and never without L3 (C1 l.174–175).

## §5 Journal lookup and exact readback (S3 step 5, S6; S10 items 3, 4)

Q1 is the one read of S3 step 5. After a restart and S7 recovery it is also S6's exact readback. It binds, in
order: installation, operation ID, kind, choice, target, next, observed. `next` is the expected next head's H, or
`X'00'` when there is none (a cancel, or the explicit empty queue), which matches a stored NULL. A value over its
bound binds NULL (§3).

```sql
WITH k(i,o) AS (VALUES(?,?)), r(kind,choice,target,next,observed) AS (VALUES(?,?,?,?,?))
SELECT (SELECT count(*) FROM subathon_announcement_operations x, k WHERE x.installation=k.i AND x.operation=k.o),
(SELECT count(*) FROM subathon_announcement_effects x, k WHERE x.installation=k.i AND x.operation=k.o),
(SELECT count(*) FROM subathon_announcement_audit x, k WHERE x.installation=k.i AND x.operation=k.o),
j.decision, typeof(j.decision), length(j.decision), typeof(j.kind), typeof(j.choice), typeof(j.target), length(j.target),
typeof(j.next), length(j.next), typeof(j.observed), length(j.observed), typeof(j.actor), length(j.actor),
CASE WHEN j.kind IS r.kind AND j.choice IS r.choice AND j.target IS r.target AND coalesce(j.next,X'00') IS r.next AND j.observed IS r.observed THEN 1 ELSE 0 END,
CASE WHEN EXISTS(SELECT 1 FROM subathon_announcement_effects e WHERE e.installation=j.installation AND e.operation=j.operation
AND e.kind=j.kind AND e.choice=j.choice AND e.target=j.target AND ((e.kind=1 AND e.choice=1 AND e.hold_result IN (1,2)
AND typeof(e.hold_after)='blob' AND length(e.hold_after) BETWEEN 1 AND 4096) OR (e.kind=1 AND e.choice=2 AND e.hold_result=3
AND e.hold_after IS NULL) OR (e.kind=2 AND e.choice=0 AND e.hold_result=3 AND e.hold_after IS NULL))) THEN 1 ELSE 0 END,
CASE WHEN EXISTS(SELECT 1 FROM subathon_announcement_audit a WHERE a.installation=j.installation AND a.operation=j.operation
AND a.kind=j.kind AND a.choice=j.choice AND a.target=j.target AND a.actor=j.actor AND a.decision=j.decision AND a.outcome=1
AND a.operation_key=CASE j.kind WHEN 1 THEN CAST('event.announcement.management.cancel' AS BLOB)
WHEN 2 THEN CAST('event.announcement.management.resume' AS BLOB) END) THEN 1 ELSE 0 END, j.result, typeof(j.result), length(j.result)
FROM k CROSS JOIN r LEFT JOIN subathon_announcement_operations j ON j.installation=k.i AND j.operation=k.o
```

Let n1, n2 and n3 be the three counts. The owner reads Q1's single row in C1's order:
1. Q1 fails or does not return exactly one row: Unavailable (C1 l.93).
2. n1 = n2 = n3 = 0: **unused / absent**. This is authoritative because the counts cover the whole key in one
   transaction (P1).
3. n1 = 0 with n2 + n3 > 0, or any count above 1: Unavailable for this ID (C1 l.228–230).
4. n1 = 1: first the disclosure check on `decision` (l.96). Then every typeof and length cell must be within §1's
   bounds, else Unavailable (l.97). Then an exact flag of 0 gives Conflict (l.98). Finally, **applied / replay**
   needs n2 = n3 = 1, both EXISTS flags 1 and `result` equal to §3's bytes; anything else is Unavailable (l.99–100;
   E04, E20d).

## §6 Recovery read (S7; S10 item 5)

Recovery runs read-only writer works one after another, each ended by `commit()`. The first runs R1, which binds the
installation. The supplied arrivals whose H is within its bound (§3) are then cut, in order, into chunks of at most
400 arrivals whose Σ(16 + |H|) is at most 1,000,000 bytes. Each chunk runs R2 in its own work. R2 binds each
arrival's ordinal and H, then the installation, then R1's P; its text gains `,(?,?)` after `VALUES(?,?)` for each
arrival after the first. The last chunk's work then runs R3, which binds the installation. With no chunk, recovery is
R1's work alone.

```sql
WITH k(i) AS (VALUES(?)), e AS (SELECT x.* FROM subathon_announcement_effects x, k WHERE x.installation=k.i)
SELECT (SELECT count(*) FROM subathon_announcement_initialization, k WHERE installation=k.i),
(SELECT count(*) FROM subathon_announcement_state, k WHERE installation=k.i), s.hold, typeof(s.hold), length(s.hold), s.last_position, typeof(s.last_position),
(SELECT count(*) FROM e), (SELECT count(DISTINCT position) FROM e), (SELECT min(position) FROM e), (SELECT max(position) FROM e),
(SELECT count(*) FROM e WHERE typeof(position)<>'integer'), (SELECT count(DISTINCT operation) FROM e),
(SELECT count(*) FROM e WHERE CASE WHEN EXISTS(SELECT 1 FROM subathon_announcement_operations j WHERE j.installation=e.installation
AND j.operation=e.operation AND j.kind=e.kind AND j.choice=e.choice AND j.target=e.target) AND ((e.kind=1 AND e.choice=1
AND e.hold_result IN (1,2) AND typeof(e.hold_after)='blob' AND length(e.hold_after) BETWEEN 1 AND 4096) OR (e.kind=1 AND e.choice=2
AND e.hold_result=3 AND e.hold_after IS NULL) OR (e.kind=2 AND e.choice=0 AND e.hold_result=3 AND e.hold_after IS NULL)) THEN 0 ELSE 1 END),
(SELECT count(*) FROM subathon_announcement_operations j, k WHERE j.installation=k.i AND NOT EXISTS(SELECT 1 FROM e WHERE e.operation=j.operation)),
(SELECT count(*) FROM e WHERE e.position IS s.last_position AND e.hold_after IS s.hold), (SELECT data_version FROM pragma_data_version)
FROM k LEFT JOIN subathon_announcement_state s ON s.installation=k.i

WITH a(n,h) AS (VALUES(?,?)) SELECT a.n FROM a WHERE EXISTS(SELECT 1 FROM subathon_announcement_effects e WHERE e.installation=? AND e.position<=? AND e.kind=1 AND e.target=a.h)

WITH k(i) AS (VALUES(?)) SELECT s.last_position, typeof(s.last_position), s.hold, typeof(s.hold), length(s.hold),
(SELECT count(*) FROM subathon_announcement_effects x, k WHERE x.installation=k.i), (SELECT data_version FROM pragma_data_version)
FROM k LEFT JOIN subathon_announcement_state s ON s.installation=k.i
```

**R1's cells**, in order: c_init, c_state, `hold` with its typeof and length, p (`last_position`) with its typeof,
then n, d, lo, hi, bad, ops, mis, orphan1, last and v (SQLite's `data_version`). Let P = p, or 0 when p is NULL.
**R3's cells:** p with its typeof, `hold` with its typeof and length, the L2 count and v.

Recovery is **authenticated** only when every condition below holds. Otherwise, including when any work fails, it
is unauthenticated (C1 l.216–219).
- c_init = c_state = 1. `hold` is NULL or a blob of 1–4096 bytes. p is NULL or an integer of at least 1.
- n = d = ops = P, bad = 0, and either P = 0 or lo = 1 and hi = P. n distinct integers in 1…P are exactly 1…P, so
  the history is gap-free from L5 to the unit L4 names, with nothing outside it (C1 l.239–245).
- mis = 0: every L2 has the L1 it agrees with and an allowed Hold result (l.220–222, l.232–238).
- orphan1 = 0: every L1 has its L2 (l.225–226).
- L4 agrees with the last L2 (l.226–228): either P = 0 and `hold` is NULL, or P > 0 and last = 1.
- With chunks: every chunk work commits, and R3 returns one row whose cells equal R1's p, `hold` (each with its
  typeof and length), n and v. So the chunks equal the single "exact committed read" (C1 l.214; proof P9).

R2 returns the ordinals of the arrivals that a committed cancel L2 removed. Recovery drops the union over all chunks
(C1 l.212–213), and an arrival over its bound is kept: no committed L2 can have removed it. Recovery adopts `hold`
exactly (l.246). L1 results and L3 are not scanned (l.222–224, l.231). R1 returns one row at any history length,
and each work stays within every per-work limit at any history length or arrival count (P9).

## §8 Foreign keys, immutability, corruption (S10 item 6)

- **Foreign keys.** L5 references `subathon_account_installation`. L1 and L4 reference L5, and L2 and L3 reference
  L1. Foreign keys are on (sqlite-writer-v1 l.17–18).
- **Immutability.** L1, L3, L5 and every L2 that §4 commits are immutable after commit, and L4 is never deleted: the
  UPDATE and DELETE triggers of §2, and against REPLACE its `_no_replace` triggers and, for L2's position key,
  `effects_order` and the deferred key L1→L2 (§2 states the exception). No statement in §4–§6 updates or deletes them.
- **Fail closed.** Constraints act only on writes, so the reads check again against a file changed outside the
  writer. Every returned cell is typeof- and length-checked before use, as in the sibling's guarded projection
  (`server/src/sqlite_milestone_interruption_detail.hpp:30–46`). `CASE … ELSE 1` and `IS` make a NULL comparison
  fail. Unreadable pages give an SQL failure: Unavailable, with no repair and no write.

## §9 Retention (S10 item 7; carry item 6)

**None in v1.** No statement deletes. The DELETE triggers forbid deletion, and a REPLACE removes no L2 that §4 commits,
as §2 states (`_no_replace`, `effects_order`, the deferred key L1→L2). Carry item 6 would allow pruning only of whole
units, and only after the arrivals port can no longer supply the removed head. That port's supplier (#1194) has no
contract, so the condition cannot be proved. A later retention contract must keep P3–P6 and the Hold in force at the
prune boundary. Without pruning, the Hold in force before position q is q − 1's `hold_after`, or no Hold at L5, so
#1214's proof stays possible.

## §10 Migration step (S10 item 8; 832.36)

The step stays with #832's migration-queue turn. It must:
- create §1's tables, run the two statements below for an existing installation row, then create §2's triggers;
- seal its version and the projection: five tables, their autoindexes and seventeen triggers;
- add a control that `insert_installation` keeps its typed results and now also writes L5 and L4, and that a failed
  L5 or L4 insert leaves no account row: the statement aborts with its trigger's writes, and the work ends in a
  known rollback, or `outcome_unknown` and its fence (writer-transactions-v1 l.174–179);
- upgrade every existing catalog reader to the new head;
- state that any later rebuild of `subathon_account_installation` must re-create `…_new_installation` once its rows
  are copied back (832.47 Q2). The copy would otherwise fire it, and `…_no_replace` refuses the existing L5.

```sql
INSERT INTO subathon_announcement_initialization(installation) SELECT installation_ref FROM subathon_account_installation
INSERT INTO subathon_announcement_state(installation,hold,last_position) SELECT installation_ref,NULL,NULL FROM subathon_account_installation
```

## §11 Carried items and stated limits

> **Stated limit R832C7-1 (#832 C1).** The announcement store cannot distinguish an earlier internally consistent committed image from the latest one. This covers the loss of one or more complete tail units together with the L4 change that named them, so that L4 reverts to the matching earlier value, and the replacement of the store by an older consistent copy. If the ordinary S7 checks and any other applicable recovery gates pass, recovery may adopt that earlier image. A head that a lost unit cancelled may then return from the retained arrivals. A lost operation ID with no remaining evidence takes the fresh-command path (S3 step 5; S6 "absent"), subject to S3's current authority and basis checks, so its effect and audit can be committed again. A declared restore stays subject to the specification's Recovery review and its hold of pending outbound actions (specification v0.45 l.556); C1 does not itself provide that hold for announcements. The writer configures WAL with `synchronous=FULL` (sqlite-writer-v1 l.17–18), but no contract establishes power-loss durability or backup and recovery behaviour (sqlite-writer-v1 l.150–152; writer-transactions-v1 l.192–196). C1 l.127–129 defines only what counts as a confirmed commit.

> **Stated limit V832C7-1 (#832 C1).** C1 requires a complete L2 history anchored at L5 and at the unit L4 names, agreement of each L2 with its own L1, and agreement of L4 with the last L2 (S7 l.220–245; S10 items 5–7). It does not require recovery to prove that each L2's Hold transition agrees with the Hold in force at that position: a Resume that clears a Hold not in force, a `hold` cancel that claims to keep a different or absent Hold, or a `hold` cancel that issues a new Hold while one is in force. A gap-free history with such a transition can therefore authenticate unless the storage binding detects it. Only the last L2 feeds the recovered Hold (through L4), and each removed head is checked against its own L1. So an invalid interior transition leaves the recovered state as stored but goes undetected, and an invalid last transition with L4 agreeing is adopted as the recovered Hold. Follow-up: #1214.

C2 detects no consistent rollback and adds no cross-unit Hold transition check. `state_advance` compares L4 only
with the L2 at L4's own position. #1214 can still add its check: positions follow commit order (P3), every
`hold_after` and `hold_result` is kept, and nothing is pruned (§9).

**Carry item 2.** The SQL does not force a choice between the two step-number readings.
- *Partial unit with L1, after a restart.* R1's orphan1 (C1 l.225–228) and Q1's n2 = 0 (S6 l.201–203) both detect
  it, and both give Unavailable. Which step reports it is owner order, not SQL.
- *Terminal writer after `outcome_unknown`.* Admission is rejected (C1 l.73–76), so no SQL runs.
- *L1 and L2 without L3.* R1 does not scan L3, so this is a per-ID Unavailable at step 5.

**Other carry items.**
- Items 1 and 6 are covered in §1 and §9.
- Item 3: completeness is C1 l.239–245, with S10 items 5 and 7 at l.284–288 and l.291. L4's position is written in
  the same unit as its L2 (l.41, l.124–126; W2, W4). Re-check 7 note N1: an L3-only row (E20d, P7) is a per-ID
  Unavailable at step 5 only under a proved history, because R1 does not scan L3.
- Item 7: #1194 (arrivals) and #294 (issuer, owner turn) stay inputs. #609 is closed. Physical binding runs on
  #832's migration turn, after #402.
