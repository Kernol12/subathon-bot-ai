# Qt SQL single writer v1: corrections

Corrects [`sqlite-writer-v1.md`](sqlite-writer-v1.md), [`writer-transactions-v1.md`](writer-transactions-v1.md),
[`sqlite-successor-catalog-v1.md`](sqlite-successor-catalog-v1.md) and the `StorageError` enum in
`server/include/subathon/server/sqlite_writer.hpp`, for STORAGE-047
([#1170](https://github.com/Kernol12/subathon-bot-ai/issues/1170)): the path-lease latch.
A correction governs the sentences it quotes; all other frozen text stays binding.
Only `sqlite-writer-v1.md` carries a pointer to this file; the other two corrected
contracts are above the 300-line guide and carry none (advisor 1170.3 Q-B).
Base main `d90e3b21`; line numbers refer to it. Quoted catalog text in corrections 9 and 10
keeps the source references of the #941 text the catalog reuses at `d0757603` (catalog l.3);
those are not `d90e3b21` lines. Owner decision MM = A2 (5 Dec 2026);
advisor 1170.1 items 1–6 and 1170.3.

**Restart only, stated openly.** HH allowed a new writer "after a restart or a validated recovery".
MM = A2 allows **only a process restart**. These corrections define no in-process recovery path,
validated or otherwise. #730 correction 11 is narrowed the same way in #730 PR3b.

## Correction 1 — the refusal value (1170.1 item 1)

`server/include/subathon/server/sqlite_writer.hpp` l.32–34, old:

>     result_limit,
>     invalid_work
> };

New:

>     result_limit,
>     invalid_work,
>     restart_required
> };

`restart_required` is appended last, so every existing value keeps its ordinal. No `switch` over
`StorageError` on main is exhaustive; each has a `default:` (`sqlite_writer.cpp:582`,
`sqlite_v23_rebuild.cpp:258`, `twitch_store_outcome.cpp:74`).

## Correction 2 — lease ownership and the latch (sqlite-writer-v1 l.26–29)

Old:

> An already open object returns `writer_already_open`. Exactly one writer object
> may own a canonical file path in this application process, including equivalent
> relative/absolute paths; a second returns `writer_already_open` until shutdown.
> This is process-local ownership, not a claim that other processes cannot open SQLite.

New:

> An already open object returns `writer_already_open`. Exactly one writer object
> may own a canonical file path in this application process, including equivalent
> relative/absolute paths and symbolic-link aliases; a second returns
> `writer_already_open` until the owner releases the lease by a normal close, a
> completed shutdown or destruction. Once the lease latches it is never released, and a
> second gets the **Latch** result below. A normal close is any close that ends without one of
> the latching outcomes below: the writer's internal close (`SqliteWriter::Impl::close()`,
> `sqlite_writer.cpp` l.1358), the stop-and-close after a committed
> error (`sqlite_writer.cpp` l.1452–1453, l.1463–1464), and a v23 `retire` after a known
> outcome (correction 8).
> **Latch.** A writer whose work ends in one of these outcomes never releases its path
> lease in this process, not by its shutdown, its destruction or any later call:
> (a) an uncertain work outcome, `outcome_unknown` / `uncertain_outcome`
> (writer-transactions-v1 l.179, l.186–187; correction 6);
> (b) an old batch whose known rollback cannot be established (l.105–108; correction 3);
> (c) a v23 rebuild that reports `outcome_unknown` / `uncertain_outcome` (correction 8).
> From then on an `open()` of that canonical path that reaches the lease check returns
> `restart_required`. A writer
> object that has started shutting down, which includes the object that fail-closed under
> (a) or (b), keeps returning `shutting_down` (l.126–127). The v23 rebuild's own writer
> object under (c) does not start shutting down, so its own later `open()` that reaches the
> lease check also returns `restart_required`. `wrong_thread` (l.13–14), `invalid_options`, the SQLite floor's
> `open_failed` (l.19–24) and an already open object's `writer_already_open` (l.26) keep
> their places before any lease check. A path that does not
> resolve to a canonical file, for example because its parent directory was removed, is
> `open_failed` (l.20) before the lease check, and the latch stays unchanged. Only a
> process restart clears the latch; there is no in-process recovery path. A different
> canonical file is unaffected. Hard links to one database file are different canonical
> files, so neither the lease nor the latch covers a second hard link.
> This is process-local ownership, not a claim that other processes cannot open SQLite.

The order of the unresolvable path is the shipped one: `canonical_file` returns an empty path
and `open()` returns `open_failed` before `take_writer_lease` (`sqlite_writer.cpp:1178–1180`).
The hard-link sentence states the existing limit of `canonicalFilePath`; today's lease has the
same gap, and nothing changes (advisor 1170.3 Q-D, Q-F).

Not covered: an unacknowledged or throwing BEGIN. It cannot occur on main (`sqlite_writer.cpp`
`work_control` l.1407–1425 acknowledges every BEGIN), so it sets no latch here. If it becomes
reachable, it needs its own numbered correction (1170.1 item 4).

