# SQLite application bundle v1 — corrections from later tasks

Corrections to [sqlite-application-bundle-v1.md](sqlite-application-bundle-v1.md) that later tasks
make. That contract is over 300 lines, so it is not edited and carries no pointer here; this file
names it instead.

- **Base.** Line numbers below refer to main `3b4410ff` (`3b4410ff9bf97a157e05be1458d4b9aa62764ac5`).
- **Owner.** STORAGE-032 follow-up [#1005](https://github.com/Kernol12/subathon-bot-ai/issues/1005),
  Tier A, contract stage C1.
- **Governing rulings.** Advisor 834.33
  ([#834 comment 7281539584](https://github.com/Kernol12/subathon-bot-ai/issues/834#issuecomment-7281539584)),
  which opened #1005; advisor 1005.1 (binding text, meaning of "unadapted", cells) and 1005.2
  (r5 recovered; it corrects 1005.1).
- **Precedence.** A correction governs the sentences it quotes as Old. Everything else in
  sqlite-application-bundle-v1.md stays as written.

## Source: the #834 r5 contract text

The sealed #834 r5 packet (seal, the sha256 of its `SHA256SUMS`:
`ec982bb3b6a9c2b76d44359e0bbb2a6e0a74ff9ee5b5b6a854231a6c151a2c37`) is kept in the primary checkout at
`build/evidence/old-coordinator-checkout-2026-11-30/build/STORAGE-003/writer-834/r5/`. Its
`owner-admission.md` (sha256 `c5fb9459c5350a785e1e8fb995200ca2a5430b603e41d5beae276e3c3722544d`),
l.70–73 up to "catalogs.", reads verbatim:

> - On verified v22, the unadapted retain_initial_state and application
>   stage entries refuse with SqliteWorkFailure(invalid_statement)
>   before their head-affecting SQL. They stay unchanged on their
>   admitted older catalogs.

Secondary trace, the PR #1003 body, "Not done here." bullet, verbatim:

> r5 also says the unadapted `retain_initial_state` refuses with `invalid_statement` on verified v22;
> the head-insert trigger already blocks it, and this PR does not add the explicit refusal.

**Out of scope.** The same r5 bullet also covers the unadapted application stage entries and the
unadapted financial refund or resolution path. #834 owned those; #1005 adds no correction or row for
them.

## [1] — l.239, `retain_initial_state(snapshot)` (1005.1, 1005.2)

**Old (l.239):**

> | retain_initial_state(snapshot) | Only empty state namespace may create immutable snapshot/balances+head. Existing current snapshot exact-equal→already_present; otherwise conflict, never reset/repoint. Selected corruption fails. All returns provisional |

**New:**

> | retain_initial_state(snapshot) | The unadapted entry: `SqliteApplicationBundleStore::retain_initial_state` itself, as against the clock-adapted `stage_clock_checkpoint_initial`. `validate_initial` runs first, unchanged. Then, before `current()` and before any write, the entry checks the head: where `governing` holds it refuses with `SqliteWorkFailure(invalid_statement)` and writes no rows, whether the head is empty or occupied, in place of already_present/conflict. Where `governing` is false: only empty state namespace may create immutable snapshot/balances+head. Existing current snapshot exact-equal→already_present; otherwise conflict, never reset/repoint. Selected corruption fails. All returns provisional |

**Basis of each part.**

- **"Unadapted".** 1005.1 Q2: the #312 entry itself, not its caller.
- **Verified v22, empty and occupied head.** r5 text above.
- **The check before `current()`.** Advisor reading 1005.1, stricter than r5's "before their
  head-affecting SQL"; 1005.2 allows it because a read is not head-affecting.
- **Every other `governing` head (23, 25 and each later successor head).** Advisor reading 1005.1
  beyond r5 (r5 predates v23); the owner may reverse it.
- **Heads where `governing` is false.** r5 "They stay unchanged on their admitted older catalogs".
- **The refusal form.** r5 names `SqliteWorkFailure(invalid_statement)`. It is an existing type and
  failure; no header, interface or disposition changes (see "Code at 3b4410ff").
- **Header doc comment.** A comment-only sync of the `retain_initial_state` doc comment
  (`server/include/subathon/server/sqlite_application_bundle.hpp` l.352–354) is planned for the
  implementation stage, with declarations kept byte-identical (advisor 1005.4 Q3).

## Code at 3b4410ff

- **Adapted entry.** `server/src/sqlite_application_bundle.cpp` l.66–93,
  `detail::stage_clock_checkpoint_initial`: `validate_initial` first (l.73), then
  `invalid_statement` unless `CatalogWriterAccess::verified_v22(owner)` (l.92–93).
- **Unadapted entry.** Same file l.199–202, `SqliteApplicationBundleStore::retain_initial_state`:
  `validate_initial` (l.200), then `Access::initial` under `guarded`. Its declared result is
  `SqliteBundleInitialDisposition` {inserted, already_present, conflict}
  (`server/include/subathon/server/sqlite_application_bundle.hpp` l.296, l.355–356); the refusal
  is a thrown failure, not a new value.
- **`Access::initial`.** `server/src/sqlite_application_bundle_access.cpp` l.600–611: reads
  `current()` (l.601), returns already_present/conflict, else checks the retained configuration
  (`Access::config`, l.397, a read) and writes state, balances and head (l.605–609).
- **`governing`.** `server/src/sqlite_writer.cpp` l.1598–1600: true when the session's verified
  catalog head is not 0; declared in `server/src/sqlite_migration_inspection.hpp` l.88 ("Any
  recognized protected head (22, 23 or a successor entry)").
- **The only caller.** `server/src/reference_intake.cpp` l.220–222: anything but `inserted`
  refuses `reference.initial-conflict.v1`.
  Caller effect (advisor 1005.4): The only caller, `reference_intake.cpp`, refuses an existing head
  before this entry (l.170–172, `reference.initial-conflict.v1`, unchanged). On a governing head
  without state, it now receives the thrown `SqliteWorkFailure(invalid_statement)` before any write,
  in place of today's head-insert trigger failure mapped to `SqliteBundleStorageFailure(sql_failure)`
  (`Access::execute` l.230, `map_work_failure`); both are body exceptions for the intake, which
  retains no refusal diagnostic for them (`reference_intake.hpp` l.132–139).
  The intake's `ReferenceInitialCompletion::work.error` therefore changes from today's
  `sql_failure` (the trigger's framework failure, which takes precedence under
  writer-transactions-v1 l.149–152) to `work_exception` (`finish` l.959–962; writer-transactions-v1
  l.152 and the l.174 matrix row); both errors, and the `rolled_back` outcome, hold when the
  rollback is confirmed (writer-transactions-v1 l.174 "rolled_back if confirmed"; `finish`
  l.956–958 for the thrown entry, `fail` l.1020–1024 for today's trigger). If the rollback is not
  acknowledged, the unit ends `outcome_unknown` with `uncertain_outcome` instead, in either case
  (`rollback_active` l.1048–1062, `make_unknown` l.1036–1047; writer-transactions-v1 l.150 and
  l.179).
- **Where `SqliteWorkFailure(invalid_statement)` is raised and passed on after this correction.**
  The entry throws `SqliteWorkFailure(WorkError::invalid_statement)` directly, before any SQL;
  `Access::guarded` (`sqlite_application_bundle_access_p.hpp` l.146–152) rethrows it unchanged to
  the caller. Stated limit (advisor 1005.3): the writer records the unit's own error only through
  `fail()`, so today the unit ends `work_exception` after rollback (`sqlite_writer.cpp` `finish`
  l.955–962); this contract does not promise a unit-level `invalid_statement`. A later wish for one
  is a header change and goes to the owner first.

## Heads where `governing` is false (cell v)

`governing` is false exactly when the writer's recognized head is 0 (`CatalogMode`,
`server/src/sqlite_writer.cpp` l.571–575). Recognition (`inspect_writer_catalog`, l.596–700) gives
head 0 with no refusal for:

- a store without `subathon_catalog` or `subathon_migration_history` (l.618–622);
- a history whose version-1 row is not the sealed first step (l.624–636);
- fewer than 22 history rows (l.645–646);
- an inspected head below 22 (l.695–696).

These are the admitted older catalogs. Ordinary work runs on them (its catalog-recognition check,
`enqueue_work` l.1237, refuses only when recognition gave a refusal; the other admission gates,
l.1229–1241, are unchanged), so the entry is reached there and the l.239 behaviour applies
unchanged. A recognition failure also gives head 0, but with a refusal (l.697–699, l.1203); ordinary
work is then refused before any body runs (l.1237), so the entry is not reached.

## Examples

`retain_initial_state(s)` with a valid `s` (it passes `validate_initial`), inside one writer work
unit. "Rows" means rows this call writes in any table.

| Cell | Store state | Call | Result | Rows written | Cite |
| --- | --- | --- | --- | --- | --- |
| (i) | verified v22, empty head | `retain_initial_state(s)` | throws `SqliteWorkFailure`, `error()` = `invalid_statement`, before `current()` | none | r5; 1005.1 (i) |
| (ii) | verified v22, occupied head (equal or different snapshot) | `retain_initial_state(s)` | throws `SqliteWorkFailure`, `error()` = `invalid_statement`; never already_present/conflict | none | r5; 1005.1 (ii) |
| (iii) | verified head 23 | `retain_initial_state(s)` | throws `SqliteWorkFailure`, `error()` = `invalid_statement` | none | advisor reading 1005.1 beyond r5 |
| (iv) | verified head 25, and every other head where `governing` holds | `retain_initial_state(s)` | throws `SqliteWorkFailure`, `error()` = `invalid_statement` | none | advisor reading 1005.1 beyond r5 |
| (v) | older catalog with recognized head 0 (list above), empty / equal / different | `retain_initial_state(s)` | inserted / already_present / conflict, as l.239. This holds when bundle step 5 (`atomic-application-bundles-v1`, `server/src/sqlite_application_bundle_values.hpp` l.729–733) is present; otherwise the existing failure applies unchanged. On an empty head, inserted requires the candidate's retained configuration (`Access::config`, l.402/l.408, else `invalid_stored_data`). On an occupied head, already_present/conflict require a readable, valid stored snapshot (`Access::state` l.488–520, which checks the stored snapshot's own configuration); the candidate's configuration is not read there. | snapshot, head and one balance row per supplied balance on inserted (none for an empty list); none otherwise | r5 "unchanged"; l.239 |

Input that fails `validate_initial` keeps its existing failure in every cell, ahead of the head
check.
