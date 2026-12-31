# STORAGE-007 · A restored copy starts in Recovery review · revision 4

This contract joins the stopped restore command, SQLite, startup and the review service. It follows specification v0.45 §§4 and 16, board.383 §5, board.386 and decision 1875.1.
The cited storage and session contracts supply requirements. Source observations are from inspection at 90d1dd53. The examples below are required results. Live provider coverage and crash durability remain unproved.

## 1. The folder names the copy

Before creating anything, #326 draws a fresh random 32-byte identifier. R is its encoding as 64 lowercase hexadecimal digits.
The operator chooses the parent. The command creates a private `restore-unfinished-<R>` there and publishes it as `restored-<R>`. It refuses existing destinations and keeps the previous installation, keys, request records and backups intact.
The service and workers stay stopped during restoration. Protect the parent against concurrent changes, use one filesystem and mount the parent in a container. The service path must retain the final folder name.
Program checks the resolved database folder before opening anything for writing, including the lock. For an absent file it resolves the parent. A missing restored path must fail even if its parent cannot be resolved.
* A folder starting with `restore-unfinished-` always fails, even with a sound store.
* In `restored-<R>` the database must already exist. Require a regular, nonempty file, the exact current schema, the intended installation and the newest restore row matching R. Never create, migrate or seed there.
* Other folders use ordinary startup. A restore row there always fails. A link to an existing file selects its real folder. An unresolved link cannot create a store.

Keep #1887's lock checks. Validate the store under the lock. Missing, inconsistent or unreadable restore evidence cannot confer access. A different disk with an exact clone of the same identity cannot be distinguished by R.
The folder name is the only publication mark. There is no extra argument, lock directory, switch record, server setting or permission.

## 2. The one schema change

Append v36 `restore-review-v1` after v35. Preserve every earlier step and add one empty table, `subathon_restores`. Enforce the following stored types, lengths and nullability.
* `ordinal` is a positive INTEGER PRIMARY KEY. Append at one or the previous maximum plus one. Refuse overflow. The greatest ordinal selects the row for this copy.
* `restore_ref` is a unique non-null 32-byte BLOB referencing `subathon_restore_markers.marker_ref`. It contains the bytes of R.
* `restored_utc_ms` records the restore time in non-null INTEGER UTC milliseconds.
* `highest_receipt` is NULL if the copy has no receipts. Otherwise it holds the greatest receipt ID as a nonzero eight-byte big-endian BLOB. Check the allocator against that maximum in the transaction.
* `highest_group` is a non-negative INTEGER: the highest queue position in `subathon_milestone_groups` and `subathon_milestone_edit_occurrences` together, or 0 if both are empty.
* `decision_ref` and `actor_ref` are BLOBs of 1–4096 and 1–256 bytes respectively. `decided_utc_ms` is INTEGER UTC milliseconds. All three are NULL while waiting and all three are present once decided.