## Correction 3 — old batch: failed rollback latches (sqlite-writer-v1 l.105–108)

Old (the sentence from "A failure to establish"):

> After known rollback, later admitted work can continue. A failure to establish a
> known rollback closes admission and the connection; recovery/indeterminate durable
> commit resolution is not supplied by this low-level helper and must remain an
> explicit STORAGE-002/application gate.

New:

> After known rollback, later admitted work can continue. A failure to establish a
> known rollback closes admission and the connection and latches the path lease
> (correction 2 (b)); recovery/indeterminate durable commit resolution is not supplied
> by this low-level helper and must remain an explicit STORAGE-002/application gate,
> reached only after a process restart.

The fault that reaches this path in tests is a test-only seam (1170.1 item 3).

## Correction 4 — shutdown and the latched lease (sqlite-writer-v1 l.120–122)

Old:

> Owner-thread `shutdown` immediately closes admission, drains every already-admitted
> batch in FIFO order, then closes/removes its database connection, releases the writer
> lease and invokes shutdown completion(s) once on the owner.

New:

> Owner-thread `shutdown` immediately closes admission, drains every already-admitted
> batch in FIFO order, then closes/removes its database connection, releases the writer
> lease unless it is latched (correction 2) and invokes shutdown completion(s) once on
> the owner.

## Correction 5 — a new writer after shutdown (sqlite-writer-v1 l.127–128)

Old:

> A new writer object can acquire the released
> path lease.

New:

> A new writer object can acquire the released
> path lease. A latched lease (correction 2) is never released, so an `open()` of its path
> that reaches the lease check returns `restart_required`.

## Correction 6 — the uncertain outcome latches (writer-transactions-v1 l.186–187)

Old:

> An uncertain outcome closes admission and the connection on its owner, revokes all
> session capabilities and prevents this writer object reopening automatically.

New:

> An uncertain outcome closes admission and the connection on its owner, revokes all
> session capabilities and prevents this writer object reopening automatically. It also
> latches the writer's canonical path lease for the rest of the process (sqlite-writer-v1
> correction 2). In that process a new writer object on the same canonical file, and so a
> new API Host whose store path is that file, is refused: the writer `open()` that reaches the
> lease check returns `restart_required`, and a Host `start()` that reaches its writer open
> fails `unavailable`; earlier `start()` results are unchanged. Only a process restart
> clears the latch. No in-process recovery exists, validated or not. This is narrower than
> HH's "after a restart or a validated recovery" (owner decision MM = A2, 5 Dec 2026).
> A different canonical file is unaffected.

Clarification (advisor 1170.3 Q-E): the Host's `unavailable` is `Failure::unavailable`, the value
of the existing rule that unavailable evidence refuses (api-host-lifecycle-v1 l.101–106). The
shipped Host already returns it for any refused writer open (`api_host.cpp:1533–1536`, through
`fail_start()`, whose default is `Failure::unavailable`, l.839). This names shipped behaviour and
adds none.

## Correction 7 — who decides a resume (writer-transactions-v1 l.192–195)

Old:

> Operation/reversal deduplication, a durable outcome-resolution record, recovery
> holds and deciding whether a new writer may resume belong to later application/
> storage contracts. Releasing the process-local path lease does not authorize the
> application to ignore an unresolved transaction.

New:

> Operation/reversal deduplication, a durable outcome-resolution record, recovery
> holds and how a restarted process resolves the outcome belong to later application/
> storage contracts. Within one process the latch (correction 6) is the whole resume
> rule: no new writer resumes on that file before a restart. A restart does not
> authorize the application to ignore an unresolved transaction.

## Correction 8 — the v23 rebuild's uncertain outcome latches (1170.1 item 2)

Old: none. No contract sentence specifies the writer after a v23 rebuild ends in `retire`
(`grep -rln -i "v23 rebuild\|v23_rebuild\|STORAGE-021" docs/contracts/` finds four contracts, and
none of them states it; `sqlite_writer.cpp:1490–1493` closes without `stopping_`). Added text:

> A v23 rebuild whose result reports `outcome_unknown` / `uncertain_outcome` latches its
> writer's path lease (correction 2 (c)) when the writer retires its connection. The
> rebuild is refused no differently from today; only the lease outlives the close. The
> writer object does not start shutting down: its own later `open()` that reaches the lease
> check returns `restart_required`, and its other calls keep today's results. A `retire` that follows
> any other outcome does not latch, for example a confirmed commit, a confirmed rollback
> whose restoration fails (`roll_back()`, `sqlite_v23_rebuild.cpp` l.379–385), a refusal
> before BEGIN whose restoration fails (`refuse()`, l.374–376), or an unclassified
> exception after a proved rollback (l.319–325).

The issue's Acceptance ("after an uncertain outcome in the process … refused") governs (1170.1 item 2).
Not setting `stopping_` keeps the retired owner's `enqueue` at `not_open`, as storage_021
`require_retired` asserts, and keeps the `twitch_store_outcome` mapping unchanged (advisor 1170.3 Q-A).

## Correction 9 — successor §8 row (sqlite-successor-catalog-v1 l.139; wording only)

