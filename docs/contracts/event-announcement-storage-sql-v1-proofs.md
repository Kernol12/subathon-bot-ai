# #832 event announcement management storage, unbound SQL v1: proofs and evidence

This file holds §7 and §12 of [event-announcement-storage-sql-v1.md](event-announcement-storage-sql-v1.md) (C2), which
was split at fix round 1 (advisor 832.47) to keep each file under 300 lines. Section numbers, cite rules and the names
L1–L5, Q1, W1–W4 and R1–R3 are the main file's.

## §7 Proofs

| Proof (C1) | Enforced at write | Checked at read |
| --- | --- | --- |
| P1 complete journal read; "unused" is authoritative (S3 step 5; S10 item 4) | One primary key (installation, operation ID) on each of L1–L3 | Q1 counts all three by that key in one transaction; absent only when all are 0 |
| P2 L1, L2, L3 and the result are one unit (S6; S10 item 3) | Deferred keys L1→L2 and L1→L3; agreement keys L2→L1 and L3→L1; L1 result CHECK; `operations_no_replace`, `audit_no_replace` | Q1: n1 = n2 = n3 = 1, both flags, result bytes |
| P3 gap-free L2 order from L5 to L4 (l.239–245; S10 items 5, 7) | `UNIQUE(installation,position)`; `effects_order`, `state_advance`, `effects_no_replace`; L4 key to L2 | R1: n = d = P, bad = 0, lo = 1, hi = P |
| P4 each L2 bound to its L1, agreeing with its kind and intent (l.220–222, l.232–238) | L2 agreement key; L2 Hold CHECK | R1: mis = 0 |
| P5 each L1 has its L2 (l.225–226) | Deferred key L1→L2 | R1: orphan1 = 0 |
| P6 L4 agrees with the last L2 (l.226–228) | `state_advance`, `state_no_replace`; L4 key to L2 | R1: last, and the P = 0 rule |
| P7 per ID, no L2 or L3 without its L1 (S10 item 5) | Agreement keys L2→L1 and L3→L1 | Q1: n1 = 0 with n2 + n3 > 0 is Unavailable (E20d) |
| P8 L5 is a fresh start, not missing records (l.239–245) | `new_installation`; migration rows; L5 no-delete and no-replace; L1 and L4 keys to L5 | R1: c_init = c_state = 1 |
| P9 the chunked R2 equals the single exact committed read (l.214; S10 item 5) | L2 UPDATE, DELETE and REPLACE triggers; `effects_order` (an insert, REPLACE included, takes only L4 + 1 > P); producer fence (l.88–90) | R2 binds R1's P; R3 equals R1's p, `hold`, n and v |

The examples map as follows: E20 → mis, E20b → orphan1, E20c → last, E20d → P7, E20e and E20f → mis, E20g → n ≠ P.
R832C7-1's cases are not detected (§11).

**P9 in detail** (advisor 832.47 Q1, items 1–4):
1. Every chunk binds R1's P, and R2 reads only L2 rows at positions ≤ P (`e.position<=?`).
2. Those rows do not change after R1 commits. L2 refuses UPDATE, DELETE and a REPLACE by operation
   (`effects_no_update`, `effects_no_delete`, `effects_no_replace`). A REPLACE by position is an insert at that
   position, and `effects_order` admits an insert, REPLACE included, only at L4 + 1, which stays above P because L4
   only advances (item 3). While recovery is unauthenticated, the installation's producer is fenced (C1 l.88–90,
   l.216–219), so no announcement unit commits.
3. R3, in the last chunk's work, re-reads p, `hold` and the L2 count. p only advances, by one (`state_advance`,
   `state_no_replace`), so with an equal p L4 stayed at P and every insert after R1 took P + 1 (`effects_order`).
   The rows up to P stayed fixed (item 2), so an equal count means that no L2 was added. So equal p and an equal
   count mean that no unit was added after R1, and an equal `hold` re-checks L4. An equal v means that no other
   connection committed to the file in between: SQLite's `data_version` changes on another connection's commit, not
   on the writer's own. So every chunk read R1's committed image, and the union of the chunks' ordinals is what one
   R2 over all arrivals returns in R1's work. A difference, or a chunk work that does not commit, leaves recovery
   unauthenticated (§6).
4. Each work stays within every per-work limit (writer-transactions-v1 l.218–225). Measured at the worst case, with a
   4096-byte installation and a 4096-byte Hold (§12 evidence):

| Work | Statements (limit 64) | Text bytes per statement (65,536) | Bound value bytes (1,048,576) | Result rows (1,024) | Result value bytes (1,048,576) |
| --- | --- | --- | --- | --- | --- |
| R1 | 1 | 1,475 | 4,104 | 1 | 4,243 |
| A chunk, R3 included | 2 | 2,571 (R2 at 400 arrivals) | 1,008,216 | 401 | 7,363 |

The caps fix each cell. At most 400 arrivals give at most 401 rows and 2,571 text bytes. Σ(16 + |H|) ≤ 1,000,000,
plus P (8) and two installations (2 × 4,104), gives at most 1,008,216 bound bytes. Each R2 row is one integer, so the
results stay at most 400 × 8 plus R3's 4,163. R1 does not grow with the history. A maximal head (49,219 bytes)
charges 49,235, so a chunk always holds at least 20 arrivals and recovery always progresses. So no history length or
arrival count reaches any of these limits. The works run one after another, so recovery holds one writer item at a
time. R2 binds at most 802 parameters, under 999, SQLite's default limit before 3.32.0.

## §12 Dependency capabilities and evidence

| Capability | Status | Basis |
| --- | --- | --- |
| Foreign keys on; deferred keys checked at COMMIT | Contracted | sqlite-writer-v1 l.17–18, l.145 |
| SQLite ≥ 3.43.0, hence RETURNING (3.35) and CTE VALUES | Contracted floor; use observed | sqlite-writer-v1 l.21–24; `credential_storage.cpp:143`; `sqlite_account_sessions.cpp:1108` |
| Variable-length VALUES text (R2) | Observed | `sqlite_account_sessions.cpp:452` |
| Writer limits per work: 64 statements, 65,536 text bytes, 1 MiB bound and result values, 1024 rows | Contracted | writer-transactions-v1 l.218–225 |
| Trigger DDL (contains `;`) only on the compiled migration path | Observed | `sqlite_writer.cpp:115`, `:1091–1099`; `sqlite_clock_checkpoint.cpp:137–158` |
| Installation reference ≤ 4096 bytes | Observed default, configurable | `server/include/subathon/server/sqlite_account_sessions.hpp:34` |
| `pragma_data_version` in a SELECT changes on another connection's commit, not the writer's own | Observed only in the evidence check; a spurious change fails closed | Evidence; `WITH` and `SELECT` allowed (`sqlite_writer.cpp:114–131`) |
| A failed insert in an AFTER INSERT trigger aborts the statement with its row (§10 control) | Observed only in the evidence check | Evidence |
| `RAISE(ABORT)` and a deferred-key failure ending in a known rollback, not `outcome_unknown`, under the Qt driver | Unknown; observed only in the evidence check; both outcomes are handled (§4) | Evidence |
| Power-loss durability; detecting an older consistent image | Unknown | R832C7-1 |

**Evidence.** `sql_check.py` runs the main file's `sql` blocks with Python's `sqlite3` on SQLite 3.54.1 and compares
the chunked R2 with the single R2 of `e91b1418`. Its log is under `build/evidence/832/c2-fix1/` in the primary
checkout. It is not a product test and earns no test credit.
