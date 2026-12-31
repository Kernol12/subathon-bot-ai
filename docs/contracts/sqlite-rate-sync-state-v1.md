# SQLite rate-sync state v1

## 1. Scope

#1616 (part 1a.i of #402), specification §9, FX-01, FX-04 and FX-05, rulings 402.42–402.44. One schema step holds
one versioned state document per installation. The private store reads, saves and proves it. Choosing the source,
requests, waits and counts are #402 part 1a.ii, publication is 1b, the timer and the real request are part 2. This
page binds the storage of [the schedule contract](rate-sync-schedules-logic-v1.md) and its corrections file, and
changes neither.

**The format was correctable until #1617 merged.** No product code wrote the document before that, so no store holds an older form.

## 2. Catalog entry and row

Under the [successor catalog](sqlite-successor-catalog-v1.md) append v34 `rate-sync-state-v1` after v33
`historical-display-v1`. One statement, LF between lines, no final LF.

```sql
CREATE TABLE subathon_rate_sync_state(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document) BETWEEN 1 AND 65536),
 PRIMARY KEY(installation_ref),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

The step keeps every earlier object, row and history byte and adds this table and one implicit index with NULL SQL,
390 objects in all. Nothing seeds a row. No row means that no source was chosen yet.

Step digest `60fb4fa4e5f8e10c9ccb16eb6f360c5ee83b442deacad4c0d422e96c2e72782a`, prefix
`81860791a28639a4ce40aa399aafc1cc54419e3d7485c512b920c150f16309ff`. Limits {34, 55, 390, 4,188,451}, allowance
{66, 3,564, 854, 903,506}, fresh allowance {235, 8,804, 429, 451,776}.

Production creates the whole prefix only on proved empty or verifies v38 (v34 before #1682, v35 before #1875, v36 before #1588, v37 before #445). Only tests perform guarded advance and
reopen on populated older heads. Deployment remains #855. Every reader of
[scene drafts §7](sqlite-scene-drafts-v1.md#7-reader-inventory-and-catalog-controls), the image reader of #320 and
[past days](sqlite-historical-display-v1.md) retain their results at v34 to v38. Each gate adds the exact
`verified_v34`, [#1682](sqlite-setup-sections-v1.md) `verified_v35`, [#1875](storage-007-restore-v1.md) `verified_v36`, [#1588](sqlite-timer-adjustments-v1.md) `verified_v37` and [#445](sqlite-scene-publications-v1.md) `verified_v38`, never a range.

## 3. RFS1

`server/src/sqlite_rate_sync.hpp` holds the typed state. The document is `RFS1` and then the fields below in order,
to the exact end. Integers are big-endian. `U8`, `U32` and `U64` are unsigned, `Ms` is a signed 64-bit count of
milliseconds. `Text(n)` is a U32 length and 1 to n bytes, `Ref` is `Text(256)` and `Work` is `Text(248)`. `x?` is one
byte 0 or 1 and then `x` if 1. Absent means unknown or not set. `List` is a U32 count and its items. `Day` is ten
ASCII bytes `YYYY-MM-DD`, Gregorian, years 0001–9999. An enum is one byte, its zero-based place in the list given.

| Type | Fields |
| --- | --- |
| Tick, Clock, Delay | epoch Ref, Ms / UTC Ms?, Tick? / nonnegative Ms, start Tick? |
| Job | generation U64, configuration revision U64, list Day, past Day? (absent: latest), quotes List of three bytes, origin, reason |
| Open | Job, attempt U64, expected head Ref |
| Decision | result family U8 and result, reason, attempt U64?, eligible UTC Ms? |

| Field, in order | Form | Written by → read by |
| --- | --- | --- |
| source, list, generation, configuration revision | enum {Frankfurter/ECB EUR}, Day, U64, U64 | choose → admission, status |
| interval, fetch threshold, publication threshold | Ms each (12 h, 24 h, 72 h) | choose → admission, status |
| anchor, next slot, activation, unanchored delay | Ms?, Ms?, 0/1, Delay? | choose, reserve, success → restore, wake |
| revision | U64 | every change → every change |
| issued, uncertain, sent | U64 each | reserve, settle → restore, view |
| pending, open | List of Job, List of Open, 0–2 each | admission → settle, restore |
| last failure | (attempt U64, Clock, kind)? | settle, restore → view |
| status, its reason, retry step, retry delay | enum, reason, U8 0–4, Delay? | every transition → view, wake, reserve |
| waits | U8 mask, then per set bit from bit 0: attempt U64, payload | settle, reserve, wake → admission, wake, status |
| history, success | enum, (Work, attempt U64, Clock, accepted ROB1 Ref, head Ref, decision Ref?)? | success → view, replay |
| rebase | (Work, Open, Clock, List of 1–16 ROB1 Refs)? | stale publication → its re-evaluation |
| last work | Work, prior revision U64, command Text(16384), Decision | every change → replay |
| last intent | (producer Ref, key Ref, expected revision U64, command Text(8192), Decision)? | choose, manual → replay |

* Origin, reason, disposition (family 0) and history are the lists of the schedule contract. Family 1 is the outcome
  list of [the publication contract](rate-sync-publication-logic-v1.md).
* Failure kind is the list of `frankfurter_rates.hpp`, then interrupted and invalid proposal. Status is idle, held,
  open, failed, stale, changed, unchanged.
* Wait bits and payloads: 0 relative (Delay), 1 absolute (UTC Ms), 2 unreadable, one attempt per hour (Delay of at
  least 3,600,000 ms, with or without a start), 3 valid but not representable (nothing), 4 unresolved date
  (`Text(256)`, the short-year RFC 850 form below). All set waits hold together and each keeps its own clock.
  If a second unresolved date with another text arrives, bit 4 keeps the first and the second is saved as bit 3.
* An unresolved date is exactly `Weekday, DD-Mon-YY HH:MM:SS GMT` with the full English weekday, the English month
  as `Jan` to `Dec`, two ASCII digits per number and a time up to 23:59:59 or 23:59:60. The day exists in 20YY. The
  store chooses no century and does not compare the weekday with the date.
* The schedule must never treat malformed date evidence or a shorter delay as permission to send, including after restore or in the other lane.

## 4. Invariants

The largest state takes 37,860 bytes. A write and a read both require:

* Positive generation, configuration revision, revision and interval. Durations are not negative.
* Quotes are 1–255 sorted distinct A–Z triples without EUR. A list is sorted by generation, configuration revision,
  list, selector (latest first, then day, then quotes) and holds each of these once. No job is newer than the
  current generation or configuration revision.
* Every list Day is one of the versions that the caller passes in.
* Anchor and next slot come together. Next is the anchor plus a positive multiple of the interval, and an anchored
  schedule has no unanchored delay.
* Every attempt number is from 1 to issued. The open numbers differ from each other. Any other field may name the
  same attempt again. Open jobs ≤ uncertain, and sent + uncertain ≤ issued without wrap.
* History is `succeeded` exactly with a success. Changed and unchanged need the success, failed needs the last
  failure, stale needs the rebase and open needs an open job. Failed and held have a reason, the others none. Only a
  retry step above 0 has a retry delay.
* Last work's prior + 1 = revision. Last intent's expected revision is below the revision.
* A decision is one that a change can save:

| Result | Reason | Attempt |
| --- | --- | --- |
| accepted, pending | any | optional |
| joined, published, unchanged, stale head | none | required |
| held, rejected, denied, invalid input, resource limit, invalid or unsupported stored data | required | optional |
| replayed (both), conflict (both), storage failure, indeterminate | never saved: nothing is written | |

Commands are exact bytes here. Their owner checks their types and every outside link. Job, configuration and evidence
identities derive from the binding, the selector and the attempt number.

## 5. Store

Each function runs on the caller's active `SqliteWorkSession` in its one BEGIN IMMEDIATE, bounds its inputs first and
requires the exact v34, v35, v36, v37 or v38 head and the installation in singleton 1 (else `unavailable`). It never commits, retries or
sends. The caller publishes only after a normal commit. A `SqliteWorkFailure` passes through.

| Case | Result |
| --- | --- |
| Read without a row / with a sound row | `Missing` / the owned state |
| Save a change / the same bytes again | `staged` / `identical` without a write |
| Expected revision (0: no row) is not the stored one, or a retained Work returns with other bytes | `conflict` |
| Input breaks a rule above / a bound or the last revision | `invalid` / `limit`, nothing written |
| Unknown list version, or a stored `RFS2`–`RFS9` | `unsupported` |
| Any other stored damage | `corrupt`, never missing, never repaired |
| Read back after an unknown commit, in a new session | `applied` only for the exact proposed bytes, `unapplied` only for the exact earlier bytes or, before a first save, no row. Otherwise `conflict` or the refusal of the read |

A save checks the bounds before the other rules, and both before the stored row. A read checks type and length and the remaining capacity before it fetches the document. It accepts only bytes that
encode again to themselves.
