# SQLite historical display v1

## 1. Scope

#1574, specification §9 and FX-03, ruling 1574.2. One schema step holds the inputs of a past-day display
conversion, and one store keeps the fetched rates of past days. #408 (`historical_display.hpp`) calculates every
display value when it is read. No result is stored. #1595 writes and reads the first two tables, which stay empty
here. #1575 fetches the rates. No award, score, milestone, refund, hold or effective rate changes.

## 2. Catalog entry and rows

Under the [successor catalog](sqlite-successor-catalog-v1.md) (SC) append v33 `historical-display-v1` after v32
`scene-drafts-v1`. Each block is one statement in order, LF between lines, no final LF.

```sql
CREATE TABLE subathon_reporting_currency(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>=1),
 currency BLOB NOT NULL CHECK(typeof(currency)='blob' AND length(currency)=3 AND CAST(currency AS TEXT) GLOB '[A-Z][A-Z][A-Z]'),
 actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 256),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 operation BLOB NOT NULL CHECK(typeof(operation)='blob' AND length(operation) BETWEEN 1 AND 256),
 PRIMARY KEY(installation_ref,revision),
 UNIQUE(installation_ref,operation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

```sql
CREATE TABLE subathon_manual_history(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 day INTEGER NOT NULL CHECK(typeof(day)='integer'),
 src BLOB NOT NULL CHECK(typeof(src)='blob' AND length(src) BETWEEN 1 AND 64),
 dst BLOB NOT NULL CHECK(typeof(dst)='blob' AND length(dst) BETWEEN 1 AND 64 AND dst<>src),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>=1),
 decimal BLOB CHECK(decimal IS NULL OR (typeof(decimal)='blob' AND length(decimal) BETWEEN 1 AND 512)),
 actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 256),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 operation BLOB NOT NULL CHECK(typeof(operation)='blob' AND length(operation) BETWEEN 1 AND 256),
 PRIMARY KEY(installation_ref,day,src,dst,revision),
 UNIQUE(installation_ref,operation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

```sql
CREATE TABLE subathon_history_days(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 provider BLOB NOT NULL CHECK(typeof(provider)='blob' AND length(provider) BETWEEN 1 AND 256),
 configuration BLOB NOT NULL CHECK(typeof(configuration)='blob' AND length(configuration) BETWEEN 1 AND 256),
 requested_day INTEGER NOT NULL CHECK(typeof(requested_day)='integer'),
 batch BLOB NOT NULL CHECK(typeof(batch)='blob' AND length(batch) BETWEEN 1 AND 532480),
 PRIMARY KEY(installation_ref,provider,configuration,requested_day),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

Days count from 1970-01-01, times are UTC ms. Keep all prior objects, rows and history bytes. The step adds
these tables and five implicit indexes with NULL SQL, 388 objects in all. Nothing seeds a row. Without a
reporting row the `currency` of the server file applies, also after the file changes before Start. A failed read
is never such an absence. A NULL `decimal` removes the manual rate from that revision on. Earlier revisions stay.

## 3. Past-day batches

`server/src/sqlite_history_day.hpp` is the interface. The key is installation, provider, configuration and
requested day. The configuration names one version of the currency list, and #1575 asks for the whole list in one
request. A new version is a new key. The first success per key stays. A failure or an empty reply stores nothing.

`batch` is `HDY1`, provider, configuration, requested date, admitted codes, omitted codes, groups. Counts and
lengths are unsigned big-endian 32-bit values. Provider, configuration and each ROB1 body carry a length, each list
a count. Codes are three ASCII bytes, dates ten (`YYYY-MM-DD`, years 0001–9999). A group is its returned date and the
ROB1 bytes of the unchanged observation (at most 32,768, 24,576 logical). The largest batch takes
4 + 2 × (4 + 256) + 10 + 3 × 4 + 2 × 256 × 3 + 16 × (10 + 4 + 32,768) = 526,594 bytes.

Only the provider `Frankfurter/ECB` is defined. A write and a read both require:

* 1–256 distinct sorted A–Z codes with one besides EUR, at most 256 with EUR. Returned and omitted codes split them exactly.
* 1–16 groups with distinct days, each with quotes from EUR. A quote of EUR itself is 1. No code twice in the batch.
* Per observation the group's date as source date text, the key's provider and configuration, distinct observation
  IDs, one request, one evidence and the same known fetch time. An unknown publication time stays absent.
* At most 24,576 logical bytes for all groups together, counted as the adapter counts one reply: per group its
  references, date and 8 for the fetch time, per rate its codes, spelling and the digits of numerator and denominator.

A write also requires a requested day before `today`. Returned days outside the window of #408 are kept, and #408
rejects them. Its exact decimal spelling, order and references come back unchanged.

## 4. Execution and outcomes

Both functions run on the caller's active `SqliteWorkSession` and require the exact v33, v34, v35, v36, v37 or v38 head and the installation in
singleton 1 (else `unavailable`). They never commit. The caller publishes only after a normal commit and settles an
unknown outcome with a new lookup. A `SqliteWorkFailure` passes through.

| Case | Result |
| --- | --- |
| Find a key without a row / with a sound row | `HistoryDayMissing` / the owned batch |
| Store a new key / the same bytes again / other bytes | `staged` / `identical` without a write / `conflict` |
| Input breaks a rule above / a limit | `invalid` / `limit`, nothing written |
| A stored row is malformed or belongs to another key | `corrupt`, never missing, never repaired |

A read checks types and lengths and the remaining capacity before it fetches the batch.

## 5. Startup and catalog values

Production creates the whole prefix only on proved empty or verifies v38 (v33 before #1616, v34 before #1682, v35 before #1875, v36 before #1588, v37 before #445). Only tests perform guarded advance and
reopen on populated older heads. Deployment remains #855. Every reader of
[scene drafts §7](sqlite-scene-drafts-v1.md#7-reader-inventory-and-catalog-controls) and the image reader of #320
retain their results at v33 to v38. Each gate adds the exact `verified_v33`, #1616 `verified_v34`, #1682 `verified_v35`, #1875 `verified_v36`, #1588 `verified_v37` and #445 `verified_v38`, never a range.

Step digest `14089ebb1f6769fae537bee5b739c39b1042eb7029066e5cd2954667a9836fe3`, prefix
`2c708c6596d078e142520c0263628940373c7149762fdd8d24e0a3e835bd2bb5`. Limits {33, 55, 388, 3,986,689}, allowance
{64, 3,564, 848, 900,768}, fresh allowance {233, 8,804, 426, 450,407}.