Old:

> | Outcome unknown | The existing `make_unknown` → `fail_close_` stop-and-close (`:842–851`, `:1196–1199`) |

New:

> | Outcome unknown | The existing `make_unknown` → `fail_close_` stop-and-close (`:842–851`, `:1196–1199`); the path lease latches (sqlite-writer-v1 correction 2) |

E19 (l.196) is unchanged: the same object's later `open()` still gets `shutting_down`. E39 (l.216)
is unchanged: a committed outcome does not latch, and a new `SqliteWriter` opens at head 25.

## Correction 10 — successor catalog l.145 (wording)

Old (l.145, the first sentence after the label "**Lease gap [02.9].**"):

> `close()` releases the in-process writer lease (`:1127`, registry `:43–69`), and the reopen takes it again (`:958`).

New:

> `close()` releases the in-process writer lease unless the writer is latched (sqlite-writer-v1 correction 2), and the reopen takes it again (`:958`); a latched writer's close keeps it until process restart.

The rest of l.145 and the catalog file are unchanged (advisor 1170.4 item 2).

## Correction 11 — allocation failure inside Qt types; the latch recording (1170.21 items -1, -5)

Old: none. This correction supersedes, by reference only, the "throwing BEGIN" half of the
first two sentences of Correction 2's closing paragraph (l.85–86: "Not covered: an
unacknowledged or throwing BEGIN. It cannot occur on main …, so it sets no latch here."),
and it is the numbered correction that l.86–87 asks for ("If it becomes reachable, it needs
its own numbered correction"). Correction 2's text stays as written. Its "unacknowledged
BEGIN" half stays true: `work_control` drops an acknowledgement only for COMMIT and ROLLBACK
(`sqlite_writer.cpp` l.1497, l.1501). Added text:

> **Limit: exceptions inside Qt types in the writer.** A `std::bad_alloc` raised inside Qt
> types in the writer, for example while it runs a control statement, executes a statement
> or builds a result, is outside this contract. Its transaction outcome is unknown unless
> this correction establishes it below; otherwise no sentence, row or correction of this
> contract promises an outcome for it. An exception
> thrown by the work body itself is not covered by this limit and keeps its existing rows.
> For BEGIN, the reported result depends on the path. Transaction work whose BEGIN throws
> reports `outcome_unknown` / `uncertain_outcome`: it is retired through `fail_close_`, and
> the path lease latches (correction 2 (a)). A v23 rebuild whose BEGIN throws has applied
> nothing, because no statement runs after its BEGIN, so no change can commit. It reports
> `not_started` / `writer_unavailable`, the writer closes the connection, and the path does
> not latch (correction 8). Whether the physical BEGIN ran stays unknown in both cases. Only
> the transaction-work result depends on it, and that result promises nothing.
>
> **The latch recording cannot leave the path unmarked.** When a writer records a latching
> outcome (correction 2 (a)–(c)), it either marks the canonical path latched or ends the
> process. `latch_writer_lease` is `noexcept`, so a `std::system_error` from locking the latch
> mutex or a `std::bad_alloc` from the insert into the latch set calls `std::terminate`, and
> no catch in a caller can absorb it. If the process ends this way, the completions that
> admitted work and queued batches would otherwise receive are not delivered. This is a
> stated limit. For the insert it falls inside the limit above; a `std::system_error` from
> the mutex is a limit of the same kind, and no sentence, row or correction promises a
> completion for it. `restart_required` already demands a process restart, so ending the
> process adds no in-process recovery path.
> Allocation failure cannot be injected into `QSet`. Code review checks this obligation; no test
> covers it.

Shipped basis (head `fda922c4`):
- Transaction work: `begin()` calls `run_control(WorkControl::begin)` (`sqlite_writer.cpp`
  l.863). The catch in `run_control` (l.1080, catch l.1083) calls `make_unknown()` (l.1090),
  which calls `fail_close_()` (l.1096) inside a best-effort catch (l.1097). The `fail_close_`
  lambda (l.1514–1520) latches at l.1518.
- v23 rebuild: BEGIN at `sqlite_v23_rebuild.cpp` l.309 comes before `uncertain()` at l.314.
  A throw there reaches the job's catch (l.676) with the result still at its initial
  `not_started` / `writer_unavailable` (l.664). Only a result of `outcome_unknown` selects
  `retire_latched` (l.679–680). For `retire`, the writer closes the connection without a
  latch (`sqlite_writer.cpp` l.1579, `close()` at l.1426).
- Latch recording: `latch_writer_lease(...) noexcept` (`sqlite_writer.cpp` l.120): its
  `std::lock_guard` (l.123) locks the `std::mutex` `writer_lease_mutex` (l.50), then the
  insert (l.124). Its callers are l.1478 (old batch, correction 3), l.1518 (`fail_close_`,
  correction 6) and l.1581 (v23 `retire_latched`, correction 8). Without `noexcept`, a throw
  at l.1518 would be absorbed by the catch at l.1097 in `make_unknown`, leaving the path
  unlatched (V1170I-5).
