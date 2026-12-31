# Guarded SQLite successor catalog — revision 1 (r5, with corrections K17 to K20)

STORAGE-035 [#943](https://github.com/Kernol12/subathon-bot-ai/issues/943), Tier A (migrations, the single writer, writer lifecycle). Origin: advisor decisions 872.4, 872.13 and 872.14 on [#872](https://github.com/Kernol12/subathon-bot-ai/issues/872), and 943.1–943.3 on #943. This contract reuses the reviewed Correction 02 text of PR [#941](https://github.com/Kernol12/subathon-bot-ai/pull/941) at `d0757603` (02.1, 02.7, 02.9; file SHA-256 `0e93a86d…a7d0`). It resolves the Codex verification blockers V872-1 and V872-2 and nit R872-10. Every change to the reused text is numbered under Corrections (§11), and every change since r1 under §14. Line references are to main `d1155019`; they equal the lines #941 cited at `26dc092e`.

## 1. Scope and ownership

- **In scope.** The sealed list `sqlite_successor_catalog()`, its compilation, the guarded advance from an authenticated head of v23 or later through the list, the writer's recognition of list heads, the successor fence and the writer lifecycle around the advance.
- **Out of scope.** Every concrete schema step: #872's v24 entry, #730, #816, #240 and #776 each add their own entry. Rebuild-kind entries (#221, 221.4). Reader routing (#867). Production use of populated stores, which stays gated by 609.16 and #855; the fresh store is §8a.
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
class SuccessorAdvanceAccess final {   // The fixture retains its hooks.
    static MigrationAdmission enqueue(SqliteWriter &, V23Cancellation, SqliteMigrationRunner::Completion,
                                      std::function<void(SuccessorMeterReading)> at_before_commit = {},
                                      std::function<void()> after_commit = {}); // throws → E39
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
- **L4 — refusal.** The whole list refuses with `invalid_manifest` on any mismatch, a failed preflight, an allowance above a cap or a v1–v23 failure. These are runtime typed refusals at first use; no compile-time refusal is claimed. A refused compilation refuses the advance at admission. Writer recognition does not compile. It uses `check_successor_literals` (L6), which is defined in the leaf `sqlite_successor_entries.cpp`. The check covers consecutive versions from 24; IDs valid under the shared `valid_id(id, 128)` (`sqlite_catalog_inspection.cpp:94–101`), as inspection calls it (`:190`), and unique against v1–v23 and each other. Preflight calls `valid_id` with `limits.id_bytes` ≤ 128 (`sqlite_migrations.cpp:87`), so compilation is at least as strict; the prefix chain over the literal digests; and the reserved prefix. Built without `SUBATHON_SUCCESSOR_FIXTURE_CATALOG`, it refuses any `fixture-` ID. Built with the macro (only in the named fixture executables, B2 and K18–K21), it requires the `fixture-` prefix. The check is a strict subset of compilation, so the two cannot disagree in the accepting direction. If that check fails, recognition refuses `invalid_manifest`, but only where it would use the expected chain, after the `LIMIT 22` count (`sqlite_writer.cpp:529–535`). Stores that recognition leaves earlier are unchanged.
- **L5 — exact capability sets [C4].** Recognized heads are exactly {22, 23} plus each entry version. Admitted advance heads are exactly {23} plus each entry version. Consumers keep exact literal sets next to themselves, never ranges or `>=`. `verified_v22`/`verified_v23` and #867's `routed_successor` stay unchanged. This task adds no witness for an entry head. Each entry adds its own exact witness and its #867 routing term in its own change (#867 EP2; EP4 is not triggered).
- **L6 — recognition.** `inspect_writer_catalog`'s expected chain (`sqlite_writer.cpp:540–567`) appends each entry's literal ID, literal digest and projection. Recognition keeps its literal-digest path, which skips recompute and preflight. Its only new dependency is the literals leaf, and the literal check runs once per process: about 24 × 32 bytes of hashing at merge. When the check passes, open behaviour at merge is unchanged. `open()` keeps its consumed recognition charge for `recognition_charge`, which only the testing friend reads. The caps stay 12/187/1322 and 634/7334/693858. An entry whose recognition charge would exceed a cap raises it in its own reviewed change (#941 M8 precedent).
- **L7 — shipped-list gate (V943-3).** The literal path is sound only for a list that compiles, and the build guarantees that rather than `open()`. The required `qt` CI job runs E01 on the production list as built: `compile_successor_catalog` must succeed, and every sealed value must equal its computed value.
  - So a change that alters an entry's statement or projection without re-sealing its digest, prefix and limits cannot merge, and no shipped build recognises a store at that head.
  - The gate is generic over the list, so it covers every later entry. E37 shows it on the non-empty fixture list.
  - If an entry is re-sealed after it ships, a store written by the earlier build carries the old literal digest and refuses `catalog_mismatch`, which fails closed.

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

A successful inspection at head h costs 6 statements and `P_h + h + 3` rows: the encoding row, the schema rows (12 columns), the header row (7), the history rows (7 each) and the integrity row. The FK check returns no row (`sqlite_catalog_inspection.cpp:139–208`, `:230–239`). Each applied entry v adds `|statements_v|` DDL statements and one history append. There is no schema read between entries.

- `result_rows` = max over h of `(P_h + h + 3) + (P_N + N + 3)`.
- `statements` = max over h of `6 + Σ_{v=h+1..N} (|statements_v| + 1) + 6`.
- `result_value_bytes` = max over h of `inspection_bytes(h) + inspection_bytes(N)`, charged by `consume_value` (`sqlite_connection.hpp:93–120`): 8 bytes per value plus its UTF-8 or blob payload. A schema row costs `112 + 2·(|type|+|name|+|tbl_name|+|sql|)`. A history row costs `103 + 2·|id|`. The encoding row costs 13, the header row 116 and the integrity row 10.
- `statement_utf8_bytes` = the widest statement in the schedule: an inspection query, an entry statement or an append text.

Moving from h to h+1 removes `|statements_{h+1}| + 1` statements, so statements peak at h = 23. It adds one history row and the new schema objects to the first inspection. Entries are additive, so rows and value bytes peak at h = N, with two full inspections of N. At N = 31 the allowance is 57 statements, width 3,564, 818 rows and 876,480 value bytes.

**At merge (verify-only at v23):** statements 12, width 187 (the schema query, `sqlite_catalog_inspection.cpp:244–246`; the history query is 183 and the header query 166), rows 640 = 2 × 320, and value bytes 700,312 = 2 × 350,156. These were derived independently from the sealed v23 projection and the v1–v23 IDs. The 350,156 B per inspection equals #941 M8's reviewed v24 pass (352,983 − 104 pre-query bytes − 2,723 for v24).

**Caps (943.1).** Statements 256, width 65,536, rows 4,096 and value bytes 4,194,304. These are four times the default `StorageLimits` counts and value bytes, and the default width (`sqlite_writer.hpp:42–49`). They are stated against the writer's own validated maxima. `valid_limits` (`sqlite_writer.cpp:346–350`) only requires each field to be greater than 0. The only lower writer cap, `min(statement_utf8_bytes, 65536)` (`:708`), applies to Review sessions and equals the width cap. So no writer maximum is lower, and the writer does not change. A computed allowance above a cap refuses the list (L4). A composition-constraint line is on #294.

## 6. The guarded advance

- **A1 — path [02.1].** The advance runs in the existing runner body (`sqlite_migrations.cpp:238–299`) under a **successor guard** that is separate from the clock guard (`RequestState::guard`, `:146–155`). The compiled manifest replaces any supplied manifest; a caller supplies none. Statements run through the compiled-SQL path (`:356–362`, `sqlite_writer.cpp:897–906`). Caller manifests above v22 stay refused before validation or SQL (`sqlite_migrations.cpp:509–517`, R4).
- **A2 — no clock-only steps [02.7].** The successor guard skips the clock predecessor inspection and its ledger (`:307–333`) and the empty-checkpoint check (`post_empty`, `:23–25`, `:274–275`). It never calls `verified_advance` (`:277–278`), so `execute_work` never sets the literal `{22, none}` (`sqlite_writer.cpp:1210–1217`). Populated stores keep every row byte for byte, clock rows included.
- **A3 — one head comparison, before any statement or bootstrap.** The first act after `begin()` is `inspect_store` with the compiled manifest, which gives the in-transaction head. It must equal the head recognized at admission (§7). Otherwise the advance refuses before any statement, schema read, append or `bootstrap()` (`:252–253`): `unsupported_version` when the in-transaction head is below 23 (0 included), and `catalog_mismatch` otherwise. The guard sets its **drift flag** and the session rolls back (§8). The drift flag is also set when this first inspection throws a catalog-content refusal: `foreign_store`, `catalog_mismatch`, `unsupported_catalog_format`, `unsupported_version`, `unsupported_encoding`, `schema_mismatch` or `integrity_failed`. It is not set for a work error (`busy`, `resource_limit`, `uncertain_outcome`, `writer_unavailable`, `inspection_failed`, `sql_failure`). A change made outside the writer can surface as one of these, for example by exhausting the exact allowance, and the writer then stays open at its cached head. This asymmetry is accepted, for three reasons: the session rolls back; main behaves the same for any out-of-band change under an open writer; and the premises are one writer per path and the OPS-02 stopped-server hold (#855). When the heads are equal, the advance applies every entry above the head in version order, and applies nothing at N.
- **A4 — history append (V872-1).** After each entry's statements, a private, metered append writes the history row. The key-restricted function `append_successor_history(CompiledMigrationSqlKey, ticket, ordinal)` reads the version, ID and digest from the sealed entry in the leaf. That entry equals the compiled one, because admission's compilation succeeded (§7.5). So the function takes no caller-chosen values, and the writer depends only on the leaf (L6). The ordinal must be the version of the entry whose statements have just completed (h + 1, h + 2, … ≤ N), and each version is appended once. Anything else fails with `protocol_error`. It composes the literal statement as `sqlite_v23_rebuild.cpp:589–593` does: `INSERT INTO main.subathon_migration_history(version,migration_id,content_sha256) VALUES (<v>,'<id>',X'<hex>')`, with no bindings. `<id>` is rendered as an SQLite string literal, with every `'` doubled, because `valid_id` admits `'` (0x27). `<hex>` is the digest's 64 lowercase hex digits. The text is assembled by concatenation, or by one multi-argument `QString::arg`, never by chained `.arg` calls. Chained calls would rescan the substituted ID as a format string, and an ID can contain `%` and digits. The width that is charged and sealed (§5) is the width of the rendered statement (V943-1, V943-6). It is charged through `execute_metered` to the session allowance. It is accepted only on a session that the writer created for a successor pending entry. Under that guard, the runner's ordinary insert at `:264–267` is not used. Ordinary policy is unchanged: `allowed_writer_sql`, `allowed_governing_sql` (`sqlite_writer.cpp:294–343`), `SqliteWorkState::execute` (`:683–689`) and `valid_batch` (`:352–366`). The same text submitted as ordinary work or as a batch still refuses. Each applied entry appends exactly one row, in version order.
- **A5 — final check.** The final `inspect_store` compares the entire schema and every history digest. A schema difference refuses `schema_mismatch`, and a different head refuses `catalog_mismatch`. Either rolls back. If at least one entry was applied, the guard then sets its **applied flag** before `commit()`.
- **A6 — cancellation and meter reading.** The caller's `V23Cancellation` probe runs at the runner's existing checkpoints (`:240`, `:257`, `:262`, `:276`), and cancellation rolls back. Only through the testing friend, `at_before_commit` receives the session's remaining counters and its `statement_utf8_bytes` limit at `before_commit`. Commit charges nothing (`run_control`), so that reading is final. Also only through the testing friend, `after_commit` runs right after `commit()` returns. If it throws, the work ends `committed` with `work_exception` (E39).

## 7. Admission and the successor fence [02.9; V872-2]

The fixture and the private unfinished-copy step use the same ordered checks on one owner-thread call. A refusal runs no SQL, takes no fence and calls no completion.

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
- **F2 — release.** The fence is released only after the completion returns, when the dispatch-local pending entry (`:1225`) is destroyed after `complete()` (`:1258`). No Impl state is touched after user code (`:1256–1257`). Neither `close()` nor `shutdown()` clears the fence. Unlike `v23_reservation_` (`:1063–1064`), the fence member expires only when the pending entry is destroyed (V943-2). So it stays observable through the whole delivery, including a `shutdown()` called inside the completion and the skipped delivery of F3. While it lives, every admission in F1 refuses, Review acquisition (`:1371`) included, and `enqueue`/`enqueue_work` report `busy` ahead of `shutting_down`. So inside the completion, before or after a reopen or a shutdown, every admission above refuses. The owner submits new work after the completion returns.
- **F3 — skipped.** A stop requested before dispatch skips the advance. The completion reports `{not_started, writer_unavailable}` with reason `writer_unavailable`, as the v23 job does (`:1228–1230`, `:1246`). The fence is held through that completion too.

## 8. Writer after the advance [02.7; 02.9; R872-10]

The disposition runs in `dispatch` after `execute_work` returns and before the completion. It reads the applied and drift flags together with the committed phase, never `advanced()` (`:628`):

| Outcome | Writer |
| --- | --- |
| Committed, no error, value present, applied flag set (≥ 1 entry) | `close()` without `stopping_`, which releases the lease. The owner reopens through the normal authenticated `open()` (`:946–981`), which re-verifies the catalog |
| Committed, no error, value present, applied flag unset (verify-only at N) | Stays open; `catalog_` unchanged; no reopen is needed [R872-10] |
| Committed with an error or without a value (either flag state) | `stopping_ = true` and `close()`, as at `:1213–1215` (E39) |
| Outcome unknown | The existing `make_unknown` → `fail_close_` stop-and-close (`:842–851`, `:1196–1199`) |
| Rolled back with the drift flag set (A3) | `close()` without `stopping_`, so the owner's reopen re-authenticates the changed file and no session sees the stale head |
| Other rollback, or not started | Stays open at its authenticated pre-advance head |

The writer never holds a head that open-time recognition did not produce. The advance changes `catalog_` only through `close()` (`catalog_ = {}`, `:1126`) and the reopen.

**Lease gap [02.9].** `close()` releases the in-process writer lease (`:1127`, registry `:43–69`), and the reopen takes it again (`:958`). In between, another `SqliteWriter` in the same process could take the path, and the owner's reopen would then get `writer_already_open`. The lease never covers other processes. Production runs the advance only under an OPS-02 hold on a stopped server (#855), so no second writer is expected. A verify-only advance has no gap.

The unguarded enqueue_successor_advance always refuses with invalid_options and resource_limit. Only the fixture and the private unfinished-copy step can reach the sealed advance. The step has no production caller yet. The fresh entry remains §8a.

**Build and fixture list [943.2].**
- **B1.** The production literals live in a leaf target, `subathon_sqlite_successor_entries` (`src/sqlite_successor_entries.cpp`), which `subathon_sqlite_writer` links privately, as it links `subathon_sqlite_v23_step` (`server/CMakeLists.txt:109–124`). The leaf links, in this order after itself, `subathon_sqlite_v22_catalog`, `subathon_sqlite_v23_step`, `subathon_sqlite_catalog_inspection` (for `valid_id`) and `Qt6::Core`. The compiler and the entry points live in `subathon_sqlite_successor_advance` (EXCLUDE_FROM_ALL, `src/sqlite_successor_catalog.cpp`), which links the v23 rebuild and migration targets.
- **B2.** The fixture list is `tests/qt/storage_035/successor_fixture_entries.inc`. It holds two synthetic additive entries (fixture tables, IDs `fixture-successor-a-v1` and `fixture-successor-b'quoted'%3-v1`. The second exercises A4's escaping and the no-rescan rule. Its v25 append is 197 bytes rendered and would be 195 counted with the raw ID, so it is uniquely the widest statement: every fixture DDL statement is at most 187 bytes, the schema-query floor). When `SUBATHON_SUCCESSOR_FIXTURE_CATALOG` is defined, `sqlite_successor_entries.cpp` includes the fixture list in place of its production literals, following `sqlite_v23_rebuild.cpp:12–14`. No production or library target defines the macro or puts the fixture directory on its include path. Under K18, a named test executable may compile its own `fixture-` list under the same gate (§11).
- **B3 — link selection.** Only the test executable `server_storage_035_fixture` defines the macro for this list; K18–K21 name the other test executables that define it for their own list. It compiles one production source itself, `sqlite_successor_entries.cpp`, as `server_storage_021_stage1_negative` compiles `sqlite_v23_rebuild.cpp` (`tests/qt/CMakeLists.txt:439–447`). It links the ordinary targets and the leaf's dependencies (B1), so no other source is copied.
  - The leaf TU has exactly two strong external definitions, `sqlite_successor_catalog()` and `check_successor_literals()`, and the fixture build has the same two.
  - An archive member is pulled only for an undefined symbol, so the production leaf member is never linked into the fixture executable. If it were, the link would fail on duplicate symbols.
  - Preconditions (R943-19):
    1. Both functions are ordinary strong external definitions, not inline, template or weak, in both builds.
    2. `SUBATHON_SUCCESSOR_FIXTURE_CATALOG` is tested only inside `sqlite_successor_entries.cpp` and changes no header that the writer or advance objects include.
    3. The fixture object is on the executable's link line ahead of the archives, as CMake orders it.
    4. No `--allow-multiple-definition`, and no whole-archive or object-library link of the leaf.
  - E32 sees exactly the two fixture entries, E42 sees its own v24 entry and E00 sees the production list. `tools/binary_closure.py` checks only shared libraries, so it cannot prove this.
  - If the toolchain pulls the production member anyway, the work stops and goes to the advisor.
- **B4.** The executable `server_storage_035_suite` links the production targets. E00 checks the shipped entries, and the production-list rows run here. Two rows come from 943.3, and both run here. E33: an otherwise valid production-built variant holding a `fixture-` ID is refused, and its re-sealed non-reserved control is accepted. E36 is the fixture build's inverse. E34: the fixture digests are not equal to any v1–v23 digest or any production entry digest. E34 reads them from a data-only header, `tests/qt/storage_035/successor_fixture_digests.hpp`, which the `.inc` also includes; the list itself is not compiled into the suite. Variant lists for E02–E05 are copies of the fixture list, each with one field changed, passed to the pure `compile_successor_catalog` and `check_successor_literals` inside `server_storage_035_fixture`. None of E02–E05 needs its own build. E42 uses a separate executable because admission always takes the built list.
- **B5.** The test author derives every fixture digest, prefix, limit and allowance independently of the implementation.

## 8a. Fresh store [#1304; board.133 S6]

- **FS1 — entry.** `enqueue_fresh_store(SqliteWriter &, V23Cancellation, SqliteMigrationRunner::Completion)` is a production entry. It takes a proven-empty store (head 0) to the compiled head N in one writer transaction, without an OPS-02 hold: there is nothing to back up (S6). `SuccessorAdvanceAccess::enqueue_fresh` adds only the testing hooks of A6.
- **FS2 — admission.** In order, on one owner-thread call, and a refusal runs no SQL: §7 items 1–5; a recognition refusal → `{invalid_options, <that reason>}`; recognized head 0 → fresh; recognized head N → verify-only; any other recognized head → `{invalid_options, feature_not_implemented}`; §7 item 8. Acceptance takes the successor fence (F1–F3).
- **FS3 — emptiness proof.** The first act after `begin()` (BEGIN IMMEDIATE) is `inspect_store` with the compiled v1–vN manifest. Head 0 means `main.sqlite_schema` has no row, the encoding is UTF-8 and the integrity and foreign-key checks pass (`sqlite_catalog_inspection.cpp:143`). With no table there is no row. Recognition's head 0 is not this proof: it also covers foreign files and heads 1–21 (`sqlite_writer.cpp:699`).
- **FS4 — non-empty store.** An in-transaction head that differs from the admitted head, or a catalog-content refusal, rolls back before any statement, bootstrap or append, and sets the drift flag (A3, §8). The reason is `feature_not_implemented` for an authenticated head 1 … N−1, and the catalog-content reason otherwise. Nothing is written. Program reports store.refused and never advances an older store. Updates of a non-empty store stay with #855.
- **FS5 — schedule.** At head 0: `bootstrap()`, then every compiled statement of v1 … vN in version order through the compiled-SQL path (A1). The five v23 statements run on empty tables with foreign keys ON and WAL kept: no v23 pragma window and no copy comparison. Then one metered literal history append per version 1 … N, rendered as in A4 (v1–v22 from `sqlite_v22_catalog()`, v23 from `sqlite_v23_step_data()`, entries from the leaf). No schema read between steps. The final `inspect_store` must equal N, or `catalog_mismatch` and rollback. Then the applied flag (A5), the `before_commit` probe and the commit. At head N the session inspects only and the writer stays open (§8).
- **FS6 — allowance (the 609.16 empty-store profile).** The session meter is a sealed `fresh` allowance next to `sealed`, recomputed and compared at compilation (L3, L4) and gated in required CI (L7). Statements `4 + 3 + Σ_{v=1..N}(|statements_v| + 1) + 6`; rows `2 + (P_N + N + 3)`; value bytes `23 + inspection_bytes(N)`; width: the widest statement, append or inspection query; bound values 45 B (the bootstrap header row). The caps are 943.1's. The fresh allowance meters only the head-0 run: at head N > 0 the verify-only session is metered with §5's existing sealed `allowance` (l.85–101), which E14 uses at 25.
- **FS7 — crash and re-run.** FS5 is one transaction. A rollback, a cancellation, a crash before commit or a full disk (`sql_failure`) leaves head 0, and the same call runs again from the start. A lost commit acknowledgement takes the `outcome_unknown` stop (§8). The next open finds head 0 or N, and FS2 admits both.
- **FS8 — unchanged.** `enqueue_successor_advance`, `inspect_v23_pre_open`, `enqueue_v23_rebuild` and its fixture-only `Ops02UpdateHold` refuse as on main. Their 609.16 ceilings for populated stores stay open for #855 and #869.

## 8b. Catalog format 2 [#738; 738.9, 738.11]

`SuccessorCatalog::catalog_format` tags the whole list, 1 by default. The shipped list has format 1, so §§1–8a describe the program unchanged, and the shipped format-2 list is empty. A list of format 2 differs only here:

- **List and compilation (L1–L4, §§4–5).** It must not be empty and carries a fresh allowance. Its versions run from 1, and IDs, prefix chain and digests start without v1–v23. The compiled manifest has format 2 and the starts 0…N. The formulas, seals and caps are the same; the advance is costed from version 1. Every other tag refuses `invalid_manifest`.
- **Recognition (L5, L6).** The full metered inspection runs without the format-1 filters on presence, first digest, row count and head. Only an empty file gives head 0. Every version 1…N is recognized and governing, and everything else is a refusal, never unrestricted work. The witnesses `verified_v22` to `verified_v38` are false.
- **Header.** `inspect_store` compares the stored format with the manifest before any history or version decision (`unsupported_catalog_format`). `bootstrap()` writes the format of the manifest.
- **Advance and fresh store (§§6–8a).** The advance admits 1…N, the fresh entry 0 or N. Drift to a lower number gives `unsupported_version` only at head 0. Every history row, from version 1, is appended from its list entry. The transaction, the fence, the settlement and the refusing public advance are the same.
- **This program and a format-2 store.** A store whose first history row is not v1 opens at head 0, and the fresh entry rolls back with `unsupported_catalog_format`. With the shipped history under format 2, recognition refuses with that reason. Neither writes anything.

`server_storage_035_format_2` compiles the leaf with its own list of three steps (K18). `server_storage_035_format_current` links the shipped list. Their rows G01–G08, N01–N03, C01 and C02 are in `tests/qt/storage_035/format2/`.

## 9. Migration-catalog delta [C2]

- `sqlite_migrations.cpp:511–512`: versions above the protected v22 prefix are reserved for the private compiled owners, the v23 rebuild and the successor list.
- `sqlite_writer.cpp:467–468`: a recognized protected head is 22, 23 or a successor entry.
- `docs/contracts/migration-catalog-v1.md` names no v23 and needs no sentence change.

## 10. Examples

E42 runs in `server_storage_035_mismatch` (N = 24). Other fixture rows run in `server_storage_035_fixture` (N = 25). Production rows run in `server_storage_035_suite`. On the production list a verify-only advance keeps the writer open (E14), so a reopen would get `writer_already_open` (V943-7). Every row whose result is an admission refusal also checks that the main file digest and the WAL are unchanged and that no completion ran. In-transaction refusals (E18, E28, E29, E31, E42) deliver their completion, and their file equals the state before the advance.

| # | Input | Expected result | Source |
| --- | --- | --- | --- |
| E00 | Production list | At K21, `entries` holds the eight production entries v24 through v31 | 943.2 (2) |
| E01 | Shipped-list gate, in required CI: `compile_successor_catalog(production list as built)` | Compiles, and every sealed value equals its computed value. At K21, N = 31 with limits {31, 55, 375, 3,583,515} and allowance {57, 3,564, 818, 876,480}. Check the v24–v30 prefix seals too. L5 defines the exact recognized and admitted heads. | §3 L3, §4, §5 |
| E02 | Fixture variant with one entry's digest literal changed by one bit | `compile` gives `invalid_manifest`, and `check_successor_literals` is false (the prefix chain breaks) | 02.4; L4 |
| E03 | Fixture variants: a wrong prefix literal; versions 24 and 26; one statement changed with its byte count kept, so limits and allowance are unchanged, and the literals kept | `invalid_manifest` for all three; the third isolates digest recomputation. The literal check is false for the first two and true for the third, so recognition does not recompute | L1, L3, L4 |
| E04 | Fixture variant with one sealed `MigrationLimits` value or allowance field ±1 from the computed value | `invalid_manifest` | 730.3 criterion 2; L3 |
| E05 | Independently re-sealed fixture variants at and above each cap (rows 4,096 and 4,098, since two inspections of N always give an even maximum) | Accepted at each cap, `invalid_manifest` above it | 943.1; §5; V943-5 |
| E06 | Production entry on any writer | `{invalid_options, resource_limit}`; no fence | C2; §8 |
| E07 | Admission off the owner thread | `{wrong_thread, none}` | §7.1 |
| E08 | Admission with a queued `WriteBatch`, active work, Review active or a live v23 reservation | `{busy, busy}`; no fence | 02.9 control (4); §7.4 |
| E09 | Admission on an exact v22 store, and on a head-0 store with fewer than 22 rows | `{invalid_options, unsupported_version}` | C2; §7.7 |
| E10 | Fixture store with a forged v24 row (fixture ID, wrong digest) | Recognition `catalog_mismatch`; admission `{invalid_options, catalog_mismatch}` | 02.2 pattern; §7.6 |
| E11 | Fixture store at v26 (one past the list) | Admission `{invalid_options, unsupported_version}` | 872.11; §7.6 |
| E12 | Fixture: populated v23 store with clock checkpoint and evidence rows, advanced | Committed; report `{current, 25, 25, 2}`; history gains (24, id, digest) and then (25, id, digest), one row each; every earlier row byte-equal; writer closed with `stopping_` unset | 02.7 control (1); 730.3 criterion 1; A2, A4 |
| E13 | Fixture: v24 store, advanced | Applies only v25; `applied` 1; one history row | A3 |
| E14 | Verify-only at N: the production list at v31 through the testing friend, and fixture v25 | Committed; `applied` 0; the reading's `statement_utf8_bytes` equals the sealed width and the production reading has 45 statements, 0 bindings, 0 rows and 0 bytes left; writer open with `catalog_` unchanged; a `WriteBatch` sent after the completion returns is admitted | R872-10; §8; A6 |
| E15 | After E12, the same process reopens the same `SqliteWriter` | `open()` returns `none`; head 25, governing; `verified_v22` and `verified_v23` false; clock initial staging (`sqlite_application_bundle.cpp:124`) returns `invalid_statement` and writes no rows; a governed batch commits | 02.7 control (2); L5, L6 |
| E16 | On v23 and on reopened fixture v25: the A4 insert text as ordinary work and as a batch | `invalid_statement` and `invalid_batch`, as on main | V872-1; A4 |
| E17 | Fixture E12, E13 and E14 with `at_before_commit` | Consumed (allowance − remaining) equals the independently derived schedule for the admitted head. Remaining (statements, rows, value bytes) at h = 23, 24 and 25 respectively are (0, 5, 1,420), (2, 3, 921) and (5, 0, 0). Bindings remaining 0; `statement_utf8_bytes` equals the sealed width | §5; A6 |
| E18 | Fixture advance cancelled at `before_commit` | Rolled back, `cancelled`; schema and rows unchanged; writer open at v23; a clean retry applies each entry once | A6; #941 precommit oracle |
| E19 | Fixture advance with `lose_next_commit_ack` | `outcome_unknown` / `uncertain_outcome`; writer stopping and closed; later `open()` gets `shutting_down` | §8; `:842–851` |
| E20 | `shutdown()` after admission and before dispatch | Skipped; `{not_started, writer_unavailable}`, reason `writer_unavailable` | F3 |
| E21 | Fixture, inside E12's completion: a `Work` and a `WriteBatch` submitted without a reopen and after one | `busy` each; neither runs, against either writer | 02.9 control (3); F1, F2 |
| E22 | Fixture, inside E12's completion after the reopen: a second successor request | `{busy, busy}`; no SQL; the reopened writer stays open | V872-2; §7.2 |
| E23 | Fixture, inside E12's completion after the reopen: `run_idle_owner_work`, v23 `acquire`, Review `acquire` | `protocol_error`, an empty lease, `false` | F1 |
| E24 | Fixture: after E12's completion has returned, the owner reopens | Ordinary admission; queued work runs against v25 | F2 |
| E25 | Fixture: in E12's lease gap (inside its completion, before the reopen), a second `SqliteWriter` in the process opens the path | The owner's reopen gets `writer_already_open` | Lease gap |
| E26 | `SqliteMigrationRunner::enqueue` with a caller v1–v23 manifest | `{invalid_options, invalid_manifest}`; no SQL | R4; `sqlite_migrations.cpp:513–515` |
| E27 | Production `open()` of a v23 store, then `recognition_charge` | Head 23; charge {10, 1,009, 324, 3,704, 350,260}, within 12/187/1322 and 634/7334/693858 | L6; M8 |
| E28 | Fixture writer opened at v23; before admission, a raw connection applies fixture v24 (DDL and history row) | `catalog_mismatch`; rolled back; the caller probe's checkpoint log is exactly `{before_begin}` (no `before_statement`, `before_history` or `before_commit`); writer closed without `stopping_`; reopen gives head 24 | R943-1, R943-14; A3; §8 |
| E29 | Fixture writer opened at v23; before admission, a raw connection drops every object | `unsupported_version`; the probe log is exactly `{before_begin}`; `sqlite_schema` still empty; writer closed without `stopping_`. That bootstrap does not run before the comparison is covered by this reason code and by review | R943-1, R943-14; A3; §8 |
| E30 | Placement (review-only, not a test) | A list whose highest entry is vK gains vK+1, last. Tested by E03 (non-consecutive refuses) and #776's fake | L2; 776.42, 776.46 |
| E31 | Fixture writer opened at v23; before admission, a raw connection inserts a forged v24 row (fixture ID, wrong digest) | `catalog_mismatch`; probe log `{before_begin}`; writer closed without `stopping_`; reopen gives recognition refusal `catalog_mismatch` | R943-13; A3; §8 |
| E32 | Fixture executable: `sqlite_successor_catalog()` and `check_successor_literals` | Exactly two entries, v24 and v25, both IDs `fixture-`; the check accepts them | B3 |
| E33 | Suite: a one-entry v24 variant with ID `fixture-successor-a-v1`, otherwise valid, its digest, prefix, limits and allowance independently re-sealed for that ID. The same entry with the non-reserved ID `successor-control-a-v1`, also re-sealed, is the control | Reserved: `check_successor_literals` false, `compile_successor_catalog` gives `invalid_manifest`. Control: check true, and compile succeeds with N = 24 | 943.2 (3) as refined by 943.3; L1, L4; R943-20 |
| E34 | Suite: the fixture digests from `successor_fixture_digests.hpp` | None equals a v1–v23 digest or a production entry digest (vacuous for entries at merge; meaningful once each entry lands) | 943.3; B4 |
| E35 | Fixture: E12's v25 append, ID `fixture-successor-b'quoted'%3-v1` | Rendered `… VALUES (25,'fixture-successor-b''quoted''%3-v1',X'<64 hex>')`, with `%3` intact. The row reads back with the raw ID byte for byte, and reopen authenticates v25. The append is the schedule's widest statement, so the fixture's sealed width, independently derived, is 197; a seal counted with the raw ID (195) fails compilation. E17's reading gives `statement_utf8_bytes` 197 | V943-1, V943-6; A4; §5 |
| E36 | Fixture: a variant with entry 25's ID changed to the non-reserved `successor-control-b-v1`, independently re-sealed | The fixture build's `check_successor_literals` is false; `compile_successor_catalog` gives `invalid_manifest` | R943-20; L4 |
| E37 | Fixture: the E01 gate run on the fixture list as built, and on E03's changed-statement variant | The list passes. The variant fails the gate (`invalid_manifest`) although `check_successor_literals` is true. It is the same test function as E01 | V943-3; L7 |
| E38 | Immediately after successor admission returns, before dispatch, in the same owner-thread turn: a `Work` and a `WriteBatch` | `busy` each; neither runs before or after the advance | V943-4; F1 |
| E39 | Fixture: an authenticated populated v23 store, advanced with an `after_commit` hook that throws `std::runtime_error` | `committed` / `work_exception`, reason `sql_failure`, no report. No runner catch records a reason for an ordinary exception (`sqlite_migrations.cpp:287–298`), and the completion maps `work_exception` to `sql_failure` (`:497–498`, `:157–173`). The writer is stopping and closed, and its `open()` gets `shutting_down`. A new `SqliteWriter` opens at head 25 and reads history rows 24 and 25, so both entries persisted | V943-4, V943-8; §8; A6 |
| E40 | Fixture, inside E12's completion after the reopen: `shutdown()`, then Review `acquire`, `enqueue` and a second successor request. Production list, inside E20's skipped completion: Review `acquire` | `false`, `busy` and `{busy, busy}`; then `false`. After the completion returns, `enqueue` gets `shutting_down` and the shutdown completion runs | V943-2; F2, F3 |
| E41 | Apply each production entry in order to a v23 store in the test | After each step the complete SQLite schema equals that entry's projection. Report the version on mismatch | K21 |
| E42 | A sealed fixture v24 creates a table with a different column name from its projection | Rolled back with `schema_mismatch`, main file and WAL unchanged, writer still open at v23 | A5, §8, K21 |
| X01 | New path (no file); `open()`; `enqueue_fresh_store` | Committed; report `{current, N, N, N}`; history rows 1 … N carry the sealed version, ID and digest; the schema equals the sealed vN projection; writer closed without `stopping_` | Scope: head 0 to current head; FS5 |
| X02 | An existing zero-length file | As X01 | FS3 |
| X03 | After X01 the same process reopens | `open()` returns `none`; head N, governing; `verified_v22` and `verified_v23` false; W1 initial staging commits (ruling 1296.1); a governed batch commits | Scope; FS5 |
| X04 | X01, observed | No `Ops02UpdateHold` and no `V23RebuildAccess::acquire`; after the commit `journal_mode` is `wal` and `foreign_keys` is 1 | Scope: no OPS-02 hold; FS5 |
| X05 | X01 with `at_before_commit` | Consumed equals the independently derived FS6 schedule; remaining statements, rows, values and bindings are 0; width equals the sealed width | FS6 (609.16) |
| X06 | Shipped-list gate on the production list | The fresh allowance compiles, equals its seal and is within the caps | FS6; L7 |
| X07 | Fresh entry on the reopened X03 store (head N) | Committed; `applied` 0; writer open; main file and WAL unchanged | FS2; FS5 |
| X08 | Fresh entry on stores at heads 22, 23 and 24 | `{invalid_options, feature_not_implemented}`; no completion; main file and WAL unchanged | Refusal; not in scope (#855) |
| X09 | Fresh entry on a v21 store (recognized 0) | Rolled back, `feature_not_implemented`; probe log `{before_begin}`; file unchanged; writer closed without `stopping_`; reopen gives head 0 | Refusal; FS3, FS4 |
| X10 | Fresh entry on a file with one foreign table holding one row | Rolled back, `foreign_store`; probe log `{before_begin}`; file unchanged | Refusal; FS4 |
| X11 | Writer opened on an empty file; a raw connection creates a table before admission | Rolled back, `foreign_store`; probe log `{before_begin}`; writer closed without `stopping_` | Refusal; FS3 |
| X12 | Off the owner thread; queued batch, active work, Review or live fence; after `shutdown()`; closed writer; null completion; forged v24 row | §7 pairs: `wrong_thread`, `{busy, busy}`, `shutting_down`, `not_open`, `invalid_work`, `{invalid_options, catalog_mismatch}`; no SQL | Refusal; FS2 |
| X13 | X01 cancelled at `before_commit` | Rolled back, `cancelled`; `sqlite_schema` empty; a clean retry gives X01 | FS7 |
| X14 | X01 with `lose_next_commit_ack` | `outcome_unknown`, `uncertain_outcome`; writer stopping and closed; a new writer opens head N and the fresh entry is verify-only | FS7 |
| X15 | X01 with an `after_commit` hook that throws | `committed`, `work_exception`, reason `sql_failure`; a new writer opens head N | FS7; E39 |

E27's sums, derived from the shipped query literals: 4 pre-queries (79 + 89 + 103 + 77 = 348 bytes; 4 rows, 6 cells, 104 B). Then one inspection: 31 + 187 + 166 + 183 + 46 + 48 = 661 bytes; 320 rows; 3,698 cells; and 13 + 346,492 + 116 + 3,525 + 10 = 350,156 B. Recognition's width cap `size > 187` (`sqlite_writer.cpp:500`) equals the schema query exactly.

## 11. Corrections to #941's reviewed 02.1 / 02.7 / 02.9 text

- **K01 (02.1)** The "full compiled v1–v24 manifest" becomes v1–v23 plus every list entry (v1–vN).
- **K02 (02.1)** The four `MigrationLimits` become rules computed from the list and sealed next to it (§4). The values at merge are {23, 55, 294, 2,073,591}. The v24 values {24, 55, 297, 2,232,302} move to #872's entry.
- **K03 (02.1)** "Writer session budgets (`StorageLimits`) are charged by the runner" is replaced by the sealed, capped allowance of §5 (730.3 criterion 3, 943.1), which tests can observe through `at_before_commit`.
- **K04 (02.1, 02.4)** Recompute-and-compare also covers the sealed limits and the allowance (730.3 criterion 2), and preflight runs at compilation.
- **K05 (C2, 02.4)** "Refuses both recognition and the advance" changes. Recognition uses only the literal check, at the expected-chain point. Only compilation recomputes, and it refuses the advance (L4, L6).
- **K06 (C2, 02.9)** The typed refusals before SQL become the ordered admission list of §7 with exact `MigrationAdmission` pairs. 02.9 refused every failed idle condition with `busy`; §7 refines that to `{wrong_thread, none}`, `{shutting_down, none}`, `{not_open, none}` and `{invalid_work, none}`, and keeps `busy` for the fence and for a non-idle writer. A3 makes the in-transaction head comparison a single check before any statement.
- **K07 (new, V872-1)** The private metered history append replaces the runner's ordinary insert under the successor guard (A4). It uses exact ordinals and renders the ID as an escaped SQLite string literal (V943-1), so it departs from #609's unescaped `:589` pattern.
- **K08 (02.9)** The admission predicate includes the successor fence and checks it before the other conditions (§7.2, V872-2). The refusal pair is `{busy, busy}`.
- **K09 (02.7, 02.9)** "Closes its connection after the commit" and "committed, no error, value present: close" apply only when at least one entry was applied; a verify-only advance stays open (R872-10). A committed error stops and closes in either flag state. "Rolled back: the writer stays open" excludes the A3 drift case, which closes without `stopping_`.
- **K10 (02.7)** In control (2), the `{23, 24}` plan gate (R3) moves to #872. Control (2) keeps the clock-staging refusal (R2) and adds the compiled head and false `verified_v22` and `verified_v23` (E15). R2 also admits routed heads 23–25 on an empty store (ruling 1296.1); E15's fixture head is unrouted.
- **K11 (02.7)** Control (1) runs on the two-entry fixture list and crosses both entries (E12).
- **K12 (02.9)** The pending entry runs the runner body through `execute_work` under the allowance. It is pushed directly onto the empty queue, as `submit` does (`:1343`).
- **K13 (new)** New items: the placement rule L2, the production-gate pair, the build and fixture plan B1–B5 (943.2), and the census note that each entry's task owns its R1–R14 reader inventory.
- **K14 (943.2 (3) as refined by 943.3)** The reserved ID prefix `fixture-` is added to L1. The production `check_successor_literals` refuses it, and the fixture build requires it. The tests are E33 (with its re-sealed control), E34 and the inverse E36.
- **K15 (02.9, V943-2)** 02.9's "`shutdown()` also clears it" is reversed. Only the pending entry's destruction, after delivery returns, releases the fence (F2, E40).
- **K16 (C2, 02.4, V943-3)** K05's literal-only recognition depends on the shipped-list gate L7 (E01, E37).
- **K17 (872.18, compatible)** Each successor entry's task updates the at-merge rows E00, E01, E14 and E38, and any other row that pins the production list or its head (see RATES-015 item 03.11 in [rate-sync-publication-v1.md](rate-sync-publication-v1.md)). It does so with independently derived values, under independent test review and a fresh red.
- **K18 (776.60, 776.63, compatible growth of 943.2's scope and the §8 shared files)** A named test executable may compile its own `fixture-` list under the same gate, with no production effect. Its target compiles the real leaf `sqlite_successor_entries.cpp` itself and sets `SUBATHON_SUCCESSOR_FIXTURE_CATALOG`. Its own `successor_fixture_entries.inc` is reached through that target's include path. The list uses only `fixture-` IDs, consecutive from 24 (L1, L2). Every seal is derived in code from shipped data, never handwritten, and checked against the shipped `compile_successor_catalog`. The B3 link rules and preconditions apply unchanged. The production list, every production and library target, and E00, E33, E34 and E36 are unchanged. Named executables: `server_rules_007_stage1` and `server_rules_007_successor_fixture` (`tests/qt/rules_007/`), whose list is RULES-007's fixture vN (#776). Fixture vN shares only the `rule-chain-state-v1.md` §3 statements with the future production RULES-007 entry, not its version. That entry's version is bound next-free when its migration slot comes (776.1; v24 belongs to RATES-015 under 872.3). In the rules_007 fixture build, vN sits at v23 + 1 by L2. The drift gate compares the production RULES-007 entry's statements with fixture vN's, whatever that entry's version. Its ID (`fixture-` prefix) and digest differ, which is how it carries no production identity (943.2 (3) as refined by 943.3).
- **K19 (776.79–776.87, PR #1018 fix round 1; replaces K18's v23 + 1 placement for the rules_007 list)** RULES-007's production entry is v25 on RATES-015's v24 (776.81). The rules_007 list therefore has two `fixture-` entries, so that the rates and plan gates can be shown open at the RULES-007 head (776.79):
  - v24 copies the production rates v24 entry. Its statements are the reviewed independent test literal `rates_015::statement` (`tests/qt/rates_015/v24_entry.hpp`), and its projection is derived in code from them, so its seals stay derived as K18 requires. The projection is the full v24 catalog projection (L1): the sealed v23 projection plus the three rate objects, in canonical order (L4). The three objects are read from `sqlite_schema` after the statement is applied: the table `subathon_rate_sync_publication_occurrences` with its SQL, and the indexes `sqlite_autoindex_subathon_rate_sync_publication_occurrences_1` and `_2`, both with null SQL, the same shape as the leaf's `v24_objects` (I776K-11, V776K-1). The production literals are compiled out of a fixture build, so the drift row in `server_rules_007_successor_fixture` anchors on the shipped identity instead: it recomputes `migration_content_sha256({24, rates_v24_identity.id, <fixture v24 statements>, <full fixture v24 projection>})`, which returns 32 raw bytes, and requires its `.toHex()` (64 lowercase hex characters) to equal `rates_v24_identity.step_sha256_hex` (`sqlite_successor_catalog.hpp:41-43`) (V776K-1). The step digest covers the version, ID, statements and projection (`sqlite_migrations.cpp:551-563`), so this proves byte equality with the shipped entry. Its ID is the reserved `fixture-rates-v24`, as L1, K14 and E36 require of a fixture build, so its digest differs and it is not `verified_v24` (776.79 as adjusted by 776.83).
  - v25 is fixture vN, appended by L2. It shares only the `rule-chain-state-v1.md` §3 statements with the production RULES-007 entry, which the drift gate compares.
  - `CatalogWriterAccess::verified_rules007` resolves the entry at the verified head from `sqlite_successor_catalog().entries`. It holds only when that entry's ID and step digest both equal one of two named identity constants: the sealed production RULES-007 literal, or the rules_007 fixture vN identity (776.84). Both constants sit together in one place, with a comment that the fixture identity can never match in production, because `check()` refuses `fixture-` IDs there (K14, E36). The fixture vN identity's step digest is a literal in production code (776.87). K18 stays true: the fixture list's seal is still derived in code from `rule_chain_vn_ddl.hpp`, and the literal is only a check against it. Every gate that includes `verified_v24` also holds at it.
  - Permanent controls:
    - `verified_rules007` is false at production rates v24 and at storage-035's fixture v24;
    - `verified_v24` is false at the RULES-007 head, and at `fixture-rates-v24` at 24 (776.83);
    - every shipped `verified_v24` gate also holds at the RULES-007 head: `routed_successor` (`sqlite_successor_readers.hpp:16`), the two plan gates (`sqlite_application_plans.cpp:447-448`, `:476-477`) and the bundle gate (`sqlite_application_bundle_access.cpp:196-197`);
    - `verified_rules007` and `routed_successor` are false on E13's advanced storage-035 fixture v25 store (`fixture_b_id`), which pins the ID half; a head-only mutant (`head == 25`) fails it. The pattern is `rates_015_fixture_v24_is_not_routed` (`fixture_lifecycle_tests.cpp:298-310`, 872.24);
    - in a production build, recognition refuses a store whose head-25 history carries the fixture vN ID, so `verified_rules007` is never true there (776.84 (i)). This is part (a)'s row in `server_storage_035_suite`. Its store is a verified production rates-v24 store (advanced through the production list, so its v24 history row is the shipped rates identity), plus one test-seeded v25 history row carrying the fixture vN ID and a well-formed 32-byte digest. A store advanced through the rules_007 fixture list would already differ at v24 (`fixture-rates-v24`) and mask the intended red. Recognition thus reaches v25: `unsupported_version` before part (a), which is the observable intended red, and `catalog_mismatch` after it (V776K-2). Its expected value is the refusal for a history row that does not match the compiled list once the production v25 entry exists, `catalog_mismatch`: "A recognition refusal → `{invalid_options, <that reason>}`: a forged row gives `catalog_mismatch` and a head past the list gives `unsupported_version`" (§7 item 6; E10, E31), not today's `unsupported_version` (776.87);
    - the digest half of `verified_rules007` holds by construction: a verified head's entry is the compiled list's entry (L6), see 872.24. It has no row and no helper (776.84 (ii) as settled by 776.87);
    - a row in `server_rules_007_successor_fixture` asserts that the production-side fixture vN identity constant, 64 lowercase hex characters, equals the `.toHex()` of the 32-byte `migration_content_sha256` step digest derived in code from `rule_chain_vn_ddl.hpp` (776.87, V776K-1).
  - The production list rules, K14, E33, E34 and E36 are unchanged. E00 is unchanged by this correction; part (a) updates the at-merge rows (E00, E01, E14, E38) under K17 when it appends production v25. Part (a) also fixes the stale leaf comment at `sqlite_successor_entries.cpp:5` (I776F-4, I776K-9). Moving the RULES-007 rows from v24 to v25 is a revised baseline: test-only, no assertion weakened, independent test review and a fresh red.
- **K20 (776.86, 776.90; renames K18's named executable, no behaviour change)** The 776.86 pure move splits `server_rules_007_stage1` into `server_rules_007_upgrade`, `server_rules_007_chain` and `server_rules_007_milestones` (`tests/qt/rules_007/`). K18's named executables are therefore those three and `server_rules_007_successor_fixture`. Each compiles the rules_007 fixture list under the same gate, with the same B3 link rules and preconditions; nothing else in K18 or K19 changes.
- **K21 (#1523, 1262.2 point 1)** The successor advance inspects only at the start and end (§5, A4–A5). One `BEGIN IMMEDIATE` transaction excludes other writers between entries. Only compiled statements run, entries only add objects, and the final inspection checks the whole schema and every digest before commit. E41 checks intermediate projection literals that the final inspection cannot see. E42 adds `server_storage_035_mismatch` to K18's named executables with its own one-entry fixture list. The clock guard and caller paths through v22 keep their per-step schema checks. Probes, statement and append order, the caps and FS5–FS6 stay unchanged.

## 12. Gates

- **G1** #943's implementation merges only after #966 (#867's implementation, head `2573c446`). Two reasons: #966's `routed_successor` builds on the `verified_v22`/`verified_v23` semantics that this writer change must preserve, and #966 rewrites `tests/qt/storage_021/control_tests.cpp` and edits `tests/qt/CMakeLists.txt`. This contract builds only on #867's merged contract (PR #948). Tests do not edit `control_tests.cpp` before #966 merges.
- **G2** This contract: Claude initial review → Codex verification → Claude closing review.
- **G3** The tests stage has its own PR: one test per E row except the review-only E30, reviewed, then an observed intended red.
- **G4** Production use of populated stores stays gated by 609.16 and #855; §8a's fresh store is not.
- **G5** #872, #730, #221, #816, #240 and #776 bind entries only after this contract merges. Their schema binding or implementation merge waits for #943's implementation (872.14). #776's tests PR 2 review starts when this contract merges (776.49).
- **Follow-up proposal (owner decision, not a requirement).** A `tools/check_project.py` rule that refuses `SUBATHON_SUCCESSOR_FIXTURE_CATALOG` in any non-test CMake target, and refuses a whole-archive or object-library link of `subathon_sqlite_successor_entries`.

## 13. Open questions

- None. r2's OQ-1 is decided by 943.3 (K14).

## 14. Changes

The change history from r1 to K20 is §14 at `c62572266052266ebcaa9eb5b9d5fb55761b7f75` (l.269–316); #1304 (advisor 1304.1) added §8a and X01–X15 and cut this section to this line.
