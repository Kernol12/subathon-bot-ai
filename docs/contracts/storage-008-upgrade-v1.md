# STORAGE-008 · Explicit upgrade · revision 3

Only a person may initiate an update with the server and workers stopped. Before conversion require a complete pre-upgrade backup made after the stop by the old program, compatibility and downtime information and terminal confirmation. Keep the original store for the matching old program. Never restore automatically. This revision exposes no command.

Let H be the observed schema, N the compiled head and F the oldest supported schema. Startup never upgrades a populated store. After folder and lock checks, before writable open, read the latest history version. With any journal beside the database, also an empty one, the read gives no clear answer and nothing is opened. With WAL frames read normally in read-only mode. Otherwise read immutably. Only if the version differs from N inspect the compiled history in that same read transaction and roll it back. After an immutable read is closed check the side files again. A different answer drops the result.

On a proved version refusal preserve the database and WAL byte for byte and create neither. Shared memory may appear or change. Keep the lock and restored-folder messages first. Otherwise print one line before store.refused. For an inspected older prefix say ‘This database needs its matching older server.’ For history proved beyond N say ‘This database needs a newer server.’ In every other case, including an inconclusive read, continue through every existing startup check.

Only a stopped upgrade holding the locks and verified backup or a stopped restore holding an authenticated archive may advance its own unpublished, unfinished copy. Neither is connected here. F is absent until #738 pins the streamer installation’s schema and witnesses. Without F refuse all conversion. Require F ≤ H < N and a sealed additive suffix. Never rebuild or accept a caller’s catalog. H = N needs no upgrade regardless of origin.

Apply the entire suffix in one fenced transaction, appending one history row per step. Require a normal acknowledged commit with the exact result for N and N−H steps. Close, reopen, verify N with zero steps, close and flush the database and folder. Any failure or uncertainty leaves this copy unfinished forever. Never infer success from a later read. Verification alone never publishes a folder.

Preserve the installation, accounts, sign-ins, epoch, credentials, clock, support, decisions and holds. Upgrade creates no restore row or review and refuses a waiting or unproved restore. A continued copy keeps its matching folder identity. A restore still requires its own new epoch, marker, waiting row and Recovery review. The examples use head 38. Only the two attempts to advance use a test floor, 37 and also 36 and 35.

## Examples

| Given | Expected |
| --- | --- |
| U01. Start a populated older database through serve and command with H=37. | Refuse before writing with “This database needs its matching older server.” The reason is feature_not_implemented. |
| U02. Start a database beyond this program as in U01. Append version 39 to 38 with unique ID future and a blob of 32 repeated synthetic bytes. | Refuse with “This database needs a newer server.” The reason is unsupported_version. |
| U03. Start a committed older store as in U01 with the change to 37 only in WAL over main 38. | Refuse as in U01 and keep both files exact. The WAL keeps its frames, their length and their bytes, and a later reader finds version 37 in a separate copy. |
| U04. Start a current store through serve with its installation only in WAL. Use Rig::migrate at 38 and commit I, i, j for installation, epoch and revision. | Accept the committed installation. Expect ready, one activation, current 38, target 38, applied 0 and the same identity after drain. |
| U05. Start the clean older image through serve and command under R04’s restored name with H=37. | Preserve “Restored copy in wrong folder.” and the original bytes. |
| U06. Ask the private step to convert 37, and separately 36 and 35, with its production default. | Refuse before opening with no runner completion or report, history 1–37, 1–36 or 1–35 and no table of publications, for 36 and 35 also no table of corrections, for 35 also no restores table. |
| U07. Advance a started copy through the private step with F=H=37, and others with F=H=36 and F=H=35, Main 3,600,000 ms, Grace 120,000 ms and two credential rows. | Commit current 38, target 38, applied 1 from 37, 2 from 36 and 3 from 35, then verify 38,38,0 and finish flushed. Preserve every prior row and add only the sealed history row 38 and the empty table of publications with its four indexes and three triggers, from 36 and 35 also history row 37 and the empty table of corrections with its two indexes and three triggers, from 35 also history row 36 and the empty restores table with its index. |
| U09. Advance another U07 copy and lose its actual COMMIT answer. | Withhold success even if the commit landed. Expect outcome_unknown and uncertain_outcome, no report, no second open and no retry. |
| U11. Start the older store as its old server leaves it, in WAL mode without side files, through serve and command. Start it again with an empty journal beside it. | Without the journal refuse as in U01, keep the exact database and create no WAL. With the journal refuse with store.refused and name no version. |