Keep earlier rows even on a second restore of a waiting copy. Never inherit a prior decision. A later session rotation must remain possible, so the row does not duplicate installation, epoch or revision. A newest row without a decision whose marker is cleared contradicts itself. Startup refuses it as “Restored copy in wrong folder.”, the restore transaction refuses it, and `check-backup` fails as for a database that could not be verified. An older row may be in this state after a later decision.
Each retaining reader accepts v36 only by its exact witness. The v37 and v38 readers retain v36 by its exact witness. Ordinary production startup now creates or verifies release 1 of catalog format 2, which has this table (#738). A proved empty ordinary store receives the whole list. With the program of version 36 an ordinary v36 store verifies without advancing. A program of version 37 or 38 refuses such a store before it opens it for writing (STORAGE-008, U01). Populated older stores stay unchanged with their matching program until #855.
The table and unique index take 392 objects to 394. One inspection takes 394 + 36 + 3 = 433 rows. One create and one history append take fresh statements from 237 to 239 and fresh rows to 435 (sqlite-successor-catalog-v1 §8a).
A v35 program cannot recognize v36, and a v36 program refuses an older store in a restored folder. Older binaries and ordinary writer opens may change journal mode and side files. A version refusal before writable open preserves the database and WAL. Shared memory may appear or change.

## 3. Only an acknowledged transaction permits handover

Require trusted provenance and a complete archive authenticated through the final frame and EOF. The recovery key is never retained. Check the staged image, schema, integrity, foreign keys, installation, effective configuration, clock and credentials. SBKP v1 has no asset files, so restore does not decode scenes or check assets until #774 adds files to backup and restore together before the first upload. #326 refuses a backup without an owner.
Under exclusive use of the unfinished copy, start one transaction on its Qt writer. Compare the complete expected installation, prior restore evidence and receipt maximum. Refuse damaged data, exhausted limits or missing time.
Draw a fresh epoch and revision. The epoch must differ from the current one and every installation epoch captured by any stored session, including expired and revoked ones. Reject reused R and unchanged revision.
Call `SqliteAccountSessionUnit::replace_installation_epoch(expected, epoch, revision)` exactly once and require `staged`. Insert R as an uncleared restore marker, append the waiting row and commit together. Roll back on failure before commit.
Only normal completion of this exact work with `committed`, `WorkError::none` and its matching result authorizes publication. A committed row alone cannot prove acknowledgment (sqlite-account-sessions-v1, case AS11 and session-clock-v1:177–178).
If the result is uncertain, stop and leave the candidate unfinished. After an unknown outcome close the failed writer. Never replay, promote by inspection or reuse that folder. Start again from the archive in a new folder with a new R.
The same image check returns the restore facts, effective configuration file and presence of an owner after every credential passes. After acknowledgment close the writer, repeat that check on reopen, require the expected waiting row and changed installation epoch and revision, close cleanly and leave a self-contained database. Flush each file and directory from the bottom up. Rename without replacement and sync the parent last. Only then hand the service path to the operator.
A visible rename before parent sync does not prove durability. If publication is uncertain, withhold the handover. A surviving complete copy is still blocked for review.

## 4. Which work came from the backup

Let H be the newest row's highest receipt. An action with a receipt is archived exactly when its root receipt is at most H. NULL means no receipts were archived. Compare unsigned IDs without signed conversion (sqlite-receipts-schema-v1:74 and server/src/sqlite_receipts.cpp:757–779).
A delivery job or application milestone group names its application operation by scope and reference. For independent work use that operation's receipt. For chain work follow the unit to its installation and root, then take the event at ordinal zero. An interrupted first attempt before chain publication carries its own receipt (rule-chain-state-v1 §§3, 6).
A descendant inherits its root even when its receipt was allocated after the restore. Missing or contradictory required facts never establish new work. Being above H alone never authorizes execution.
A target edit also creates milestone groups and jobs. They have no receipt, and none is invented. Such a group is archived exactly when the queue position of its occurrence is at most `highest_group` of the newest row, and its jobs follow it.
Keep queued, failed, uncertain and in-flight archived work held across restart and continuation. Treat a send interrupted in flight as uncertain. Preserve terminal deliveries. Hold archived outbound jobs and automation, including descendants and uncertain sends, across continuation. This hold never prevents ordinary processing of received support. #942 implements this classification before the first sender.
For H = 8, a job rooted at 6, a group rooted at 7 and a chain rooted at 8 stay held. Child 10 of root 8 stays held too. Independent root 9 falls outside this hold. With `highest_group` 5, an edit group at position 5 stays held and one at 6 falls outside.

## 5. Sessions, links and requests

Epoch mismatch revokes normal and remembered sign-ins on every client. Preserve session records and reject earlier tokens, acceptances, clock handles and queued requests. Bind a fresh session clock before allowing new sign-in (session-resolution-v1:225–226).
Accounts, roles and passwords revert to the backup. Everyone signs in again without separate owner confirmation. Review must warn about that rollback and show the backup date. After Start that date is the UTC of the last saved clock state in the copy. Before Start the review names only the time of the restore.
Leave setup codes unchanged. Their original 15-minute lifetime and owner restriction apply. The future recovery-code consumer must address codes spent after the backup that appear unused again.
Keep viewer and overlay grants unchanged. Viewer links default to 30 days and overlay links default to no expiry. After review their saved expiry and revocation rules apply. Warn that a link replaced since the backup can work again and let the owner replace it (specification, line 455).
End live requests and authorization attempts. Retain recorded IDs, receipts, conflicts and incomplete operations for reconciliation under their original retry rules. Keep incomplete intake pages held. An ID alone cannot authorize a retry. Leave backup request files at the old site and use fresh IDs here.
With one normal and two remembered sessions at E and a link at generation 7, rotation to F leaves zero usable sessions and generation 7. Restart still finds F and 7.

## 6. Stop points and startup

Check every start before activation. Refuse an unproved decision. A verified wait admits only a restricted activation, otherwise retain the S7 refusal. No restore command ships until #1877 and #1878 work. The ordinary timer review latch can already reach ready, so it cannot enforce this refusal (server/src/program/startup.cpp:203–225 and program.cpp:26–40).
For a restore refusal, return `store_refused` and exit nonzero. Print one fixed reason before `store.refused` without a path. Use “Restored copy unfinished.” for unfinished folders, “Restored copy in wrong folder.” for absent or mismatched restored evidence, and “Restored copy requires Recovery review.” for a verified wait. A matching newest row with an unproved decision also refuses with “Restored copy requires Recovery review.” A damaged store or another schema in a `restored-<R>` folder refuses with “Restored copy in wrong folder.” A refused lock keeps its own line.
An offline `check-backup` that passes all checks on a waiting image also reports “Restored copy requires Recovery review.” An image whose newest row holds a decision gets no line. It grants no access. An incomplete or failed check must never claim a verified wait.
These results apply on both the first and second start. A v35 binary does not recognize the reserved names. Its guarantee covers a complete v36 database only. Never point it at staging or a missing file.

| Where work stopped | What remains | What this program does | What v35 does |
| --- | --- | --- | --- |
| The selected disk is absent or wrong. | The final file is missing or the identity differs. | It refuses the restored path. | It lacks a folder check and can initialize an empty path or open its own version. |
| Creation or validation stopped. | The unfinished folder is empty or partial. | It refuses before writing. | It cannot enforce staging isolation. |
| The transaction stopped before commit or rolled back. | The unfinished copy contains v36. | It refuses even after rollback. | It refuses v36. |
| Commit landed without an answer. | The waiting row may be visible in staging. | It refuses and never retries there. | It refuses v36. |
| Acknowledgment arrived before the rename. | The verified copy still has the unfinished name. | It refuses. | It refuses v36. |
| The rename or final sync was interrupted. | Either name may survive. | Refuse staging and missing targets. Keep any surviving published wait restricted or refused. | It refuses any complete v36 copy. |
| Publication finished or the copy was moved. | The newest R matches or disagrees. | Require the matching R on every start. Refuse a moved copy and never rotate again. | It refuses v36. |
| The decision was interrupted. | The review or a decision survives. | Keep an undecided copy restricted or refused. Only a proved decision permits ordinary startup. | It refuses v36. |
| The decision is proved. | The same R and the recorded decision remain. | Only a decision-aware build permits normal service. | It refuses v36. |

## 7. Producers and continuation

Keep all producers stopped until ordinary startup after Continue. Neither a marker nor a clock latch alone enforces this.

| Producer | What later builds may do |
| --- | --- |
| Twitch EventSub and StreamElements Astro receive support. | Keep both providers offline until ordinary restart, then recheck grants and scopes and require reauthorization after uncertain Twitch refresh. |
| Live intake, history and review can credit support. | Say before Continue that the providers were offline and that support missed since the backup needs manual entry. Process eligible saved support once as on restart and new support normally, suppress repeats, hold conflicts and reconcile any future history import separately. |
| Heartbeats, Start, manual pause and manual corrections change time. | Block ordinary writes and wakes until continuation. Require separate authority for correction and prove that route reaches the server before the restore command ships. |
| Deadlines and real-time effects advance. | Compare the deadline on read and at decision. Ordinary entry enforces it. #225 owns modifier recovery including restores. |
| Resume can release deferred credit. | Hold the callback and first credit until all applicable holds and eligibility checks clear. |
| Milestones, rule children, presentations, chat and delivery produce work. | Hold generation and dispatch through review. #942 must protect archived outbound work after continuation before any sender ships. |
| Viewer and overlay links serve projections. | Block reads, issue and replacement through review. Valid saved links then resume without rotation. |
| Automatic backups run as child processes. | Schedule them only after normal service resumes, using this site's records. |
| Rate synchronization wakes and sends requests. | Preserve valuations and provider waits. Resolve interrupted attempts as uncertain before normal scheduling. |
| Trial events and rule previews execute simulations. | Block them through review and keep them isolated thereafter. |

* **#326** owns validation and publication under §§1–3. It may rely on the internal transaction and startup refusal. End a child process at each restore step and force failures of writes, flushes and rename. Test both sides of the transaction and its rollback without pausing inside it. Check missing and wrong folders at both starts. Rehearse an unmounted or wrong disk with Docker before offering the command. These tests do not prove survival of power loss.
* The newest open restore holds the copy even before Start. Show no timer then. Otherwise preserve Main or Grace and independent pauses. Waiting 45 seconds leaves 90 saved seconds unless the fixed end wins.
* #1877 owns restricted desktop review and one authorized, revision-checked Continue that records the decision and clears every open marker atomically. Restart normally after commit. Elapsed counting and individual jobs remain later work.

## 8. Reading and continuing a published copy

Only the current protected owner may read or continue. These are recovery operations under AUTH-03 and need neither a timer grant nor a second fresh sign-in. Check the policy pin, installation, session, account and ownership inside each writer transaction. Missing, revoked or expired sessions are unauthorized, another account is denied and unproved facts are unavailable. Signing in works as on every start, with the ordinary grants of the owner.

Read without writing. Show whether the copy waits or has been continued, and the restore UTC. After Start also show the saved lifecycle and phase, Main and Grace milliseconds, whether Main or Grace awaits confirmation, the independent pause reasons, the UTC of the saved clock (the heartbeat if present, otherwise the observation of the head), the fixed end if configured, and whether the current UTC has reached it. Before Start there is no timer and no such date. What is the same for every restore is text of the page and not part of the answer: accounts, roles and passwords are those of the backup, a replaced link may work again, the providers were offline, missed support is added by hand, and old messages are not sent again.

The revision is 32 bytes over R, the head token or its absence, and everything the read shows. It leaves out the moving UTC. So when the fixed end passes after the read, Continue asks for a new read. Damaged clock evidence, a pending keyed review and an unavailable time never permit continuation.

Continue takes the expected revision and no operation ID, because a restored copy has only this one decision. In one transaction it writes to the newest row a decision_ref of the three ASCII bytes RC1, the 32 bytes of R and the revision, actor_ref from the authorized account and decided_utc_ms from the trusted current time, and it clears every open marker with that decision_ref. Earlier rows and clearances, sessions, epoch and clock stay as they are.

A stale revision is a conflict and writes nothing. Once the copy is continued, every further Continue of the owner answers continued and writes nothing. Only a clean commit confirms the decision. After an unknown commit give no success and stop. The next start finds the decision or the wait in the store. Never use this rule for an unfinished restore.

Ordinary service on a restored copy requires in its newest row a decision_ref of this form for this R, the identical clearance on its marker and no open marker anywhere. An older row may be undecided. A running restricted server never becomes an ordinary one.
