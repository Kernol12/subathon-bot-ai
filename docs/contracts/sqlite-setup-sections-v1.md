# SQLite setup sections v1

## 1. Scope

#1682 (rulings board.320, 321 and 324). One schema step stores saved setup sections as immutable revisions, and the
server uses the newest saved timer at every start and at the first Start. [Setup time](http-api-setup-time-v1.md)
(#1678) saves a timer over HTTP before the first Start and uses it without a restart. The only section that the code
knows is `timer`. The server file stays read-only.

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

A row is one save of one section: who saved it, when, and the complete section as text. Revisions count from 1 per
installation and section. Product code only adds rows. No row means that the section was never saved, revision 0.
The step keeps every earlier object, row and history byte and seeds nothing. It adds this table and one implicit
index with NULL SQL, 392 objects in all.

Step digest `9a2649f51477c164dae0c4feb879608e10a21e8edeb38b9ab97dd9e23edb8ffd`, prefix
`a37f23e276fed724da3037e95459b74aa5676982e8f58de11642a402c2d4fa12`. Limits {35, 55, 392, 4,391,528}, allowance
{68, 3,564, 860, 907,856}, fresh allowance {237, 8,804, 432, 453,951}.

Production creates the whole prefix only on proved empty or verifies v35. A database of an older version is refused
unchanged until #855. Only tests perform guarded advance and reopen on populated older heads. Every reader of
[scene drafts §7](sqlite-scene-drafts-v1.md#7-reader-inventory-and-catalog-controls), the image reader of #320,
[past days](sqlite-historical-display-v1.md) and the [rate state](sqlite-rate-sync-state-v1.md) retain their results
at v35. Each gate adds the exact `verified_v35`, never a range.

## 3. Effective configuration

The server file is read once and checked completely before any database is opened. An invalid file is refused as
before, even with a saved timer. The stored timer is one JSON object with the seven fields of the file's `timer` key,
including the server's own `timer_ref`, and nothing before or after it. It replaces the value of that key byte for
byte. All other bytes stay, and the result goes through the same strict decoder with the same limits. R, R2 and the
rules come from these effective bytes, so the first Start retains them and a restart compares them.

With a saved timer, other valid values in the file's timer value have no effect, before and after Start. After Start
every changed byte outside that value is `configuration.changed-after-start`, as before.

## 4. Reading at start

After the installation is verified and before the head policy, in the same writer work, the server requires the exact
v35 head and the installation in singleton 1. It asks whether another section name exists, then reads only the newest
`timer` row. Types, lengths and the remaining capacity are checked before the text is fetched. Older rows are never
read, and nothing is repaired, retried or replaced by an older row. A `SqliteWorkFailure` passes through.

| Case | Start |
| --- | --- |
| Never saved | The file alone, unchanged |
| Sound timer that fits the file | The effective configuration, published after the commit |
| Damaged newest row, invalid stored JSON or timer, or an unknown section | `store_refused` |
| Sound timer with another `timer_ref` than the file, or both together over 262,144 bytes | `invalid_file`: the owner can repair it in the file. The start prints `configuration.invalid (saved timer: invalid_value at timer.timer_ref)` or `configuration.invalid (saved timer: resource_limit, no key)` |

A refusal activates nothing, writes nothing and contacts no provider.

A save reads in the same way inside its own unit. It appends the complete timer as the next revision, only while no
timer state is stored. The effective configuration made from it is in force from the acknowledged commit on, before any
later work runs. An unknown commit puts nothing in force; the next start reads what is stored.
