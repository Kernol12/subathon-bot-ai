# Bounded host authentication continuations v1 rebase, part 2: clock, installation truth, SESSION-010

Part 2 of the [rebase](host-auth-continuations-v1-rebase.md) (§R2–§R4); part 3 is
[§R5–§R9](host-auth-continuations-v1-rebase-part-3.md). The rebase's opening paragraphs,
citation conventions (`C:`, `B:`, `R:` at r3, `H:`) and base commit apply here unchanged.

## R2. Clock

`AuthExecution::clock()` returns `HostClock::bind(ctx)` (`session_clock.hpp:80`) for the
running stage's `SqliteWorkContext`. The stage body runs inside the shipped wrapper, whose
`HostBindingAccess::enter_body` (`api_host.cpp:682`) opened the scope for this record and
unit: the SAME SESSION-009 binding ordinary units get (`session_clock.hpp:61–64` "bind
accepts ONLY the context currently entering this Host's actual prepared unit"). It
expires at body exit and cannot cross a worker wait (C:236–239 kept). `AuthCompletion` has no clock: `bind_completion` takes a
`CommandHandle`, which a stage does not have, and no completion rule in v1 needs UTC
(C:447–450 leaves publication UTC to lifecycle). A completion that needs UTC refuses.

## R3. Installation truth without a host generation

- **Single mutation (R600C-10, normative).** `AuthExecution` exposes no installation
  operation. `replace_password_upgrade`, reached only through
  `replace_bound_password_upgrade`, is the only mutation an auth stage can make. C:349's
  "alongside existing guarded installation operations" is removed.
- **Pre-COMMIT read dropped.** `replace_password_upgrade` compares the full expected
  facts against the facts it reads in the same transaction
  (`sqlite_account_sessions.cpp:1250` `!same(old->installation, expected.installation)`
  → `stale`) and its UPDATE carries the fence (`:1256`; `:784–792`
  `i.session_epoch_ref=f.installation_epoch AND i.revision_ref=f.installation_revision`).
  One writer and one transaction, plus the single-mutation rule, leave no statement that
  could change the facts between that UPDATE and COMMIT. The guarantee of C:380–382 (no
  auth mutation commits against changed installation facts) is kept. Read stages return
  facts read in their own transaction (`read_local_credential`, `:955–964`).
- **The host facade owns the comparison (R600C-2; RC17).** `AuthRequest` stores the
  complete `StoredInstallationFacts` (reference, epoch, revision) exactly once, plus its
  SESSION-010 Pin, by whichever of these two paths establishes them first in a committed
  stage: the first `read_bound_local_credential` that returns a value, or the internal
  `read_installation` after a `missing` answer (§R1 item 4). They are never replaced.
  Every later bound read, value-bearing or `missing`, compares against them under this
  section and §R1. On every later call
  `read_bound_local_credential` compares the freshly read installation facts with the
  stored ones and, on any difference (including revision only), returns `unavailable`
  without giving the consumer any read result; Q ends `unavailable`.
  `replace_bound_password_upgrade` refuses `unavailable` without calling storage unless
  `expected.installation` equals the stored facts. This is stricter than C:394's
  revision-only refresh, which needed the removed binding, so it becomes a refusal.
- **Bound read (V600C-2; RC18).** C:359 now reads: "Call actual
  `read_local_credential(installation,account)` unchanged: same arguments, bounds and
  storage semantics (metadata-before-payload, the 256-byte account and revision caps, the
  127 verifier cap, full closure and source variant bounds). The host-facing result
  follows §R3 and §R1: the host comparison passes: a value is returned as the complete
  local/account/install facts and snapshot; a `missing` answer is returned as `missing`.
  These distinctions stay real. The comparison fails (any failed comparison under §R1,
  including a storage answer of `invalid_data`, `unavailable` or `resource_limit`): the
  host-facing result is `unavailable` and nothing of the storage answer is exposed." The
  rest of C:359 (bounds, "No attempt reference is invented by storage") is unchanged.
- **Unknown outcome.** The wrapper sets `storage_active = false` (`api_host.cpp:705`) and
  the writer fail-closes; later stage entries refuse, keeping C:395 (no rebind, B:263).
- **Revised HC15.** Q's original facts are E. An ordinary forwarded unit commits E→F.
  Then, one case each:
  - (a) Q's next stage calls `replace_bound_password_upgrade` with `expected` from its E
    read. The host check passes (E equals stored); storage returns `stale`; no mutation.
    The facade records a failed comparison: Q ends `unavailable`; `finish_auth` refuses
    (RC1).
  - (b) Q's next stage calls `read_bound_local_credential`. It reads F, the host refuses
    `unavailable` before any mutation or reply; Q ends `unavailable`.
  - (c) The consumer supplies `expected.installation` = F. The host refuses `unavailable`
    without calling storage.
  Cases (b) and (c) are failed comparisons too. In every case no host generation advances
  and nothing clears clock or restore holds.
  The difference from v1 (the stage enters and reads before refusing) is recorded.
- **Facts set once, example (V600C-1; RC17).** Q's first bound read answers `missing`;
  its internal read stores E (§R1 item 4) and the stage commits. An ordinary forwarded
  unit then commits E→F. Q's next stage calls `read_bound_local_credential`, which
  returns a value read with installation facts F. Required: F is compared with the stored
  E, the comparison fails, nothing of the read is exposed, Q ends `unavailable`, the
  stored facts stay E, and no `finish_auth` of either kind is accepted for the rest of Q.

## R4. SESSION-010 mapping (G2)

**RequestIngressScope** means the SESSION-010 `Binding::Scope` of one live
(connection, sequence) (`session_ingress.hpp:87–92`) while it is live, and afterwards the
`Handoff` its release returns: `Provenance{pin, listener, connection, sequence, peer
address, peer port, fields, projection}` (`:32–38`). The generation is
`Snapshot.generation` (u64) with reference `"g" + decimal` (`session_policy.cpp:104`),
exactly C:259's form; exhaustion stops the policy (`:279–281`), as C:260 requires.

**Comparison.** `Policy::is_current(pin)` (`session_policy.cpp:303–305`) returns true
only if the pin's `owner` equals this policy's owner identity, active readiness is
confirmed with the bound producer, the policy is neither stopped nor latched, and
`pin == snapshot_`: the same live immutable snapshot object, which carries the facts,
generation and reference. C:261–262 "Same generation requires the SAME live
producer/immutable snapshot, not string equality across owners/restarts" is that test.
It does not check suspension, so admission (C:285 "A policy suspension … loses") uses
`is_current(pin) && acquire() == pin` (`:297–300`, `acquire` returns null while
suspended). Every later stage entry, port use, completion and `finish_auth` uses
`is_current(pin)`. Precedent: `session_host.cpp:78` `policy.is_current(handoff.provenance.pin)`.

**Pin release (R600C-8).** Q releases its Pin (`session_policy::release`) at its
terminal state (finish, cancellation, refusal or expiry) and at the first failed
`is_current`, whichever comes first. Effect on availability: a superseded snapshot that
Q still holds counts against `Budgets::retained_snapshots` (`session_policy.cpp:249–257`);
when a differing publish finds that budget full, the policy latches (`:274–276`) and
account ingress is unavailable until a later successful publish by the same `Policy`
clears the latch (`:284–294`, `latched_ = false`) (RC19). Q holds a superseded Pin at
most until its next check or its lease end (12000 ms), with at most 32 such requests;
composition must size `retained_snapshots` for that.

**Same scope live versus release.** Begin-before-release is not possible without
changing SESSION-010: the only live-scope code is `Binding::visit` inside the exclusive
capture callback (`account_capture.hpp` "an existing foreign hook is a conflict"), and
`is_current` is Qt-only (`session_policy.hpp:86–87`). Carrying the Pin through the
handoff works for the nonsecret admission facts: policy identity and peer provenance.
The purpose comes from the trusted compiled route table (§R5). API-013 adopts this.
C:12's import of account-ingress v1 R2 is unchanged.

**S1: open limitation (advisor 600.2, option (a)).** The password plaintext cannot
follow either option with SESSION-010 as shipped:

- `session_ingress.cpp:246–255`: `Binding::release` first calls
  `const auto disposition = bh::ingress::retire(request);`, then
  `scope->live = false; // revoke before any publication of the result` and
  `scope->pin.reset();`. The raw request is gone before the handoff reaches Qt.
- `session_ingress.hpp:47–50`: `struct Handoff { Outcome outcome; Provenance provenance; };`
  has no password-bearing field. Shipped SESSION-010 also has no AUTH route purpose
  (`session_transport.hpp:12`).
- C:12 imports account ingress v1 R2 "unchanged", and C:19 keeps its "no raw-request
  replay"; the bytes cannot be re-read after release.
- C:289: "Only successful reservation permits the one guarded job allocation/decode".
  The Qt reservation (§R5) therefore cannot precede a decode that has to run on IO before
  release.

**Interim (binding).** Production `try_begin_auth` has no password producer. It answers
`unavailable` and reserves and admits nothing: no association, no permit, no request or
stage record, no job allocation, no lease. T1a must contain a row proving exactly this:
with no producer registered, `try_begin_auth` returns `unavailable`, the permit stays free,
no job exists and `inspect()` shows no new association or lease.

**Simulated producer (R600C-3).** The simulated producer in the `testing` namespace is
the ONLY path to a successful `try_begin_auth`, for every admitted-path row, and it is
the only way the job is filled (E28, E30). It is defined in a translation unit linked
only into test targets. Production targets contain no registration entry point and no
symbol for it; their producer slot is always empty. The test review checks this on the
built production library by a symbol and link check. The PR body and the proof list
every row that uses it with evidence level "simulated", never "integrated". #1129 owns
converting those rows to real-producer rows.

**Follow-up.** #1129 [API-013-PWD] "Password producer for host auth continuation" (Planned,
tier A) decides between an additive SESSION-010 hook and the #1127 adapter; it blocks #585.
