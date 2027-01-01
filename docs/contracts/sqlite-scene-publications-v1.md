# The record of a published scene · revision 1

Part A only. #445 part A, decision board.425. These paragraphs describe the storage agreement for [scene document §6](scene-document-v1.md). Part B owns the writer. Nothing writes the table yet.

Append v38 scene-publications-v1 after v37. One row of subathon_scene_publications is an immutable live selection, its history entry, private audit, retained intent and result. The greatest ordinal for that installation and scene is live. A restore appends a new publication for the exact earlier pair. Neither operation edits a draft, rewrites history, resets a clock or replays an action. A refusal leaves no row.

Use a positive INTEGER PRIMARY KEY ordinal, supplied explicitly in increasing commit order across the store. Never use time for ordering. If the ordinal is left out or NULL, SQLite chooses a number itself, also with NOT NULL, and no row can refuse this. The writer of part B must always supply it. All columns are NOT NULL except expected_id, draft_id and source_id. Check SQLite storage classes after affinity. Use BLOB installation_ref of 1–4096 bytes and BLOB scene_id, publication_id, revision_id, actor_ref, operation_ref and present optional IDs of 1–256 bytes. Never shorten an ID.

Use INTEGER route 1 for publish with only draft_id present and 2 for restore with only source_id present. Set expected_id to the prior live publication, or NULL only for proved absence on a first publish. A restore always has an expected_id. Neither source_id nor expected_id may equal the fresh publication_id. Record signed INTEGER utc_ms and the nonzero eight-byte big-endian permission_revision BLOB.

Store the exact frozen UTF-8 text as BLOB frozen, its INTEGER byte_length equal to its length from 1 to 8,388,608, BLOB sha256 of 32 bytes and INTEGER projections from 0 to 7 with timer, progress and presentation bits 1, 2 and 4. The writer later verifies the digest, frozen document, pinned dependencies and actual projection needs. Private evidence stays out of the frozen text.

In order make UNIQUE (installation_ref,scene_id,ordinal), (installation_ref,scene_id,publication_id), (installation_ref,scene_id,publication_id,revision_id) and (installation_ref,actor_ref,route,operation_ref). These four implicit indexes support latest and earlier entries, exact identity, source pair and scoped retry. An authorized identical retry returns the original publication_id and revision_id before checking today’s heads. Changed intent conflicts.

Within the same installation and scene use foreign keys to subathon_scene_revisions for revision_id and for (draft_id,revision_id), and to this table for expected_id and (source_id,revision_id). The two pair keys already cover the key of revision_id, so no single row can show it alone. P1 pins its text. Reject UPDATE, DELETE and any INSERT colliding on ordinal, publication or operation, including REPLACE by rowid, with three BEFORE triggers that raise ABORT.

Part A only. This step adds no publication writer, route, command, capability or automatic upgrade. Preserve earlier history, drafts and recorded bases exactly. A base may name a publication that no row holds. Part B owns current permission and head comparisons, compatibility, freeze, atomic append, uncertainty and checking the live base on fresh draft creation. A populated v37 store needs its matching older server.

Encrypted backups include all rows in the committed cut. Restore preserves them and adds no publication.

## Sealed values

Four statements add eight objects: the table, its four implicit indexes and the triggers `_no_update`, `_no_delete` and `_no_replace`.
Step digest `54a78ca9ee5c48689e60e3e14f45882b4d46a7b5d9264da213daa781fdd24c7b`, prefix `111aaf9a1aa19198c2ac77c9c16c75425ae6e17b91450ecb0bf3211d9e692bd5`.
Limits {38, 55, 408, 5,024,409}, allowance {81, 3,564, 898, 952,522}, fresh allowance {250, 8,804, 451, 476,284} of at most 256 statements. Recognition takes {10, 1,009, 453, 5,177, 476,365}.

## Examples

One installation and scene S unless named. Its draft D has the revisions A and then B. P→A is publication P of revision A.

| Given | Expected |
| --- | --- |
| P1. The sealed step in the catalog. | Entry 15 is version 38 with four statements, 408 objects and the two digests above. |
| P2. Ordinal 1 publishes P→A from D with operation X, without an expected publication. | After a reopen only P→A is live, every byte stays and X finds P, A. |
| P3. Then 2, Q→B expecting P, and 3, R→A restored from P expecting Q, again with operation X. | R→A is live and the history is R, Q, P. The draft stays at B. X finds P, A as a publish and R, A as a restore. |
| P4. One value of a sound row is wrong or missing. The frozen text has 0, 1, 8,388,608 or 8,388,609 bytes. | The constraint of that column refuses it and earlier rows stay. The lengths 1 and 8,388,608 are accepted. |
| P5. A revision that is absent or of another draft, an expected publication of another scene, or P with B as the source. An UPDATE, a DELETE, or an insert or REPLACE with a stored ordinal, publication or operation. | Each is refused and every stored byte stays. |
| P6. The same operation of two accounts around another scene, with falling times, and a fresh row that is rolled back. | Each account finds its own pair. The ordinal decides, and the earlier publication is live again. The reads use their index without a sort. |
| P7. A started store with one row goes through an encrypted backup and a restore. | Every byte of the row stays. The epoch is new and the copy waits for its review. |

## Writer · revision 2

Release 1 of format 2 retains the table. In one writer transaction the server checks the pinned policy, installation, current session and enrolled owner before protected reads and again before commit or replay disclosure. An identical authorized retry returns the stored pair before head checks. Different intent at the same installation, account, route and operation conflicts. A fresh publish selects exactly the saved draft head. A restore selects exactly a stored publication and revision. Both compare the expected live publication, recheck compatibility and dependencies, freeze with a fresh server publication ID and append one row with an explicit store-wide ordinal. The row commits the bytes, length, digest, projections, private audit and result together. A refusal changes neither head. Only a confirmed commit or confirmed replay returns success. Uncertainty permits no automatic retry.

The initial internal browser profile covers a validated empty forest with no styles, required features, external references or media, browser alone and proved empty binding and asset closure. It retains the exact canvas and label and needs no projections. Missing evidence for the selected profile is unavailable. Known unsupported requirements are refused. Other outputs and content remain required before their use.
