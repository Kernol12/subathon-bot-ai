# Guarded SQLite successor catalog — revision 1 (r3)

STORAGE-035 [#943](https://github.com/Kernol12/subathon-bot-ai/issues/943), Tier A (migrations, the single writer, writer lifecycle). Origin: advisor decisions 872.4, 872.13 and 872.14 on [#872](https://github.com/Kernol12/subathon-bot-ai/issues/872), and 943.1–943.3 on #943. This contract reuses the reviewed Correction 02 text of PR [#941](https://github.com/Kernol12/subathon-bot-ai/pull/941) at `d0757603` (02.1, 02.7, 02.9; file SHA-256 `0e93a86d…a7d0`). It resolves the Codex verification blockers V872-1 and V872-2 and nit R872-10. Every change to the reused text is numbered under Corrections (§11), and every change since r1 under §14. Line references are to main `d1155019`; they equal the lines #941 cited at `26dc092e`.

## 1. Scope and ownership

- **In scope.** The sealed list `sqlite_successor_catalog()`, its compilation, the guarded advance from an authenticated head of v23 or later through the list, the writer's recognition of list heads, the successor fence and the writer lifecycle around the advance.
- **Out of scope.** Every concrete schema step: #872's v24 entry, #730, #816, #240 and #776 each add their own entry. Rebuild-kind entries (#221, 221.4). Reader routing (#867). Production use, which stays gated by 609.16 and #855.
- **At merge the production list is empty.** The compiled head is v23, the advance is verify-only, and no reader, oracle or frozen assertion changes. STORAGE-021 `V23Drift::future` keeps its v24 specimen and its `unsupported_version` result. Its 02.2 revision belongs to the first entry (#872). Each entry's task owns its catalog reader inventory (#941 R1–R14) with one upgrade control per reader (`docs/AGENT_WORKFLOW.md`, "SQLite catalog step").
- **#948 invariant.** The successor session is the only governing session that changes history or schema. No witness consumer runs inside it. The close after an applied commit (§8) keeps #948's "witness stays valid for the whole session" invariant for every ordinary session.
- **Owner and owned paths (implementation proposal).** The storage module. New: `server/src/sqlite_successor_entries.cpp`, `server/src/sqlite_successor_catalog.hpp/.cpp`, `tests/qt/storage_035/` (suite and fixture list). Edited: `sqlite_writer.cpp`, `sqlite_migrations.cpp`, `sqlite_v23_rebuild.cpp` (a private accessor for `compile_v23`'s result, with no behaviour change), `server/CMakeLists.txt`, and the shared files `tests/qt/CMakeLists.txt` (also edited by #966), `tools/binary_closures/` and the `qt` job in `.github/workflows/ci.yml`.

## 2. Interface (private, `server/src/sqlite_successor_catalog.hpp`)

```cpp
namespace subathon::server::detail {
// One additive entry: {version, id, statements, projection, step digest, prefix}.
using SuccessorEntry = V23StepData;
// The advance session's private meter. It replaces the open() StorageLimits for that one session.
struct SuccessorAllowance { qsizetype statements, statement_utf8_bytes, result_rows, result_value_bytes; };
struct SealedSuccessorLimits { MigrationLimits migration; SuccessorAllowance allowance; };
struct SuccessorCatalog { std::span<const SuccessorEntry> entries; SealedSuccessorLimits sealed; };
// Sealed literals only (sqlite_successor_entries.cpp). A step appends one entry and re-seals `sealed`.
[[nodiscard]] const SuccessorCatalog &sqlite_successor_catalog() noexcept;
// Defined in sqlite_successor_entries.cpp next to the literals (L4); compile runs it first.
[[nodiscard]] bool check_successor_literals(const SuccessorCatalog &) noexcept;

struct CompiledSuccessorCatalog {
    MigrationManifest manifest;   // v1..vN with every statement and projection (canonical order)
    QList<QByteArray> hashes;     // recomputed step digests, equal to the sealed literals
    MigrationLimits limits;       // computed, equal to sealed.migration
    SuccessorAllowance allowance; // computed, equal to sealed.allowance, within the caps
};
// Pure. Tests call it with variant lists (E02–E05).
[[nodiscard]] std::variant<CompiledSuccessorCatalog, MigrationReason>
compile_successor_catalog(const SuccessorCatalog &);
// compile_successor_catalog(sqlite_successor_catalog()), once at first use, like compiled_v23().
[[nodiscard]] const std::variant<CompiledSuccessorCatalog, MigrationReason> &compiled_successor_catalog();

// Production entry: {invalid_options, resource_limit} before any other check, fence or SQL.
[[nodiscard]] MigrationAdmission enqueue_successor_advance(SqliteWriter &, V23Cancellation,
                                                           SqliteMigrationRunner::Completion);
// Remaining session counters, read like IntakeRecoveryWriterAccess::remaining, plus the session width.
struct SuccessorMeterReading { qsizetype statements, bindings, rows, values, statement_utf8_bytes; };
namespace testing { class SuccessorAdvanceFixture; }
class SuccessorAdvanceAccess final {   // the only real admission; reached from tests only
    static MigrationAdmission enqueue(SqliteWriter &, V23Cancellation, SqliteMigrationRunner::Completion,
                                      std::function<void(SuccessorMeterReading)> at_before_commit = {});
    // Consumed {attempts, sql bytes, rows, cells, value bytes} of the writer's last open() recognition.
    static std::array<qsizetype, 5> recognition_charge(const SqliteWriter &);
    friend class testing::SuccessorAdvanceFixture;
};
} // namespace subathon::server::detail
```

The completion receives the runner's ordinary `MigrationResult` (`sqlite_migrations.cpp:492–505`): a report `{current, N, N, applied}` only for a normal committed result.

## 3. The list and its compilation [872.4; 02.4]

- **L1 — shape and order.** Entries are additive. Versions are consecutive from 24. Each projection is the full catalog projection. Each prefix is SHA-256 of all earlier raw step digests (v1–v23, then earlier entries) followed by the entry's own digest. No `kind` field. The ID prefix `fixture-` is reserved for the test fixture list, and no real entry may use it (943.2 (3) as refined by 943.3).
- **L2 — placement.** A step binds "next free after the current head" when it gets the migration slot (872.3, 776.1). Its entry version is the highest version in the list on `main` plus one, appended last. There are no reserved versions or gaps. A test fake (#776 `FakeSuccessorCatalog`) places its entry by the same rule, and any difference goes to the advisor (776.42, 776.46).
- **L3 — recompute and compare.** `compile_successor_catalog` first runs `check_successor_literals`, then starts from `compile_v23()`'s v1–v23 result (`sqlite_v23_rebuild.cpp:43–84`). For each entry it recomputes the digest with `migration_content_sha256` and compares it with the literal digest, and it compares the running prefix with the literal prefix. Then it computes the four `MigrationLimits` (§4) and the allowance (§5) and compares each with `sealed`. Finally it runs runner preflight (`sqlite_migrations.cpp:61–118`, exposed privately) on the compiled manifest with those limits.
- **L4 — refusal.** The whole list refuses with `invalid_manifest` on any mismatch, a failed preflight, an allowance above a cap or a v1–v23 failure. These are runtime typed refusals at first use; no compile-time refusal is claimed. A refused compilation refuses the advance at admission. Writer recognition does not compile. It uses `check_successor_literals` (L6), which is defined in the leaf `sqlite_successor_entries.cpp`. The check covers consecutive versions from 24; IDs valid under preflight's own predicate (`valid_id(id, 128)`, `sqlite_catalog_inspection.cpp:94–101`) and unique against v1–v23 and each other; the prefix chain over the literal digests; and the reserved prefix. Built without `SUBATHON_SUCCESSOR_FIXTURE_CATALOG`, it refuses any `fixture-` ID. Built with the macro (only in the fixture executable, B2), it requires the `fixture-` prefix. The check is a strict subset of compilation, so the two cannot disagree in the accepting direction. If that check fails, recognition refuses `invalid_manifest`, but only where it would use the expected chain, after the `LIMIT 22` count (`sqlite_writer.cpp:529–535`). Stores that recognition leaves earlier are unchanged.
- **L5 — exact capability sets [C4].** Recognized heads are exactly {22, 23} plus each entry version. Admitted advance heads are exactly {23} plus each entry version. Consumers keep exact literal sets next to themselves, never ranges or `>=`. `verified_v22`/`verified_v23` and #867's `routed_successor` stay unchanged. This task adds no witness for an entry head. Each entry adds its own exact witness and its #867 routing term in its own change (#867 EP2; EP4 is not triggered).
- **L6 — recognition.** `inspect_writer_catalog`'s expected chain (`sqlite_writer.cpp:540–567`) appends each entry's literal ID, literal digest and projection. Recognition keeps its literal-digest path, which skips recompute and preflight. Its only new dependency is the literals leaf, and the literal check runs once per process: about 24 × 32 bytes of hashing at merge. When the check passes, open behaviour at merge is unchanged. `open()` keeps its consumed recognition charge for `recognition_charge`, which only the testing friend reads. The caps stay 12/187/1322 and 634/7334/693858. An entry whose recognition charge would exceed a cap raises it in its own reviewed change (#941 M8 precedent).

## 4. Preflight limits [02.1]

The advance runs runner preflight on the full compiled v1–vN manifest with the sealed `MigrationLimits`. Each value is computed from the compiled list and sealed at that exact value:

| Limit | Rule | At merge (empty list, N = 23) | Default |
| --- | --- | --- | --- |
| `versions` | N | 23 | 256 |
| `id_bytes` | longest step ID in v1–vN | 55 (v23) | 128 |
| `schema_objects` | largest projection in v1–vN | 294 (v23) | 256, which refuses |
| `manifest_utf8_bytes` | preflight's count over v1–vN (`:91–101`) | 2,073,591 = 1,748,014 + 161,912 + 163,665 | 16,777,216 |

The merge values come from the #941 figures that two reviews confirmed independently (v21 anchor `tests/qt/storage_027/catalog_tests.cpp:15`). The tests stage confirms them with the real preflight. Preflight's fixed checks also apply: catalog format 1, store identity, starting versions 0…N strictly increasing, consecutive versions, unique valid IDs, reserved objects exact, no duplicates.

## 5. Session allowance [730.3 criterion 3; 943.1]

The advance session's counters are set to the sealed `allowance`. Its bound-value budget is 0, because the schedule has no bindings, and any binding then fails closed. This replaces the `open()` `StorageLimits` for this one session, as recognition uses its own fixed allowance (`sqlite_writer.cpp:490–499`). The allowance is never unlimited. Each field is the maximum over admitted heads h of the charge of the runner's read schedule. `P_v` is the projection size of version v.

A successful inspection at head h costs 6 statements and `P_h + h + 3` rows: the encoding row, the schema rows (12 columns), the header row (7), the history rows (7 each) and the integrity row. The FK check returns no row (`sqlite_catalog_inspection.cpp:139–208`, `:230–239`). Each applied entry v adds `|statements_v|` DDL statements, one schema read of `P_v` rows and one append.

- `result_rows` = max over h of `(P_h + h + 3) + Σ_{v=h+1..N} P_v + (P_N + N + 3)`.
- `statements` = max over h of `6 + Σ_{v=h+1..N} (|statements_v| + 2) + 6`.
- `result_value_bytes` = the same reads charged by `consume_value` (`sqlite_connection.hpp:93–120`): 8 bytes per value plus its UTF-8 or blob payload. A schema row costs `112 + 2·(|type|+|name|+|tbl_name|+|sql|)`. A history row costs `103 + 2·|id|`. The encoding row costs 13, the header row 116 and the integrity row 10.
- `statement_utf8_bytes` = the widest statement in the schedule: an inspection query, an entry statement or an append text.

From h to h+1 the charge falls by `P_h − 1` rows, by `|statements_{h+1}| + 2` statements, and by the bytes of the `P_h` schema rows less one history row. Each of these is positive for any real catalog, so every maximum is at h = 23. As a cross-check, #872 alone gives 941 rows (730.3), within the 1,024-row default, and 1,052,097 B, above the 1,048,576 B default. Only the bytes need the allowance there.

**At merge (verify-only at v23):** statements 12, width 187 (the schema query, `sqlite_catalog_inspection.cpp:244–246`; the history query is 183 and the header query 166), rows 640 = 2 × 320, and value bytes 700,312 = 2 × 350,156. These were derived independently from the sealed v23 projection and the v1–v23 IDs. The 350,156 B per inspection equals #941 M8's reviewed v24 pass (352,983 − 104 pre-query bytes − 2,723 for v24).

**Caps (943.1).** Statements 256, width 65,536, rows 4,096 and value bytes 4,194,304. These are four times the default `StorageLimits` counts and value bytes, and the default width (`sqlite_writer.hpp:42–49`). They are stated against the writer's own validated maxima. `valid_limits` (`sqlite_writer.cpp:346–350`) only requires each field to be greater than 0. The only lower writer cap, `min(statement_utf8_bytes, 65536)` (`:708`), applies to Review sessions and equals the width cap. So no writer maximum is lower, and the writer does not change. A computed allowance above a cap refuses the list (L4). At about 1,118 B per charged row, the caps hold about nine #872-sized entries above v23. A composition-constraint line is on #294.

## 6. The guarded advance

- **A1 — path [02.1].** The advance runs in the existing runner body (`sqlite_migrations.cpp:238–299`) under a **successor guard** that is separate from the clock guard (`RequestState::guard`, `:146–155`). The compiled manifest replaces any supplied manifest; a caller supplies none. Statements run through the compiled-SQL path (`:356–362`, `sqlite_writer.cpp:897–906`). Caller manifests above v22 stay refused before validation or SQL (`sqlite_migrations.cpp:509–517`, R4).
- **A2 — no clock-only steps [02.7].** The successor guard skips the clock predecessor inspection and its ledger (`:307–333`) and the empty-checkpoint check (`post_empty`, `:23–25`, `:274–275`). It never calls `verified_advance` (`:277–278`), so `execute_work` never sets the literal `{22, none}` (`sqlite_writer.cpp:1210–1217`). Populated stores keep every row byte for byte, clock rows included.
- **A3 — one head comparison, before any statement or bootstrap.** The first act after `begin()` is `inspect_store` with the compiled manifest, which gives the in-transaction head. It must equal the head recognized at admission (§7). Otherwise the advance refuses before any statement, schema read, append or `bootstrap()` (`:252–253`): `unsupported_version` when the in-transaction head is below 23 (0 included), and `catalog_mismatch` otherwise. The guard sets its **drift flag** and the session rolls back (§8). The drift flag is also set when this first inspection throws a catalog-content refusal: `foreign_store`, `catalog_mismatch`, `unsupported_catalog_format`, `unsupported_version`, `unsupported_encoding`, `schema_mismatch` or `integrity_failed`. It is not set for a work error (`busy`, `resource_limit`, `uncertain_outcome`, `writer_unavailable`, `inspection_failed`, `sql_failure`), because a work error is no evidence that the file changed. When the heads are equal, the advance applies every entry above the head in version order, and applies nothing at N.
- **A4 — history append (V872-1).** After each entry's statements and schema check, a private, metered append writes the history row. The key-restricted function `append_successor_history(CompiledMigrationSqlKey, ticket, ordinal)` reads the version, ID and sealed digest from the compiled list itself, so it takes no caller-chosen values. The ordinal must be the version of the entry whose statements and schema check have just completed (h + 1, h + 2, … ≤ N), and each version is appended once. Anything else fails with `protocol_error`. It composes the literal statement as `sqlite_v23_rebuild.cpp:589–593` does: `INSERT INTO main.subathon_migration_history(version,migration_id,content_sha256) VALUES (<v>,'<id>',X'<hex>')`, with no bindings. It is charged through `execute_metered` to the session allowance. It is accepted only on a session that the writer created for a successor pending entry. Under that guard, the runner's ordinary insert at `:264–267` is not used. Ordinary policy is unchanged: `allowed_writer_sql`, `allowed_governing_sql` (`sqlite_writer.cpp:294–343`), `SqliteWorkState::execute` (`:683–689`) and `valid_batch` (`:352–366`). The same text submitted as ordinary work or as a batch still refuses. Each applied entry appends exactly one row, in version order.
- **A5 — final check.** The final `inspect_store` must equal N (`:272–273`), or the advance refuses `catalog_mismatch` and rolls back. If at least one entry was applied, the guard then sets its **applied flag** before `commit()`.
- **A6 — cancellation and meter reading.** The caller's `V23Cancellation` probe runs at the runner's existing checkpoints (`:240`, `:257`, `:262`, `:276`), and cancellation rolls back. Only through the testing friend, `at_before_commit` receives the session's remaining counters and its `statement_utf8_bytes` limit at `before_commit`. Commit charges nothing (`run_control`), so that reading is final.

## 7. Admission and the successor fence [02.9; V872-2]

`SuccessorAdvanceAccess::enqueue` checks these in order, on one owner-thread call. A refusal runs no SQL, takes no fence and calls no completion.

1. Not the owner thread → `{wrong_thread, none}`.
2. A live successor fence or a live v23 reservation → `{busy, busy}`. This is the V872-2 term: the predicate includes its own fence.
3. `stopping_` → `{shutting_down, none}`; a closed connection → `{not_open, none}`.
4. Anything active or scheduled, Contribution Review active, or a non-empty queue → `{busy, busy}`. These are the conditions of `V23RebuildAccess::acquire` (`sqlite_writer.cpp:1311–1316`).
5. The list does not compile → `{invalid_options, invalid_manifest}`.
6. A recognition refusal → `{invalid_options, <that reason>}`: a forged row gives `catalog_mismatch` and a head past the list gives `unsupported_version` (`sqlite_catalog_inspection.cpp:194–198`).
7. A recognized head outside {23} ∪ entries (0 or 22) → `{invalid_options, unsupported_version}`. v22 → v23 stays with #609's rebuild owner.
8. A null completion → `{invalid_work, none}`.

On acceptance the writer records the admitted head and pushes one pending entry directly onto the empty queue, not through `enqueue_work`, then schedules it. The entry owns a successor fence, modelled on `Pending::v23_fence` (`:1076–1080`). Impl holds the fence as its own weak member, separate from `v23_reservation_`, because `close()` resets `v23_reservation_` (`:1124`).

- **F1 — checks.** Wherever main checks `v23_reservation_`, it also checks the fence. `enqueue` and `enqueue_work` return `busy` (`:987`, `:1007`), `run_idle_owner_work` returns `protocol_error` (`:1032`), and `V23RebuildAccess::acquire` and `ContributionReviewWriterAccess::acquire` refuse (`:1315`, `:1371`). `CatalogWriterAccess::enqueue` and the clock advance are refused before SQL. Their own pre-checks (`:1284–1289`) can return `invalid_options` first; once those pass, `enqueue_work` returns `busy`. `open()` does not check the fence, because it is the reopen. `SqliteReader` is a separate read-only connection.
- **F2 — release.** The fence is released only after the completion returns, when the dispatch-local pending entry (`:1225`) is destroyed after `complete()` (`:1258`). No Impl state is touched after user code (`:1256–1257`). `close()` leaves the fence; `shutdown()` clears it (`:1063–1064`). So inside the completion, before or after a reopen, every admission above refuses. The owner submits new work after the completion returns.
- **F3 — skipped.** A stop requested before dispatch skips the advance. The completion reports `{not_started, writer_unavailable}` with reason `writer_unavailable`, as the v23 job does (`:1228–1230`, `:1246`).

## 8. Writer after the advance [02.7; 02.9; R872-10]

The disposition runs in `dispatch` after `execute_work` returns and before the completion. It reads the applied and drift flags together with the committed phase, never `advanced()` (`:628`):

| Outcome | Writer |
| --- | --- |
| Committed, no error, value present, applied flag set (≥ 1 entry) | `close()` without `stopping_`, which releases the lease. The owner reopens through the normal authenticated `open()` (`:946–981`), which re-verifies the catalog |
| Committed, no error, value present, applied flag unset (verify-only at N) | Stays open; `catalog_` unchanged; no reopen is needed [R872-10] |
| Committed with an error or without a value (either flag state) | `stopping_ = true` and `close()`, as at `:1213–1215` |
| Outcome unknown | The existing `make_unknown` → `fail_close_` stop-and-close (`:842–851`, `:1196–1199`) |
| Rolled back with the drift flag set (A3) | `close()` without `stopping_`, so the owner's reopen re-authenticates the changed file and no session sees the stale head |
| Other rollback, or not started | Stays open at its authenticated pre-advance head |

The writer never holds a head that open-time recognition did not produce. The advance changes `catalog_` only through `close()` (`catalog_ = {}`, `:1126`) and the reopen.

**Lease gap [02.9].** `close()` releases the in-process writer lease (`:1127`, registry `:43–69`), and the reopen takes it again (`:958`). In between, another `SqliteWriter` in the same process could take the path, and the owner's reopen would then get `writer_already_open`. The lease never covers other processes. Production runs the advance only under an OPS-02 hold on a stopped server (#855), so no second writer is expected. A verify-only advance has no gap.

**Production gate [C2].** `enqueue_successor_advance` refuses `{invalid_options, resource_limit}` until the 609.16 ceilings are reviewed and #855 issues OPS-02 holds, as `inspect_v23_pre_open` does (`sqlite_v23_rebuild.cpp:603–607`). Tests reach the real admission only through `testing::SuccessorAdvanceFixture`, as with `V23InspectionAccess`.

**Build and fixture list [943.2].**
- **B1.** The production literals live in a leaf target, `subathon_sqlite_successor_entries` (`src/sqlite_successor_entries.cpp`), which `subathon_sqlite_writer` links privately, as it links `subathon_sqlite_v23_step` (`server/CMakeLists.txt:109–124`). The compiler and the entry points live in `subathon_sqlite_successor_advance` (EXCLUDE_FROM_ALL, `src/sqlite_successor_catalog.cpp`), which links the v23 rebuild and migration targets.
- **B2.** The fixture list is `tests/qt/storage_035/successor_fixture_entries.inc`. It holds two synthetic additive entries (fixture tables, IDs `fixture-successor-a-v1` and `fixture-successor-b-v1`). When `SUBATHON_SUCCESSOR_FIXTURE_CATALOG` is defined, `sqlite_successor_entries.cpp` includes the fixture list in place of its production literals, following `sqlite_v23_rebuild.cpp:12–14`. No production or library target defines the macro or puts the fixture directory on its include path.
- **B3 — link selection.** Only the test executable `server_storage_035_fixture` defines the macro. It compiles one production source itself, `sqlite_successor_entries.cpp`, as `server_storage_021_stage1_negative` compiles `sqlite_v23_rebuild.cpp` (`tests/qt/CMakeLists.txt:439–447`). It links the ordinary targets, so no other source is copied.
  - The leaf TU defines exactly two symbols, `sqlite_successor_catalog()` and `check_successor_literals()`, and the fixture build defines the same two.
  - An archive member is pulled only for an undefined symbol, so the production leaf member is never linked into the fixture executable. If it were, the link would fail on duplicate symbols.
  - No target links the leaf as whole-archive or as an object library.
  - The proof is behavioural, in both executables: E32 in the fixture executable sees exactly the two `fixture-` entries, and E00 in the suite sees an empty list. `tools/binary_closure.py` checks only shared libraries, so it cannot prove this.
  - If the toolchain pulls the production member anyway, the work stops and goes to the advisor.
- **B4.** The executable `server_storage_035_suite` links the production targets. E00 asserts that the production list is empty, and the production-list rows run here. Two rows come from 943.3, and both run here. E33: a production-built variant list holding a `fixture-` ID is refused. E34: the fixture digests are not equal to any v1–v23 digest or any production entry digest. E34 reads them from a data-only header, `tests/qt/storage_035/successor_fixture_digests.hpp`, which the `.inc` also includes; the list itself is not compiled into the suite. Variant lists for E02–E05 are copies of the fixture list, each with one field changed, passed to the pure `compile_successor_catalog` and `check_successor_literals` inside `server_storage_035_fixture`. No variant needs its own build.
- **B5.** The test author derives every fixture digest, prefix, limit and allowance independently of the implementation.

## 9. Migration-catalog delta [C2]

- `sqlite_migrations.cpp:511–512`: versions above the protected v22 prefix are reserved for the private compiled owners, the v23 rebuild and the successor list.
- `sqlite_writer.cpp:467–468`: a recognized protected head is 22, 23 or a successor entry.
- `docs/contracts/migration-catalog-v1.md` names no v23 and needs no sentence change.

## 10. Examples

"Fixture" rows run in `server_storage_035_fixture` (N = 25). All other rows run in `server_storage_035_suite` and use the production list through the testing friend. Every row whose result is an admission refusal also checks that the main file digest and the WAL are unchanged and that no completion ran. In-transaction refusals (E18, E28, E29, E31) deliver their completion, and their file equals the state before the advance.

| # | Input | Expected result | Source |
| --- | --- | --- | --- |
| E00 | Production list | `entries` is empty | 943.2 (2) |
| E01 | `compile_successor_catalog(production list)` | Compiles; N = 23; limits {23, 55, 294, 2,073,591}; allowance {12, 187, 640, 700,312}; recognized {22, 23}; admitted {23} | §3 L3, §4, §5 |
| E02 | Fixture variant with one entry's digest literal changed by one bit | `compile` gives `invalid_manifest`, and `check_successor_literals` is false (the prefix chain breaks) | 02.4; L4 |
| E03 | Fixture variants: a wrong prefix literal; versions 24 and 26; one statement changed with the literals kept | `invalid_manifest` for all three. The literal check is false for the first two and true for the third, so recognition does not recompute | L1, L3, L4 |
| E04 | Fixture variant with one sealed `MigrationLimits` value or allowance field ±1 from the computed value | `invalid_manifest` | 730.3 criterion 2; L3 |
| E05 | Fixture variant whose computed allowance exceeds one cap | `invalid_manifest` | 943.1; §5 |
| E06 | Production entry on any writer | `{invalid_options, resource_limit}`; no fence | C2; §8 |
| E07 | Admission off the owner thread | `{wrong_thread, none}` | §7.1 |
| E08 | Admission with a queued `WriteBatch`, active work, Review active or a live v23 reservation | `{busy, busy}`; no fence | 02.9 control (4); §7.4 |
| E09 | Admission on an exact v22 store, and on a head-0 store with fewer than 22 rows | `{invalid_options, unsupported_version}` | C2; §7.7 |
| E10 | Fixture store with a forged v24 row (fixture ID, wrong digest) | Recognition `catalog_mismatch`; admission `{invalid_options, catalog_mismatch}` | 02.2 pattern; §7.6 |
| E11 | Fixture store at v26 (one past the list) | Admission `{invalid_options, unsupported_version}` | 872.11; §7.6 |
| E12 | Fixture: populated v23 store with clock checkpoint and evidence rows, advanced | Committed; report `{current, 25, 25, 2}`; history gains (24, id, digest) and then (25, id, digest), one row each; every earlier row byte-equal; writer closed with `stopping_` unset | 02.7 control (1); 730.3 criterion 1; A2, A4 |
| E13 | Fixture: v24 store, advanced | Applies only v25; `applied` 1; one history row | A3 |
| E14 | Verify-only at N: the production list at v23 through the testing friend, and fixture v25 | Committed; `applied` 0; the reading's `statement_utf8_bytes` equals the sealed width; writer open with `catalog_` unchanged; a `WriteBatch` sent after the completion returns is admitted | R872-10; §8; A6 |
| E15 | After E12, the same process reopens the same `SqliteWriter` | `open()` returns `none`; head 25, governing; `verified_v22` and `verified_v23` false; clock initial staging (`sqlite_application_bundle.cpp:124`) returns `invalid_statement` and writes no rows; a governed batch commits | 02.7 control (2); L5, L6 |
| E16 | On v23 and on reopened fixture v25: the A4 insert text as ordinary work and as a batch | `invalid_statement` and `invalid_batch`, as on main | V872-1; A4 |
| E17 | E12, and E13, with `at_before_commit` | Consumed (allowance − remaining) equals the independently derived schedule for the admitted head. Remaining statements, rows and value bytes are 0 at h = 23, and at h = 24 equal the §5 differences. Bindings remaining 0; `statement_utf8_bytes` equals the sealed width | §5; A6 |
| E18 | Fixture advance cancelled at `before_commit` | Rolled back, `cancelled`; schema and rows unchanged; writer open at v23; a clean retry applies each entry once | A6; #941 precommit oracle |
| E19 | Fixture advance with `lose_next_commit_ack` | `outcome_unknown` / `uncertain_outcome`; writer stopping and closed; later `open()` gets `shutting_down` | §8; `:842–851` |
| E20 | `shutdown()` after admission and before dispatch | Skipped; `{not_started, writer_unavailable}`, reason `writer_unavailable` | F3 |
| E21 | A `Work` and a `WriteBatch` submitted inside the completion, without a reopen and after one | `busy` each; neither runs, against either writer | 02.9 control (3); F1, F2 |
| E22 | A second successor request inside the completion after the reopen | `{busy, busy}`; no SQL; the reopened writer stays open | V872-2; §7.2 |
| E23 | Inside the completion after the reopen: `run_idle_owner_work`, v23 `acquire`, Review `acquire` | `protocol_error`, an empty lease, `false` | F1 |
| E24 | The owner reopens after the completion has returned | Ordinary admission; queued work runs against v25 | F2 |
| E25 | During the gap, a second `SqliteWriter` in the process opens the path | The owner's reopen gets `writer_already_open` | Lease gap |
| E26 | `SqliteMigrationRunner::enqueue` with a caller v1–v23 manifest | `{invalid_options, invalid_manifest}`; no SQL | R4; `sqlite_migrations.cpp:513–515` |
| E27 | Production `open()` of a v23 store, then `recognition_charge` | Head 23; charge {10, 1,009, 324, 3,704, 350,260}, within 12/187/1322 and 634/7334/693858 | L6; M8 |
| E28 | Fixture writer opened at v23; before admission, a raw connection applies fixture v24 (DDL and history row) | `catalog_mismatch`; rolled back; the caller probe's checkpoint log is exactly `{before_begin}` (no `before_statement`, `before_history` or `before_commit`); writer closed without `stopping_`; reopen gives head 24 | R943-1, R943-14; A3; §8 |
| E29 | Fixture writer opened at v23; before admission, a raw connection drops every object | `unsupported_version`; the probe log is exactly `{before_begin}`; `sqlite_schema` still empty; writer closed without `stopping_`. That bootstrap does not run before the comparison is covered by this reason code and by review | R943-1, R943-14; A3; §8 |
| E30 | Placement (review-only, not a test) | A list whose highest entry is vK gains vK+1, last. Tested by E03 (non-consecutive refuses) and #776's fake | L2; 776.42, 776.46 |
| E31 | Fixture writer opened at v23; before admission, a raw connection inserts a forged v24 row (fixture ID, wrong digest) | `catalog_mismatch`; probe log `{before_begin}`; writer closed without `stopping_`; reopen gives recognition refusal `catalog_mismatch` | R943-13; A3; §8 |
| E32 | Fixture executable: `sqlite_successor_catalog()` and `check_successor_literals` | Exactly two entries, v24 and v25, both IDs `fixture-`; the check accepts them | B3 |
| E33 | Suite: a variant list holding one entry with ID `fixture-successor-a-v1` | `check_successor_literals` false; `compile_successor_catalog` gives `invalid_manifest` | 943.2 (3) as refined by 943.3; L1, L4 |
| E34 | Suite: the fixture digests from `successor_fixture_digests.hpp` | None equals a v1–v23 digest or a production entry digest (vacuous for entries at merge; meaningful once each entry lands) | 943.3; B4 |

E27's sums, derived from the shipped query literals: 4 pre-queries (79 + 89 + 103 + 77 = 348 bytes; 4 rows, 6 cells, 104 B). Then one inspection: 31 + 187 + 166 + 183 + 46 + 48 = 661 bytes; 320 rows; 3,698 cells; and 13 + 346,492 + 116 + 3,525 + 10 = 350,156 B. The SQL is the same at every head, so the width 187 and the total 348 + 661 = 1,009 confirm #941 M8's reviewed 187/1009. Recognition's width cap `size > 187` (`sqlite_writer.cpp:500`) equals the schema query exactly.

## 11. Corrections to #941's reviewed 02.1 / 02.7 / 02.9 text

- **K01 (02.1)** The "full compiled v1–v24 manifest" becomes v1–v23 plus every list entry (v1–vN).
- **K02 (02.1)** The four `MigrationLimits` become rules computed from the list and sealed next to it (§4). The values at merge are {23, 55, 294, 2,073,591}. The v24 values {24, 55, 297, 2,232,302} move to #872's entry.
- **K03 (02.1)** "Writer session budgets (`StorageLimits`) are charged by the runner" is replaced by the sealed, capped allowance of §5 (730.3 criterion 3, 943.1), which tests can observe through `at_before_commit`.
- **K04 (02.1, 02.4)** Recompute-and-compare also covers the sealed limits and the allowance (730.3 criterion 2), and preflight runs at compilation.
- **K05 (C2, 02.4)** "Refuses both recognition and the advance" changes. Recognition uses only the literal check, at the expected-chain point. Only compilation recomputes, and it refuses the advance (L4, L6).
- **K06 (C2, 02.9)** The typed refusals before SQL become the ordered admission list of §7 with exact `MigrationAdmission` pairs. 02.9 refused every failed idle condition with `busy`; §7 refines that to `{wrong_thread, none}`, `{shutting_down, none}`, `{not_open, none}` and `{invalid_work, none}`, and keeps `busy` for the fence and for a non-idle writer. A3 makes the in-transaction head comparison a single check before any statement.
- **K07 (new, V872-1)** The private metered history append, with strictly increasing ordinals, replaces the runner's ordinary insert under the successor guard (A4).
- **K08 (02.9)** The admission predicate includes the successor fence and checks it before the other conditions (§7.2, V872-2). The refusal pair is `{busy, busy}`.
- **K09 (02.7, 02.9)** "Closes its connection after the commit" and "committed, no error, value present: close" apply only when at least one entry was applied; a verify-only advance stays open (R872-10). A committed error stops and closes in either flag state. "Rolled back: the writer stays open" excludes the A3 drift case, which closes without `stopping_`.
- **K10 (02.7)** In control (2), the `{23, 24}` plan gate (R3) moves to #872. Control (2) keeps the clock-staging refusal (R2) and adds the compiled head and false `verified_v22` and `verified_v23` (E15).
- **K11 (02.7)** Control (1) runs on the two-entry fixture list and crosses both entries (E12).
- **K12 (02.9)** The pending entry runs the runner body through `execute_work` under the allowance. It is pushed directly onto the empty queue, as `submit` does (`:1343`).
- **K13 (new)** New items: the placement rule L2, the production-gate pair, the build and fixture plan B1–B5 (943.2), and the census note that each entry's task owns its R1–R14 reader inventory.
- **K14 (943.2 (3) as refined by 943.3)** The reserved ID prefix `fixture-` is added to L1. The production `check_successor_literals` refuses it, and the fixture build requires it. E33 and E34 are the two tests.

## 12. Gates

- **G1** #943's implementation merges only after #966 (#867's implementation, head `2573c446`). Two reasons: #966's `routed_successor` builds on the `verified_v22`/`verified_v23` semantics that this writer change must preserve, and #966 rewrites `tests/qt/storage_021/control_tests.cpp` and edits `tests/qt/CMakeLists.txt`. This contract builds only on #867's merged contract (PR #948). Tests do not edit `control_tests.cpp` before #966 merges.
- **G2** This contract: Claude initial review → Codex verification → Claude closing review.
- **G3** The tests stage has its own PR: one test per E row except the review-only E30, reviewed, then an observed intended red.
- **G4** Production use stays gated by 609.16 and #855.
- **G5** #872, #730, #221, #816, #240 and #776 bind entries only after this contract merges. Their schema binding or implementation merge waits for #943's implementation (872.14). #776's tests PR 2 review starts when this contract merges (776.49).
- **Follow-up proposal (owner decision, not a requirement).** A `tools/check_project.py` rule that refuses `SUBATHON_SUCCESSOR_FIXTURE_CATALOG` in any non-test CMake target, and refuses a whole-archive or object-library link of `subathon_sqlite_successor_entries`.

## 13. Open questions

- None. r2's OQ-1 is decided by 943.3 (K14).

## 14. Changes

**r1 → r2**

- R943-1: A3 is one comparison before any statement or bootstrap, with a drift flag; new E28 and E29.
- R943-2: `at_before_commit` and `recognition_charge` seams; E17 asserts consumed equals the schedule and remaining equals zero; E27 gives exact charges.
- 943.1: caps in §5, stated against `valid_limits` and `:708`; OQ-1 (caps) removed.
- 943.2: B1–B5, E00, fixture IDs and the shared-file list; OQ-2 removed; new OQ-1 (version identity).
- Non-blocking items: drift close (§8), `check_successor_literals` (L4, L6), the F1 wording, §5 accuracy and merge values, E15's R2 refusal, K06's 02.9 refinements, A4 ordinals, E14, E30 (review-only) and the #948 invariant in §1.

**Review replies (R943-n).**
1. Fixed: A3 is one comparison, and E28/E29 add the raw-connection rows.
2. Fixed: the A6 meter reading drives E17, and `recognition_charge` drives E27.
3. Taken: an A3 mismatch closes without `stopping_` (§8 row, K09).
4. Taken: 943.1/943.2 are absorbed, the B1–B5 split includes the server CMake and the shared `tests/qt/CMakeLists.txt`, E02–E05 go through the pure seams, and the guard is only a follow-up proposal.
5. Taken differently: recognition no longer compiles. It uses the cheap literal check, with the dependency and its one-time cost stated (L4, L6).
6. Fixed: F1 now says the other paths are refused before SQL, with `busy` once their pre-checks pass.
7. Fixed: the row and byte claims, all three differences, the merge allowance with column counts, a bound budget of 0, and "about nine".
8. Taken: E15 keeps the R2 clock-staging refusal (K10).
9. Fixed: K06 names the four 02.9 refinements.
10. Taken: strictly increasing ordinals, E14's wording, E30 marked review-only, and the #948 invariant in §1.

**r2 → r3**
- R943-11: the width is 187 (the schema query), one inspection is 661 bytes, and E27 = {10, 1,009, …}. #941 M8 is confirmed, and the discrepancy sentence is gone.
- 943.3: the `fixture-` prefix is added to L1 and to `check_successor_literals`, whose behaviour depends on the macro. New E33 and E34, correction K14. OQ-1 is removed.
- R943-12 to R943-17: B3 becomes link selection with a behavioural proof (E32); the drift flag covers catalog-content refusals (E31); E28 and E29 assert the probe log; the reading carries the session width; ordinals are exact; the literal check's location, order and ID predicate are stated.

**Review replies, round 2 (R943-n).**
11. Fixed. I recomputed from the literals: 31 + 187 + 166 + 183 + 46 + 48 = 661, and 348 + 661 = 1,009. My r2 script had joined only two of the schema query's three literals.
12. Taken as link selection. The fixture executable compiles only the entries leaf and links the ordinary targets, so there is no copy set. The production member is never pulled, and a duplicate would fail loudly. E32 and E00 are the behavioural proof, the advisor stop line is kept, and the tools guard is only proposed (G5 follow-up).
13. Taken. The drift flag is set for every catalog-content refusal from the first inspection, but not for work errors; E31 is added.
14. Taken. E28, E29 and E31 assert that the probe log is exactly `{before_begin}`, and bootstrap-before-comparison is covered by the reason code and by review.
15. Taken. `SuccessorMeterReading` carries `statement_utf8_bytes`, and E14 and E17 assert that it equals the sealed width.
16. Taken. The ordinal is the version of the entry just applied, and each version is appended once.
17. Taken. The check is defined in `sqlite_successor_entries.cpp`, compile runs it first, and "valid" is `valid_id(id, 128)`; the macro-dependent `fixture-` rule is stated in L4.
18. Left to the coordinator (the PR body).
