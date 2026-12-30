# The record of a manual time correction · revision 1

#1588 part B, decisions 1588.1 to 1588.7. These paragraphs describe the storage agreement. Part C owns command execution and part D owns any change to HTTP retry promises. Nothing writes the table yet.

Append v37 timer-adjustments-v1 after v36. One row of subathon_timer_adjustments is both the private audit and the retained result of one accepted signed correction. Acceptance advances the correction revision even when Main and debt do not move. A result that is not accepted leaves no row and changes no revision. An accepted correction of zero, or one that the cap holds back completely, does leave a row. Never rewrite or remove a row, allocate a second result or create a financial reversal.

Require every column except reason, negative_policy and cap_ms. Check SQLite storage types after affinity. Store installation_ref and timer_ref as BLOBs of 1–4096 bytes for the bound clock. Store actor_ref, operation_ref, revision_before and revision_after as BLOBs of 1–256 bytes. Use the authenticated account, the client operation, the matched expected revision and a distinct issued revision respectively. Store permission_revision as the nonzero eight-byte big-endian unsigned graph revision. Record observed_utc_ms as signed INTEGER UTC milliseconds.

Store reason as NULL for absence or a BLOB of 0–256 decoded bytes. Preserve empty, zero and high bytes without normalization. These are private bytes, never a public label. Account deactivation, hiding a supporter or removing display data does not change this record. Retain the exact audit with the event. Authorized destruction of the audit and treatment of older archives require a separate retention decision.

Use positive INTEGER PRIMARY KEY root_revision and INTEGER root_ordinal equal to zero. Reference subathon_clock_evidence(revision,ordinal) by that pair. The existing root links the original and committed state tokens and configuration. Verify those links, the installation, timer and scoped operation when using the record. Never extend the frozen root. Always supply root_revision with the root of the same commit. If it were left out, SQLite would choose a number itself, and that number could belong to another root. Store cap_ms as NULL for no cap or a nonnegative INTEGER for the applicable cap.

Store observed-before and accepted-after values separately. For each suffix _before and _after use INTEGER columns main_ms, grace_ms and debt_ms, all nonnegative, phase (0 Main, 1 Grace), waiting (0 or 1) and lifecycle (1 Active, 2 Finished). Before must be Active. Keep transitions as a BLOB of 2–20,485 bytes, one observation batch per step followed by one editorial batch. Each batch starts with a count 0–4 followed by that many one-byte TimerTransition tags 0–5 in declaration order. Check exact framing and 1–4096 observation batches on use.

Use signed 64-bit INTEGER milliseconds for requested_ms, main_adjustment_ms and unapplied_ms and nonnegative INTEGER milliseconds for debt_repaid_ms, debt_added_ms and cap_limited_ms. For a negative request require INTEGER negative_policy equal to 0 for StopAtZero, 1 for CarryTimeDebt or 2 for RequireReview. Require NULL otherwise. Store actual changes separately from elapsed time. Verify the signs, balances and exact identities of timer-editorial-commands-api-v1 §4 without floating point or negating the signed minimum. The SQL constraints check only type, length, range, presence and simple comparisons. They contain no addition or subtraction, because SQLite turns an overflow into a floating-point number. The code checks the exact identities when it writes and reads the row.

Make (installation_ref,timer_ref,actor_ref,operation_ref) UNIQUE. Index (installation_ref,timer_ref,root_revision DESC) to find the latest correction without scanning other histories. Reject UPDATE, DELETE and any INSERT colliding on either identity with three BEFORE triggers that raise ABORT, including replacement by rowid. An exact repeat reads the original six numbers with disposition accepted, prerequisite none and warning null. That is the complete result. Do not return the audit, timer state or revision.

On every attempt check the current session and timer.adjust USE for the whole requested amount before lookup. Match decoded revision, signed amount, policy and reason including presence. Ignore correlation and JSON order. A changed intent conflicts. Check current permission for the stored effect before disclosure. An exact authorized repeat precedes today’s revision check and never writes. Refuse inconsistent evidence. On a miss compare the revision before observation, then recheck the same grant for request and actual effect at commit. Actual is Main adjustment plus debt repaid minus debt added. Commit the clock, debt, revision and record together or none. Never reapply on an uncertain result.

Encrypted backups include all rows in the committed cut. Restore preserves them and their original actors and results, rotates sessions and blocks correction through Recovery review. It never replays the rows. No later operation can be inferred from that image. A populated v36 store needs its matching older server, including a store with the earlier rights.

## Sealed values

Five statements add six objects: the table, its implicit index, the index `subathon_timer_adjustments_latest` and the triggers `_no_update`, `_no_delete` and `_no_replace`.
Step digest `8ee1a8bfe2abbf95074d6a2167ff299c70dd6973320cd3381df63ca7cab2cf9c`, prefix `622c34b186951b396a1b3d88429f7de6fa9f03a152e6de1d59c938858fb8e649`.
Limits {37, 55, 400, 4,808,421}, allowance {76, 3,564, 880, 933,544}, fresh allowance {245, 8,804, 442, 466,795}. Recognition takes {10, 1,009, 444, 5,074, 466,876}.

## Examples

The six numbers are requested, Main, repaid, added, capped and unapplied. A pair is Main/debt. Before is always active Main with Grace 73.

| Given | Expected |
| --- | --- |
| B01. ED02: +8 on Main 100, debt 5, cap 60, without a reason. | Main stays 100, debt becomes 0. (8, 0, 5, 0, 3, 0), a NULL reason and two empty batches. |
| B02. ED05: −150 on 100/7 with StopAtZero, without a cap and with an empty reason. | Finished at 0/7. (−150, −100, 0, 0, 0, −50), an empty BLOB. The editorial batch is MainExpired, then Finished. |
| B03. ED06: the same request with CarryTimeDebt and the reason bytes 00 FF. | Finished at 0/57. (−150, −100, 0, 50, 0, 0), the same transitions and exactly these bytes. |
| B04. ED08: the signed minimum on 1/0 with CarryTimeDebt. | Finished at 0/9223372036854775807. (−9223372036854775808, −1, 0, 9223372036854775807, 0, 0). |
| B05. References and reason of the greatest length, a negative UTC time and −1 on 100/0 with RequireReview. Also zero on 100/0, and +8 on 60/0 with cap 60. | Every byte stays. (−1, −1, 0, 0, 0, 0), (0, 0, 0, 0, 0, 0) and (8, 0, 0, 0, 8, 0). All are accepted. An empty reason is not an absent one. |
| B06. One value of a sound row is wrong or missing, or its root does not exist. | The constraint of that column refuses it and no row stays. |
| B07. Another insert with the same operation or the same root, also as REPLACE, an UPDATE or a DELETE. | Each is aborted and exactly the first row stays. |
| B08. The same operation of two accounts, the later root with the earlier time. | Each full key finds its own row and the greatest root is the newest one. Both reads use their index without a sort. |
| B09. A started store with one row goes through an encrypted backup and a restore. | Every byte of the row stays. The epoch is new and the copy waits for its review. |
