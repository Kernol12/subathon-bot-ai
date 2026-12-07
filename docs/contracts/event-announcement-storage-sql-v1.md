# #832 event announcement management storage, unbound SQL v1

Tier A, contract stage C2 under advisor decision 832.34 item 3: the "independently reviewed unbound SQL" that the
trace [event-announcement-management-v1.md](event-announcement-management-v1.md) (C0, sha256 `a5095c52…943e1b`)
names as a gate at l.189–190, for S10 items 1–7 of the logical contract
[event-announcement-storage-v1.md](event-announcement-storage-v1.md) (C1). It binds to no catalog version and no
migration step (§10). Cites are `file:line` at main `bf6a4484`; `C1 l.n` names C1. Each statement is one exact UTF-8
value without a terminal `;`. In the §1, §5 and §6 blocks a blank line separates statements and a statement keeps
its line breaks; in the §2, §4 and §10 blocks each line is one statement.

## §1 Relations (S10 item 1)

Five new relations hold L1–L5. **Neither L1 nor L3 reuses an existing relation:** the milestone journal
(`sqlite_milestone_interruption_schema.hpp:24–31`) keys on a milestone track and kinds 1–3 (C1 l.297–298), and
`subathon_app_audit` has a foreign key to `subathon_app_operations` (`sqlite_v22_catalog.cpp:429`), whose rows this
unit does not own.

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
```

- **Immutability.** L1, L2, L3 and L5 accept no UPDATE or DELETE, and L4 accepts no DELETE.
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
- **Head form H** of an `EventAnnouncementAction` (`event_announcement.hpp:13–19`, `rule_actions.hpp:17–32`):
  - H = `01` ‖ S(event_ref) ‖ O(parent_ref) ‖ S(root_ref) ‖ (`00` | `01` ‖ K(cause)) ‖ K(action) ‖
    S(presentation_version_ref).
  - S(x) is a big-endian u32 length of 0–4096 followed by the bytes; for `presentation_version_ref` the length is
    1–4096 (`event_announcement_producer.cpp:29`). O(x) = `00` | `01` ‖ S(x).
  - K = S(rule_ref) ‖ S(rule_version) ‖ S(action_ref) ‖ S(action_version) ‖ big-endian u64 `position`.
  - H is injective and 40–49,219 bytes long.
- **References.** The operation ID, Hold, owner observation, actor and decision are raw bytes, 1–4096 each
  (`sqlite_milestone_interruption_detail.hpp:24`).
- **Retained result.** 3 bytes: `01` ‖ kind ‖ `01` (applied). Only an applied unit writes (C1 l.44–48).
- **Over a bound.** Encoding fails as in the sibling's `Frame::raw` (`sqlite_milestone_interruption.cpp:431–433`).
  That is a body failure with a known rollback: the command is Unavailable and nothing is written (C1 l.108–111).
  No new outcome is added.
- **Writer limits** (`sqlite_writer.hpp:48–55`; writer-transactions-v1 l.218–225). With an installation of at most
  4096 bytes (`sqlite_account_sessions.hpp:34`), Q1 and W1–W4 bind at most 266,819 value bytes (a maximal cancel)
  in 5 statements. Q1 returns one row of at most 4,313 value bytes (§12 evidence).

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
L4 row, a constraint, a trigger or a deferred key at COMMIT is an SQL failure with a known rollback
(writer-transactions-v1 l.174–176). So L1–L4 commit together or not at all, and never without L3 (C1 l.174–175).

## §5 Journal lookup and exact readback (S3 step 5, S6; S10 items 3, 4)

Q1 is the one read of S3 step 5. After a restart and S7 recovery it is also S6's exact readback. It binds, in
order: installation, operation ID, kind, choice, target, next, observed.

```sql
WITH k(i,o) AS (VALUES(?,?)), r(kind,choice,target,next,observed) AS (VALUES(?,?,?,?,?))
SELECT (SELECT count(*) FROM subathon_announcement_operations x, k WHERE x.installation=k.i AND x.operation=k.o),
(SELECT count(*) FROM subathon_announcement_effects x, k WHERE x.installation=k.i AND x.operation=k.o),
(SELECT count(*) FROM subathon_announcement_audit x, k WHERE x.installation=k.i AND x.operation=k.o),
j.decision, typeof(j.decision), length(j.decision), typeof(j.kind), typeof(j.choice), typeof(j.target), length(j.target),
typeof(j.next), length(j.next), typeof(j.observed), length(j.observed), typeof(j.actor), length(j.actor),
CASE WHEN j.kind IS r.kind AND j.choice IS r.choice AND j.target IS r.target AND j.next IS r.next AND j.observed IS r.observed THEN 1 ELSE 0 END,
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

