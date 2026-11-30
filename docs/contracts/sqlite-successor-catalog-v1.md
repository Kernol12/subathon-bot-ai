# Guarded SQLite successor catalog — revision 1

STORAGE-035 [#943](https://github.com/Kernol12/subathon-bot-ai/issues/943), Tier A (migrations, the single writer, writer lifecycle). Origin: advisor decisions 872.4, 872.13 and 872.14 on [#872](https://github.com/Kernol12/subathon-bot-ai/issues/872). This contract reuses the reviewed Correction 02 text of PR [#941](https://github.com/Kernol12/subathon-bot-ai/pull/941) at `d0757603` (02.1, 02.7, 02.9; file SHA-256 `0e93a86d…a7d0`) and resolves the Codex verification blockers V872-1 and V872-2 and nit R872-10. Every change to the reused text is numbered under Corrections. Line references are to main `d1155019`; they equal the lines #941 cited at `26dc092e`.

## 1. Scope and ownership

- **In scope.** The sealed list `sqlite_successor_catalog()`, its compilation, the guarded advance from an authenticated head of v23 or later through the list, the writer's recognition of list heads, the successor fence and the writer lifecycle around the advance.
- **Out of scope.** Every concrete schema step: #872's v24 entry, #730, #816, #240 and #776 each add their own entry. Rebuild-kind entries (#221, 221.4). Reader routing (#867). Production use, which stays gated by 609.16 and #855.
- **At merge the production list is empty.** The compiled head is v23, the advance is verify-only, and no reader, oracle or frozen assertion changes. STORAGE-021 `V23Drift::future` keeps its v24 specimen and its `unsupported_version` result. Its 02.2 revision belongs to the first entry (#872). Each entry's task owns its catalog reader inventory (#941 R1–R14) with one upgrade control per reader (`docs/AGENT_WORKFLOW.md`, "SQLite catalog step").
- **Owner.** The storage module. Owned paths (implementation proposal): new `server/src/sqlite_successor_catalog.hpp/.cpp`; edits in `sqlite_writer.cpp` and `sqlite_migrations.cpp`; one new `tests/qt/` suite enrolled in the existing `qt` job.

## 2. Interface (private, `server/src/sqlite_successor_catalog.hpp`)

```cpp
namespace subathon::server::detail {
// One additive entry: {version, id, statements, projection, step digest, prefix}.
using SuccessorEntry = V23StepData;
// The advance session's private meter. It replaces the open() StorageLimits for that one session.
struct SuccessorAllowance { qsizetype statements, statement_utf8_bytes, result_rows, result_value_bytes; };
struct SealedSuccessorLimits { MigrationLimits migration; SuccessorAllowance allowance; };
struct SuccessorCatalog { std::span<const SuccessorEntry> entries; SealedSuccessorLimits sealed; };
// Sealed literals only. A later step appends exactly one entry and re-seals `sealed`.
[[nodiscard]] const SuccessorCatalog &sqlite_successor_catalog() noexcept;

struct CompiledSuccessorCatalog {
    MigrationManifest manifest;   // v1..vN with every statement and projection (canonical order)
    QList<QByteArray> hashes;     // recomputed step digests, equal to the sealed literals
    MigrationLimits limits;       // computed, equal to sealed.migration
    SuccessorAllowance allowance; // computed, equal to sealed.allowance, within the cap
};
// Compiled once at first use, like compiled_v23() (sqlite_v23_rebuild.cpp:86-89).
[[nodiscard]] const std::variant<CompiledSuccessorCatalog, MigrationReason> &compiled_successor_catalog();

// Production entry: {invalid_options, resource_limit} before any other check, fence or SQL.
[[nodiscard]] MigrationAdmission enqueue_successor_advance(SqliteWriter &, V23Cancellation,
                                                           SqliteMigrationRunner::Completion);
namespace testing { class SuccessorAdvanceFixture; }
class SuccessorAdvanceAccess final {   // the only real admission; reached from tests only
    static MigrationAdmission enqueue(SqliteWriter &, V23Cancellation,
                                      SqliteMigrationRunner::Completion);
    friend class testing::SuccessorAdvanceFixture;
};
} // namespace subathon::server::detail
```

The completion receives the runner's ordinary `MigrationResult` (`sqlite_migrations.cpp:492–505`): a report `{current, N, N, applied}` only for a normal committed result.

## 3. The list and its compilation [872.4; 02.4]

- **L1 — shape and order.** Entries are additive. Versions are consecutive from 24. Each projection is the full catalog projection. Each prefix is SHA-256 of all earlier raw step digests (v1–v23 from `compile_v23`, then earlier entries) followed by the entry's own digest. No `kind` field.
- **L2 — placement.** A step binds "next free after the current head" when it gets the migration slot (872.3, 776.1): its entry version is the highest version in the list on `main` plus one, appended last. There are no reserved versions or gaps. A test fake (#776 `FakeSuccessorCatalog`) places its entry by the same rule, and any difference goes to the advisor (776.42, 776.46).
- **L3 — recompute and compare.** Compilation starts from `compile_v23()`'s v1–v23 result (`sqlite_v23_rebuild.cpp:43–84`). It recomputes each entry's digest from its statements and projection with `migration_content_sha256`, and compares it with the literal digest. It also compares the running prefix with the literal prefix. Then it computes the four `MigrationLimits` (§4) and the allowance (§5), and compares each with `sealed`. Then it runs runner preflight (`sqlite_migrations.cpp:61–118`) on the compiled manifest with those limits.
- **L4 — refusal.** Any mismatch, a failed preflight, an allowance above the cap or a v1–v23 failure makes the whole list refuse with `invalid_manifest`. These are runtime typed refusals at first use; no compile-time refusal is claimed. A refused list refuses the advance at admission. Writer recognition refuses with `invalid_manifest` only where it would use the expected chain, after the `LIMIT 22` count (`sqlite_writer.cpp:529–535`). Stores that recognition leaves earlier are unchanged.
- **L5 — exact capability sets [C4].** Recognized heads are exactly {22, 23} plus each entry version. Admitted advance heads are exactly {23} plus each entry version. Consumers keep exact literal sets next to themselves, never ranges or `>=`. `verified_v22`/`verified_v23` and #867's `routed_successor` stay unchanged. This task adds no witness for an entry head. Each entry adds its own exact witness and its #867 routing term in its own change (#867 EP2, EP4 not triggered).
- **L6 — recognition.** `inspect_writer_catalog`'s expected chain (`sqlite_writer.cpp:540–567`) appends each compiled entry's ID, sealed digest and projection. Recognition keeps its literal-digest path, which skips preflight. Its caps stay at 12/187/1322 and 634/7334/693858. An entry whose recognition charge would exceed a cap raises it in its own reviewed change (#941 M8 precedent).

## 4. Preflight limits [02.1]

The advance runs runner preflight on the full compiled v1–vN manifest with the sealed `MigrationLimits`. Each value is computed from the compiled list and sealed at that exact value:

| Limit | Rule | At merge (empty list, N = 23) | Default |
| --- | --- | --- | --- |
| `versions` | N | 23 | 256 |
| `id_bytes` | longest step ID in v1–vN | 55 (v23) | 128 |
| `schema_objects` | largest projection in v1–vN | 294 (v23) | 256, which refuses |
| `manifest_utf8_bytes` | preflight's count over v1–vN (`:91–101`) | 2,073,591 = 1,748,014 + 161,912 + 163,665 | 16,777,216 |

The merge values come from the #941 figures that two reviews confirmed independently (v21 anchor `tests/qt/storage_027/catalog_tests.cpp:15`). The tests stage confirms them with the real preflight. Preflight's fixed checks also apply: catalog format 1, store identity, starting versions 0…N strictly increasing, consecutive versions, unique valid IDs, reserved objects exact, no duplicates.

## 5. Session allowance [730.3 criterion 3]

The advance session's statement, row and value-byte counters are set to the sealed `allowance`. That replaces the `open()` `StorageLimits` for this one session, as recognition uses its own fixed allowance (`sqlite_writer.cpp:490–499`). The allowance is never unlimited. For each admitted head h it is computed from the runner's read schedule. `P_v` is the projection size of version v. A successful inspection at head h costs 6 statements and `P_h + h + 3` rows. The rows are the encoding row, the schema rows, the header row, the history rows and the integrity row; the FK check returns no row (`sqlite_catalog_inspection.cpp:139–208`, `:230–239`).

- `result_rows` = max over h of `(P_h + h + 3) + Σ_{v=h+1..N} P_v + (P_N + N + 3)`.
- `statements` = max over h of `6 + Σ_{v=h+1..N} (|statements_v| + 2) + 6`.
- `result_value_bytes`: the same reads charged by `consume_value` (`sqlite_connection.hpp:93–120`): 8 bytes per value plus its UTF-8 or blob payload, over the rows that the sealed projections and the history imply.
- `statement_utf8_bytes`: the widest statement in the schedule.

The maximum is at h = 23, because `charge(h) − charge(h+1) = P_h − 1 > 0`. A cross-check is the 730.3 estimate of 941 rows and 1,052,097 B for #872 alone, which is above the 1,024-row and 1,048,576 B defaults. At merge the schedule is verify-only at v23: 12 statements and `2 × (294 + 23 + 3)` = 640 rows. A computed allowance above the cap refuses the list (L4). The cap is OQ-1.

## 6. The guarded advance

- **A1 — path [02.1].** The advance runs in the existing runner body (`sqlite_migrations.cpp:238–299`) under a **successor guard** that is separate from the clock guard (`RequestState::guard`, `:146–155`). The compiled manifest replaces any supplied manifest; a caller supplies none. Statements run through the compiled-SQL path (`:356–362`, `sqlite_writer.cpp:897–906`). Caller manifests above v22 stay refused before validation or SQL (`sqlite_migrations.cpp:509–517`, R4).
- **A2 — no clock-only steps [02.7].** The successor guard skips the clock predecessor inspection and its ledger (`:307–333`) and the empty-checkpoint check (`post_empty`, `:23–25`, `:274–275`). It never calls `verified_advance` (`:277–278`), so `execute_work` never sets the literal `{22, none}` (`sqlite_writer.cpp:1210–1217`). Populated stores keep every row byte for byte, clock rows included.
- **A3 — heads.** At admission the writer's recognized head must be in the admitted set of L5 (§7). In the transaction, `inspect_store` with the compiled manifest must return that same head. A head below 23 refuses `unsupported_version`, and a head of 23 or more that differs from the admitted head refuses `catalog_mismatch`. The advance then applies every entry above the head in version order, and at the compiled head it applies nothing.
- **A4 — history append (V872-1).** After each entry's statements and schema check, the history row is written by a private, metered append. The key-restricted function `append_successor_history(CompiledMigrationSqlKey, ticket, ordinal)` reads version, ID and sealed digest from the compiled list itself, so it takes no caller-chosen values. It composes the literal statement as `sqlite_v23_rebuild.cpp:589–593` does: `INSERT INTO main.subathon_migration_history(version,migration_id,content_sha256) VALUES (<v>,'<id>',X'<hex>')`, with no bindings. It is charged through `execute_metered` to the session allowance. It is accepted only on a session that the writer created for a successor pending entry. Under that guard, the runner's ordinary insert at `:264–267` is not used. Ordinary policy is unchanged: `allowed_writer_sql`, `allowed_governing_sql` (`sqlite_writer.cpp:294–343`), `SqliteWorkState::execute` (`:683–689`) and `valid_batch` (`:352–366`). The same text submitted as ordinary work or as a batch still refuses. Each applied entry appends exactly one row, in version order.
- **A5 — final check.** The final `inspect_store` must equal N (`:272–273`), or the advance refuses `catalog_mismatch` and rolls back. If at least one entry was applied, the guard then sets its own **applied flag** on the work state before `commit()`.
- **A6 — cancellation.** The caller's `V23Cancellation` probe runs at the runner's existing checkpoints (`:240`, `:257`, `:262`, `:276`). Cancellation rolls back.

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

On acceptance the writer pushes one pending entry directly onto the empty queue, not through `enqueue_work`, and schedules it. The entry owns a successor fence, modelled on `Pending::v23_fence` (`:1076–1080`). Impl holds the fence as its own weak member, separate from `v23_reservation_`, because `close()` resets `v23_reservation_` (`:1124`).

- **F1 — checks.** Wherever main checks `v23_reservation_`, it also checks the fence. `enqueue` and `enqueue_work` return `busy` (`:987`, `:1007`), `run_idle_owner_work` returns `protocol_error` (`:1032`), and `V23RebuildAccess::acquire` and `ContributionReviewWriterAccess::acquire` refuse (`:1315`, `:1371`). `CatalogWriterAccess::enqueue` and the clock advance go through `enqueue_work`, so they also get `busy`. `open()` does not check the fence, because it is the reopen. `SqliteReader` is a separate read-only connection.
- **F2 — release.** The fence is released only after the completion returns, when the dispatch-local pending entry (`:1225`) is destroyed after `complete()` (`:1258`). No Impl state is touched after user code (`:1256–1257`). `close()` leaves the fence; `shutdown()` clears it (`:1063–1064`). So inside the completion, before or after a reopen, every admission above refuses. The owner submits new work after the completion returns.
- **F3 — skipped.** A stop requested before dispatch skips the advance, and the completion reports `{not_started, writer_unavailable}` with reason `writer_unavailable`, as the v23 job does (`:1228–1230`, `:1246`).

## 8. Writer after the advance [02.7; 02.9; R872-10]

The disposition runs in `dispatch` after `execute_work` returns and before the completion. It reads the applied flag together with the committed phase, never `advanced()` (`:628`):

| Outcome | Writer |
| --- | --- |
| Committed, no error, value present, flag set (≥ 1 entry applied) | `close()` without `stopping_`, which releases the lease; the owner reopens through the normal authenticated `open()` (`:946–981`), which re-verifies the catalog |
| Committed, no error, value present, flag unset (verify-only at N) | Stays open; `catalog_` unchanged; no reopen is needed [R872-10] |
| Committed with an error or without a value (flag set or unset) | `stopping_ = true` and `close()`, as at `:1213–1215` |
| Outcome unknown | The existing `make_unknown` → `fail_close_` stop-and-close (`:842–851`, `:1196–1199`) |
| Rolled back or not started | Stays open at its authenticated pre-advance head |

The writer never holds a head that open-time recognition did not produce. The advance changes `catalog_` only through `close()` (`catalog_ = {}`, `:1126`) and the reopen.

**Lease gap [02.9].** `close()` releases the in-process writer lease (`:1127`, registry `:43–69`), and the reopen takes it again (`:958`). In between, another `SqliteWriter` in the same process could take the path, and the owner's reopen would then get `writer_already_open`. The lease never covers other processes. Production runs the advance only under an OPS-02 hold on a stopped server (#855), so no second writer is expected. A verify-only advance has no gap.

**Production gate [C2].** `enqueue_successor_advance` refuses `{invalid_options, resource_limit}` until the 609.16 ceilings are reviewed and #855 issues OPS-02 holds, as `inspect_v23_pre_open` does (`sqlite_v23_rebuild.cpp:603–607`). Tests reach the real admission only through `testing::SuccessorAdvanceFixture`, as with `V23InspectionAccess`.

**Fixture list (OQ-2).** The production list is empty, so the tests reach applied advances through a sealed two-entry fixture list (synthetic additive v24 and v25 tables). It replaces the production list only in a test executable built with a dedicated compile definition, following the v23 negative fixture (`tests/qt/CMakeLists.txt:439–447`). Production targets never contain it. The test author derives the fixture digests, prefixes, limits and allowance independently of the implementation.

## 9. Migration-catalog delta [C2]

- `sqlite_migrations.cpp:511–512`: versions above the protected v22 prefix are reserved for the private compiled owners, the v23 rebuild and the successor list.
- `sqlite_writer.cpp:467–468`: a recognized protected head is 22, 23 or a compiled successor entry.
- `docs/contracts/migration-catalog-v1.md` names no v23 and needs no sentence change.

## 10. Examples

"Fixture" rows use the §8 fixture list (N = 25). Every refusal row also checks that the main file digest and the WAL are unchanged and that no completion ran.

| # | Input | Expected result | Source |
| --- | --- | --- | --- |
| E01 | Production list (empty) compiled | Compiles; N = 23; limits {23, 55, 294, 2,073,591}; recognized {22, 23}; admitted {23} | §3 L3, §4; `sqlite_v23_rebuild.cpp:43–84` |
| E02 | Fixture with one entry's digest literal changed by one bit | Whole list `invalid_manifest`; admission `{invalid_options, invalid_manifest}`; opening a ≥ 22-row store gives recognition refusal `invalid_manifest` | 02.4; L4 |
| E03 | Fixture with a wrong prefix literal, or versions 24 and 26 | `invalid_manifest` as in E02 | L1, L3 |
| E04 | Fixture with one sealed `MigrationLimits` value or allowance field ±1 from the computed value | `invalid_manifest` | 730.3 criterion 2; L3 |
| E05 | Fixture whose computed allowance exceeds the cap | `invalid_manifest` | 730.3 criterion 3; §5 |
| E06 | Production entry on any writer | `{invalid_options, resource_limit}`; no fence | C2; §8 |
| E07 | Admission off the owner thread | `{wrong_thread, none}` | §7.1 |
| E08 | Admission with a queued `WriteBatch`, active work, Review active or a live v23 reservation | `{busy, busy}`; no fence | 02.9 control (4); §7.4 |
| E09 | Admission on an exact v22 store, and on a head-0 store with fewer than 22 rows | `{invalid_options, unsupported_version}` | C2; §7.7 |
| E10 | Fixture store with a forged v24 row (fixture ID, wrong digest) | Recognition `catalog_mismatch`; admission `{invalid_options, catalog_mismatch}` | 02.2 pattern; §7.6 |
| E11 | Fixture store at v26 (one past the list) | Admission `{invalid_options, unsupported_version}` | 872.11; §7.6 |
| E12 | Fixture: populated v23 store with clock checkpoint and evidence rows, advanced | Committed; report `{current, 25, 25, 2}`; history gains (24, id, digest) and then (25, id, digest), one row each; every earlier row byte-equal; writer closed with `stopping_` unset | 02.7 control (1); 730.3 criterion 1; A2, A4 |
| E13 | Fixture: v24 store, advanced | Applies only v25; `applied` 1; one history row | A3 |
| E14 | Verify-only at N (production v23, and fixture v25) | Committed; `applied` 0; writer stays open with `catalog_` unchanged; a `WriteBatch` sent after the completion returns is admitted | R872-10; §8 |
| E15 | After E12, the same process reopens the same `SqliteWriter` | `open()` returns `none`; head 25, governing; `verified_v22` and `verified_v23` false; never `{22, none}`; a governed batch commits | 02.7 control (2); L5, L6 |
| E16 | On v23 and on reopened fixture v25: the A4 insert text as ordinary work and as a batch | `invalid_statement` and `invalid_batch`, as on main | V872-1; A4 |
| E17 | E12's session trace | Charged statements, rows and value bytes equal the computed schedule for h = 23 | §5 |
| E18 | Fixture advance cancelled at `before_commit` | Rolled back, `cancelled`; schema and rows unchanged; writer open at v23; a clean retry applies each entry once | A6; #941 precommit oracle |
| E19 | Fixture advance with `lose_next_commit_ack` | `outcome_unknown` / `uncertain_outcome`; writer stopping and closed; later `open()` gets `shutting_down` | §8; `:842–851` |
| E20 | `shutdown()` after admission and before dispatch | Skipped; `{not_started, writer_unavailable}`, reason `writer_unavailable` | F3 |
| E21 | A `Work` and a `WriteBatch` submitted inside the completion, without a reopen and after one | `busy` each; neither runs, against either writer | 02.9 control (3); F1, F2 |
| E22 | A second successor request inside the completion after the reopen | `{busy, busy}`; no SQL; the reopened writer stays open | V872-2; §7.2 |
| E23 | Inside the completion after the reopen: `run_idle_owner_work`, v23 `acquire`, Review `acquire` | `protocol_error`, an empty lease, `false` | F1 |
| E24 | The owner reopens after the completion has returned | Ordinary admission; queued work runs against v25 | F2 |
| E25 | During the gap, a second `SqliteWriter` in the process opens the path | The owner's reopen gets `writer_already_open` | Lease gap |
| E26 | `SqliteMigrationRunner::enqueue` with a caller v1–v23 manifest | `{invalid_options, invalid_manifest}`; no SQL | R4; `sqlite_migrations.cpp:513–515` |
| E27 | Production recognition of a v23 store | Head 23 with an unchanged charge within 12/187/1322 and 634/7334/693858 | L6; M8 |
| E28 | A list whose highest entry is vK gains the next step | The new entry is vK+1, last; the #776 fake follows the same rule | L2; 776.42, 776.46 |

## 11. Corrections to #941's reviewed 02.1 / 02.7 / 02.9 text

- **K01 (02.1)** The "full compiled v1–v24 manifest" becomes v1–v23 plus every list entry (v1–vN).
- **K02 (02.1)** The four `MigrationLimits` become rules computed from the list and sealed next to it (§4). The values at merge are {23, 55, 294, 2,073,591}. The v24 values {24, 55, 297, 2,232,302} move to #872's entry.
- **K03 (02.1)** "Writer session budgets (`StorageLimits`) are charged by the runner" is replaced by the sealed, capped allowance of §5 (730.3 criterion 3).
- **K04 (02.1, 02.4)** Recompute-and-compare now also covers the sealed limits and the allowance (730.3 criterion 2), and preflight runs at compilation.
- **K05 (C2, 02.4)** The recognition refusal for a failed list is limited to the point where recognition uses the expected chain (L4).
- **K06 (C2)** The typed refusals before SQL become the ordered admission list of §7 with exact `MigrationAdmission` pairs. The in-transaction head must equal the admitted head (A3).
- **K07 (new, V872-1)** The private metered history append replaces the runner's ordinary insert under the successor guard (A4).
- **K08 (02.9)** The admission predicate includes the successor fence and checks it before the other conditions (§7.2, V872-2). The refusal pair is `{busy, busy}`.
- **K09 (02.7, 02.9)** "Closes its connection after the commit" and "committed, no error, value present: close" apply only when at least one entry was applied. A verify-only advance stays open (R872-10). The applied flag is set only when an entry was applied. A committed error stops and closes whether or not the flag is set.
- **K10 (02.7)** The `{23, 24}` plan-gate (R3) and clock-staging (R2) checks of control (2) move to #872. Here control (2) asserts the compiled head and false `verified_v22` and `verified_v23` (E15).
- **K11 (02.7)** Control (1) runs on the two-entry fixture list and crosses both entries (E12).
- **K12 (02.9)** The pending entry runs the runner body through `execute_work` under the allowance. It is pushed directly onto the empty queue, as `submit` does (`:1343`).
- **K13 (new)** The placement rule L2, the production gate pair, the fixture list and the census note (each entry's task owns its R1–R14 reader inventory and upgrade controls).

## 12. Gates

- **G1** #943's implementation merges only after #966 (#867's implementation, head `2573c446`). Two reasons: #966's `routed_successor` builds on the `verified_v22`/`verified_v23` semantics that this writer change must preserve, and #966 rewrites `tests/qt/storage_021/control_tests.cpp`. This contract builds only on #867's merged contract (PR #948). Tests do not edit that file before #966 merges.
- **G2** This contract: Claude initial review → Codex verification → Claude closing review.
- **G3** The tests stage has its own PR: one test per E row, reviewed, then an observed intended red. OQ-1 and OQ-2 are answered first.
- **G4** Production use stays gated by 609.16 and #855.
- **G5** #872, #730, #221, #816, #240 and #776 bind entries only after this contract merges. Their schema binding or implementation merge waits for #943's implementation (872.14). #776's tests PR 2 review starts when this contract merges (776.49).

## 13. Open questions

- **OQ-1** What are the allowance caps? Proposal: statements 256, statement width 65,536, rows 4,096, value bytes 4,194,304. That is four times the default counts and the default width. It holds about ten #872-sized entries above v23, at about 1,118 B per charged row (730.3). A list above the cap refuses until a reviewed change raises it.
- **OQ-2** Can the tests stage use the sealed two-entry fixture list, built only into a test executable with its own compile definition (§8)? The production list is empty, so there is no other way to apply an entry before #872 binds.
