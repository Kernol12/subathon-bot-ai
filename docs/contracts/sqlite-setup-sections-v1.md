# SQLite setup sections v1, revision 4

## 1. Scope

#1682 (rulings board.320, 321 and 324), #1774 (rulings board.352 and 1761.1), #1834 (ruling 1598.1) and #1817 (rulings
1817.14 and 1817.15) and #1959 (ruling 1959.1). One schema step
stores saved setup sections as immutable revisions, and the server uses the newest saved timer, rules and milestones at
every start and at the first Start. [Setup time](http-api-setup-time-v1.md) (#1678) saves a timer over HTTP before the
first Start and uses it without a restart. The owner saves one rule change before the first Start through
[Setup rules](http-api-setup-rules-v1.md) (#1761) and one milestone through
[Setup milestones](http-api-setup-milestones-v1.md) (#1834). [StreamElements setup](http-api-streamelements-setup-v1.md)
§6 (#1817) saves the confirmed channel. [Backup settings](http-api-backups-v1.md) §4 (#1959) save the automatic
backups at any time. The four file sections are `timer`, `rules`, `milestones` and `streamelements`.
The server also knows `backups` (§3) and `live_rules` ([§5](#5-rules-of-a-running-event-1944)), which the owner saves while the event runs (#1944). The server file stays read-only.

## 2. Catalog entry and row

Under the [successor catalog](sqlite-successor-catalog-v1.md) append v35 `setup-sections-v1` after v34
`rate-sync-state-v1`. One statement, LF between lines, no final LF.

```sql
CREATE TABLE subathon_setup_sections(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 section TEXT NOT NULL CHECK(typeof(section)='text' AND length(CAST(section AS BLOB)) BETWEEN 1 AND 64),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),
 document TEXT NOT NULL CHECK(typeof(document)='text' AND length(CAST(document AS BLOB)) BETWEEN 1 AND 262144),
 account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 4096),
 saved_utc_ms INTEGER NOT NULL CHECK(typeof(saved_utc_ms)='integer' AND saved_utc_ms>=0),
 PRIMARY KEY(installation_ref,section,revision),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

A row is one save of one section: who saved it, when, and the complete section as text. The original
five sections each count independently from 1, or 0 without a row. Section 5 continues the rules counter. Product code
only adds rows.
The step keeps every earlier object, row and history byte and seeds nothing. It adds this table and one implicit
index with NULL SQL, 392 objects in all.

Step digest `9a2649f51477c164dae0c4feb879608e10a21e8edeb38b9ab97dd9e23edb8ffd`, prefix
`a37f23e276fed724da3037e95459b74aa5676982e8f58de11642a402c2d4fa12`. Limits {35, 55, 392, 4,391,528}, allowance
{68, 3,564, 860, 907,856}, fresh allowance {237, 8,804, 432, 453,951}.

Production creates the whole prefix only on proved empty or verifies v38 (v35 before #1875, v36 before #1588, v37 before #445). A database of an older version is refused
unchanged until #855. Only tests perform guarded advance and reopen on populated older heads. Every reader of
[scene drafts §7](sqlite-scene-drafts-v1.md#7-reader-inventory-and-catalog-controls), the image reader of #320,
[past days](sqlite-historical-display-v1.md) and the [rate state](sqlite-rate-sync-state-v1.md) retain their results
at v35 to v38. Each gate adds the exact `verified_v35`, [#1875](storage-007-restore-v1.md) `verified_v36`, [#1588](sqlite-timer-adjustments-v1.md) `verified_v37` and [#445](sqlite-scene-publications-v1.md) `verified_v38`, never a range.

## 3. Effective configuration

The server file and the four file sections make the effective configuration. The file is read once and checked completely before any database is opened, except for the number of milestones
that an event can start with (§4). An invalid file is refused as before, even with saved sections. A stored section is
one JSON object with nothing before or after it. Valid whitespace inside it stays.

| Section | Document |
| --- | --- |
| `timer` | The seven fields of the file's `timer` key, including the server's own `timer_ref` |
| `rules` | The complete value of the file's `rules` key: both generation limits and every definition |
| `milestones` | The complete value of the file's `milestones` key as in revision 3: the server's own `track_ref` and at most 64 targets with their optional names |
| `streamelements` | The complete value of the file's `providers.streamelements` key: the confirmed `channel_id`, always present, and the `settlement_policy` in force |

Each newest document replaces the value of its key byte for byte, all together in the original file. With saved
milestones or StreamElements settings the value of `revision` becomes 3, because only revision 3 has names and revision
1 has no `channel_id`. Every older
file is valid as revision 3. All other bytes stay, and the file on the disk is never written. Only then
the size is checked, and the result goes through the same strict decoder with the same limits. R, R2 and the rules come from these effective bytes, so the first Start retains them and a restart compares them.

With a saved section, other valid values in the file's value of that key have no effect, before and after Start. After
Start every other change of the effective bytes is `configuration.changed-after-start`, as before.

The independent `backups` section holds exactly `{"interval_hours":"6","keep":"2"}` for six hours and two copies, in
that order and compact spelling for every pair. It uses the HTTP ranges. Only the newest row counts. Without a row use
the defaults. The section has its own revision, account and UTC milliseconds. It remains writable after Start, survives
backup and restore, and never enters the server file, its size or the retained event configuration. A bad newest row
refuses startup and image validation. An older program that does not know this name refuses the store.

## 4. Reading at start

After the installation is verified and before the head policy, in the same writer work, the server requires the exact
v35, v36, v37 or v38 head and the installation in singleton 1. It asks whether another section name exists, then reads only the newest
row of each known section. Types, lengths and the remaining capacity are checked before a text is fetched. Older rows
are never read, and nothing is repaired, retried or replaced by an older row or by the file. A `SqliteWorkFailure`
passes through, and no log holds a stored value.

| Case | Start |
| --- | --- |
| Never saved | The file alone, unchanged |
| Sound sections that fit the file | The effective configuration, published after the commit |
| Damaged newest row, invalid stored JSON, a section that is invalid in every file, or an unknown section. Such rules have for example a wrong exclusion or two different targets for one unit, such milestones the same points twice or more than 64 targets, and such StreamElements settings no `channel_id` | `store_refused` |
| Sound timer with another `timer_ref` than the file, sound milestones with another `track_ref`, sound rules with a target other than the file's `timer_ref` or `track_ref`, or an effective file over 262,144 bytes | `invalid_file`: the owner can repair it in the file |

`invalid_file` prints the kind of fault and its place in the effective file, for example
`configuration.invalid (saved timer: invalid_value at timer.timer_ref)`,
`configuration.invalid (saved rules: invalid_value at rules.definitions[0].actions[0].delta.target_ref)` or
`configuration.invalid (saved timer: resource_limit, no key)`. `saved timer:`, `saved milestones:`, `saved rules:`
and, only for the size, `saved streamelements:` name the section that does not fit: first the timer, then `invalid_value at milestones.track_ref`, then the size, then a
rule. A size over the limit with more than one section saved is `saved sections:`.

A refusal for a saved section activates nothing, writes nothing and contacts no provider. An older server program that
does not know a section refuses a store that has it as `store_refused`: one from before #1774 saved rules, one from
before #1834 saved milestones, one from before #1817 a saved StreamElements channel, one from before #1959 saved backup
settings, one from before #1944 the rules of a running
event ([§5](#5-rules-of-a-running-event-1944)).

The 64-milestone startup limit (#1781) is a separate check after the installation and saved sections are verified and
applied. It runs only when the application state read succeeds with no head. A new store can already have its schema
and installation identity. No event, clock, Host or provider connection starts on this refusal.

The [time](http-api-setup-time-v1.md), [rules](http-api-setup-rules-v1.md) and
[milestones](http-api-setup-milestones-v1.md) routes read in the same way inside their
own unit. They put the newest documents into the settings in force and go on only if every byte stays the same. A
section without a row replaces nothing. The routes of the backup settings check all five sections and compare only the
pair and revision of `backups` with those in force.

A save of a file section reads in the same way inside its own unit. It appends the complete object of the section being saved
as the next revision, only while no timer state is stored. The effective configuration made from it is in force from the acknowledged commit on, before any
later work runs. The save of a StreamElements channel appends its row together with the token and its audit row, and none
if the newest row already has this channel. An unknown commit puts nothing in force; the next start reads what is stored.

## 5. Rules of a running event (#1944)
Start keeps its exact effective file, reference R, R/file, timer configuration, clock binding and provider identities. Let N be the newest revision of `rules`, which is locked after Start. Before the first live save, the current rules are Start's at N. Every successful edit, including a removal, appends one `live_rules` row and advances the current revision by one through 9223372036854775807. No revision wraps. The row uses §2 with the installation, new revision V, complete compact UTF-8 `rules` object of HTTP setup rules §6.2, saving account and observed UTC milliseconds. The row is the audit. Replace just that value in Start's file. The object and resulting file each fit 262144 bytes. All FILE checks apply, including depth 16, targets and exclusions. The encoded RCF1 fits 32768 bytes. Both generation limits stay fixed.

Let L be the resulting file's version under FILE. In the same transaction retain the unlinked configuration documents L (RCF1 naming L) and L/file (exact resulting bytes), and arrival context `empty-` followed by lowercase hex SHA-256 of L, with document `empty.v1` linked to L. An existing record must agree exactly.

Startup, backup verification, restore and save read the newest live row as §4 says for the other sections. Without one, no live edit has been recorded. Otherwise require a started event, the verified Start bytes, V greater than N, a sound resulting file and all three retained values. Refuse the store or image on failure. No older row and no file replaces a damaged newest row.

The writer checks the current reference and revision and a fresh timer projection. Only active Main or Grace, including pauses, permits saving. Before Start, after finishing, during recovery review or without a usable clock, nothing is saved. A stale base or same-base repeat conflicts, even with the same command ID. Before Start and on finishing return conflict. A pending review, no clock or time, exhausted revision, failed verification or unavailable writer means unavailable. A command ID reserves nothing.

A known commit publishes one immutable current rules value before the next writer turn. Rollback publishes nothing. An unknown commit stops the writer and requires restart, which reads either complete version. A delivery that a provider does not repeat after a failure may be lost before it is recorded. Backups carry the rows and retained records in the database. Restore keeps the Start file. Servers that do not know this section reject it.

The writer orders saves and receipts. A new live support receipt stored after a save takes the rules of that save until the next save. An earlier queue time does not prevent admission. A receipt from a history page still records the Start configuration. No route of the program stores one yet, and the task that adds such a route binds it at its arrival too. The observed time and connection stay unchanged. Its activation references do not have to name the latest save. The first entry, receipt and linked modifier context use one configuration. A new retry attempt records its own arrival with its entry and leaves the original receipt unchanged. Replay, waiting work, review and recovery keep the recorded arrival. A new child or release takes the rules in force at its own admission. A recorded unit keeps its capture across a pause. Current authority, debt and cap still govern application. A refund uses the effects actually credited. The Start configuration still governs the clock, provider identity and connections.

The owner saves one live change through [setup rules](http-api-setup-rules-v1.md) §7 with live scope.