Recovery is one read-only writer work, ended by `commit()`. R1 binds the installation. R2 binds each supplied
arrival's ordinal and H, then the installation; its text gains `,(?,?)` after `VALUES(?,?)` for each arrival after
the first, and it is skipped when there are no arrivals.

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
(SELECT count(*) FROM e WHERE e.position IS s.last_position AND e.hold_after IS s.hold)
FROM k LEFT JOIN subathon_announcement_state s ON s.installation=k.i

WITH a(n,h) AS (VALUES(?,?)) SELECT a.n FROM a WHERE EXISTS(SELECT 1 FROM subathon_announcement_effects e WHERE e.installation=? AND e.kind=1 AND e.target=a.h)
```

**R1's cells**, in order: c_init, c_state, `hold` with its typeof and length, p (`last_position`) with its typeof,
then n, d, lo, hi, bad, ops, mis, orphan1 and last. Let P = p, or 0 when p is NULL.

Recovery is **authenticated** only when every condition below holds. Otherwise, including when the work fails, it is
unauthenticated (C1 l.216–219).
- c_init = c_state = 1. `hold` is NULL or a blob of 1–4096 bytes. p is NULL or an integer of at least 1.
- n = d = ops = P, bad = 0, and either P = 0 or lo = 1 and hi = P. n distinct integers in 1…P are exactly 1…P, so
  the history is gap-free from L5 to the unit L4 names, with nothing outside it (C1 l.239–245).
- mis = 0: every L2 has the L1 it agrees with and an allowed Hold result (l.220–222, l.232–238).
- orphan1 = 0: every L1 has its L2 (l.225–226).
- L4 agrees with the last L2 (l.226–228): either P = 0 and `hold` is NULL, or P > 0 and last = 1.

R2 returns the ordinals of the arrivals that a committed cancel L2 removed, and recovery drops those arrivals (C1
l.212–213). Recovery adopts `hold` exactly (l.246). L1 results and L3 are not scanned (l.222–224, l.231).

## §7 Proofs

| Proof (C1) | Enforced at write | Checked at read |
| --- | --- | --- |
| P1 complete journal read; "unused" is authoritative (S3 step 5; S10 item 4) | One primary key (installation, operation ID) on each of L1–L3 | Q1 counts all three by that key in one transaction; absent only when all are 0 |
| P2 L1, L2, L3 and the result are one unit (S6; S10 item 3) | Deferred keys L1→L2 and L1→L3; agreement keys L2→L1 and L3→L1; L1 result CHECK | Q1: n1 = n2 = n3 = 1, both flags, result bytes |
| P3 gap-free L2 order from L5 to L4 (l.239–245; S10 items 5, 7) | `UNIQUE(installation,position)`; `effects_order`, `state_advance`; L4 key to L2 | R1: n = d = P, bad = 0, lo = 1, hi = P |
| P4 each L2 bound to its L1, agreeing with its kind and intent (l.220–222, l.232–238) | L2 agreement key; L2 Hold CHECK | R1: mis = 0 |
| P5 each L1 has its L2 (l.225–226) | Deferred key L1→L2 | R1: orphan1 = 0 |
| P6 L4 agrees with the last L2 (l.226–228) | `state_advance`; L4 key to L2 | R1: last, and the P = 0 rule |
| P7 per ID, no L2 or L3 without its L1 (S10 item 5) | Agreement keys L2→L1 and L3→L1 | Q1: n1 = 0 with n2 + n3 > 0 is Unavailable (E20d) |
| P8 L5 is a fresh start, not missing records (l.239–245) | `new_installation`; migration rows; L5 no-delete; L1 and L4 keys to L5 | R1: c_init = c_state = 1 |

The examples map as follows: E20 → mis, E20b → orphan1, E20c → last, E20d → P7, E20e and E20f → mis, E20g → n ≠ P.
R832C7-1's cases are not detected (§11).

## §8 Foreign keys, immutability, corruption (S10 item 6)

- **Foreign keys.** L5 references `subathon_account_installation`. L1 and L4 reference L5, and L2 and L3 reference
  L1. Foreign keys are on (sqlite-writer-v1 l.17–18).
- **Immutability.** L1–L3 are immutable after commit (§2). No statement in §4–§6 updates or deletes them.
- **Fail closed.** Constraints act only on writes, so the reads check again against a file changed outside the
  writer. Every returned cell is typeof- and length-checked before use, as in the sibling's guarded projection
  (`sqlite_milestone_interruption_detail.hpp:30–46`). `CASE … ELSE 1` and `IS` make a NULL comparison fail.
  Unreadable pages give an SQL failure: Unavailable, with no repair and no write.

## §9 Retention (S10 item 7; carry item 6)

**None in v1.** No statement deletes, and the triggers forbid deletion. Carry item 6 would allow pruning only of whole
units, and only after the arrivals port can no longer supply the removed head. That port's supplier (#1194) has no
contract, so the condition cannot be proved. A later retention contract must keep P3–P6 and the Hold in force at the
prune boundary. Without pruning, the Hold in force before position q is q − 1's `hold_after`, or no Hold at L5, so
#1214's proof stays possible.

## §10 Migration step (S10 item 8; 832.36)

The step stays with #832's migration-queue turn. It must:
- create §1's tables, run the two statements below for an existing installation row, then create §2's triggers;
- seal its version and the projection: five tables, their autoindexes and twelve triggers;
- add a control that `insert_installation` keeps its typed results and now also writes L5 and L4;
- upgrade every existing catalog reader to the new head.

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
- *L1 and L2 without L3.* R1 does not scan L3, so this is a per-ID Unavailable at step 5 (re-check 7 note N1).

**Other carry items.**
- Items 1 and 6 are covered in §1 and §9.
- Item 3: completeness is C1 l.239–245, with S10 items 5 and 7 at l.284–288 and l.291. L4's position is written in
  the same unit as its L2 (l.41, l.124–126; W2, W4).
- Item 7: #1194 (arrivals) and #294 (issuer, owner turn) stay inputs. #609 is closed. Physical binding runs on
  #832's migration turn, after #402.

**Capacity limit C2-L1.** R2 binds all the supplied arrivals in one work. Beyond the bound value budget (about 1 MiB
by default, at least 21 maximal heads), the work rolls back with a known outcome. Recovery is then unauthenticated
and fails closed until the queue or the limits change. R1 returns one row at any history length.

## §12 Dependency capabilities and evidence

| Capability | Status | Basis |
| --- | --- | --- |
| Foreign keys on; deferred keys checked at COMMIT | Contracted | sqlite-writer-v1 l.17–18, l.145 |
| SQLite ≥ 3.43.0, hence RETURNING (3.35) and CTE VALUES | Contracted floor; use observed | sqlite-writer-v1 l.21–24; `credential_storage.cpp:143`; `sqlite_account_sessions.cpp:1108` |
| Variable-length VALUES text (R2) | Observed | `sqlite_account_sessions.cpp:452` |
| Writer limits: 64 statements, 1 MiB bound and result values, 1024 rows | Contracted | writer-transactions-v1 l.218–225 |
| Trigger DDL (contains `;`) only on the compiled migration path | Observed | `sqlite_writer.cpp:115`, `:1091–1099`; `sqlite_clock_checkpoint.cpp:137–158` |
| Installation reference ≤ 4096 bytes | Observed default, configurable | `sqlite_account_sessions.hpp:34` |
| `RAISE(ABORT)` and a deferred-key failure ending in known rollback under the Qt driver | Unknown; observed only in the evidence check | Evidence |
| Power-loss durability; detecting an older consistent image | Unknown | R832C7-1 |

**Evidence.** `sql_check.py` runs this file's `sql` blocks with Python's `sqlite3` on SQLite 3.54.1. Its log is
under `build/evidence/832/c2-draft/` in the primary checkout. It is not a product test and earns no test credit.
