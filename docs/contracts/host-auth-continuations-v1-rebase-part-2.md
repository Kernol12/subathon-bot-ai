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
expires at body exit and cannot cross a worker wait (C:236–239 kept). Auth stages
still have no completion UTC. Only the separate lifecycle unit uses both host
bindings (`session_clock.hpp:80–85`) inside the host. Bind its actual body context
for execution. At eligible matching last-unit completion use `bind_completion` on
the host's private command handle for one independent publication UTC sample.
Suppress unless time is available, at least execution, authentication and start,
and strictly before committed expiry. The command handle stays private.
No execution facade is restored.
After drain, `lifecycle_elapsed` checks the live Q and current work and reads the
same host elapsed source with its thread, nonregression and cancellation checks,
without retaining password work or extending its reader.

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

**Same scope live versus release (route 1-A; #1129, advisor 1129.1 and 1129.2).** The
password is decoded on IO inside the live scope, after an IO reservation, and Q is admitted
on Qt with the carried Pin. An additive AUTH hook of SESSION-010 makes this possible. It
is installed cold on the one `Binding`, as a member of the binding, with no second
`ac::install`, and it runs inside `Binding::visit` only for a route whose trusted compiled
purpose is AUTH (R600C-7), after the existing registry, `bound` and guard checks. Its
order is fixed:

1. **Pin check.** The scope's pin must be non-null and equal to the binding's current pin.
   This catches a null, superseded or suspended pin, which covers stop. A request whose
   scope is no longer live (disconnect) has no visit. Either refusal comes before any
   reservation or decode.
2. **Pass 1** of the compiled route decoder runs over borrowed body slices. It checks the
   syntax and the decoded lengths and owns no plaintext (C:282–284, C:295). A malformed
   body or trailing bytes refuse here and reserve nothing.
3. **Host reservation port.** One short synchronized step under the host lock (C:284)
   reserves the permit, the request record, the first-stage record and the one guarded,
   locked job allocation of max(password length, 1) bytes (C:289, C:486). It refuses
   `stopping`, a password over `AuthLimits::password_bytes` (`resource_limit`, before any
   job exists), a busy permit (`busy`, C:285) and full records or a failed allocation
   (`resource_limit`), and then reserves nothing. With the two records it charges
   `AuthLimits::control_bytes` each to the host's control charge (C:78,
   `api_host_internal.hpp:110–111`), given back when the records are released; it adds no
   control-room check (advisor 1129.5). It touches only in-memory host admission resources
   and writes nothing authoritative or persistent off Qt.
4. **Pass 2** writes the decoded password straight into the job, with no intermediate
   string (C:296, C:486). It also yields the original username selection as bounded
   nonsecret metadata (C:485), whose grammar and bound belong to the decoder. A pass-2
   failure wipes the whole job and releases the reservation (C:483).
5. **Handle.** The hook records in the scope's handoff only an inert job handle. The handle
   holds the reserved job, or the port's refusal when step 3 refused. `release` is
   unchanged: retire, revoke, then the handoff and its handle leave only on a clean
   disposition. When no handoff leaves (unclean, cancelled, stopped), the handle wipes the
   job and releases the reservation (C:482, C:486).

On Qt, `try_begin_auth` runs the R5 step (§R5). It runs the full
`is_current(pin) && acquire() == pin` check before any stage, lookup or effect (C:290;
`account-ingress-v1.md:324–326`). On success it adopts the reserved job as Q's. On any
refusal it wipes and frees the job and releases the permit and the records before any
stage. A refusal recorded by the port is returned in the place of the shipped check it
replaces, so the shipped refusal order holds. The binding's pin does not mirror a policy
latch. So a latched but unsuspended policy gets the decode at IO, then the Qt refusal; the
job is wiped and freed and the permit released before any stage. A suspended pin at IO
gets no decode, no job and no permit.

The guarantees are unchanged. **No raw-request replay** (C:19): the bytes are read once,
inside the live visit, and nothing reads them after retire. **Release order**
(`session_ingress.cpp:250–261`): retire, revoke, then the handoff; the order is unchanged.
**Capture exclusivity** (`account-capture-abi-v1.md:17`, `:128`): the hook belongs to the
one installed binding. C:12's import of account-ingress v1 R2 is unchanged. The job is the
separately owned typed authentication-secret command that `account-ingress-v1.md:197–199`
requires, and C:470 places it at API-013's SESSION-010/011 adapter boundary. No reverse
dependency is added (C:499): the host passes the reservation port to the binding in
composition. The typed job transfer carries the password and, for guarded routes, one
code/token (C1266-2 below).

**Second secret (#1266, advisor 1266.1).** The same hook, installed by the same one cold
call, carries a second list of AUTH routes whose trusted compiled purpose is a guarded
purpose (GE G1–G2), with a guarded two-pass decoder port. On those routes pass 1 checks the
syntax and both decoded lengths (password, code/token) without owning plaintext; the
reservation (step 3) also reserves one guarded, locked code/token allocation of
max(length, 1) bytes, at most 256 (GE §5 "Job input"), and refuses a longer one before any
allocation; pass 2 writes both secrets straight into their allocations and yields the
original selection and, where the grammar has one, the username as bounded nonsecret
metadata. Every wipe and release of steps 4–5 and of §R5 covers both allocations. A job
carries its kind: a login job is no reservation for a guarded original and a guarded job
none for `try_begin_auth` (§R5 item 9). The admitted job lends the code/token to its worker
by the same borrow as the password, kept until the last borrower returns (GE S6–S7). The
three guarantees above hold unchanged: the body is still read once in the live visit,
`release` is unchanged, and no second capture install exists.

**Methods and bodies (advisor 1129.1 Q3).** POST with a raw body of at most 4096 bytes
(C:299–300) is allowed only on a route whose trusted compiled purpose is AUTH and (#1463) on
a protected-access route that the host composed as a protected POST route; on the latter no
AUTH hook runs, the binding applies the reference POST representation checks (RH l.82–99)
and the transport reads the body. Every other route keeps today's GET-only and empty-body
checks unchanged. POST or a body on any other route still refuses.

**Route decoder (advisor 1129.2).** The route decoder is a compiled two-pass port with
pass 1 and pass 2 as above (C:295–297). #1129 chooses no login wire format (C:279,
`local-login-authority-v1.md:114–115`). Production has the port and no concrete decoder.
Tests use a test-only grammar in the `testing` namespace, defined in a translation unit
linked only into test targets, as for the simulated producer below.

**S1: resolved by route 1-A; production stays unavailable (advisor 600.2, 1129.1).**
Shipped SESSION-010 could not carry the password, for four reasons:

- `release` retires the raw request before the handoff reaches Qt
  (`session_ingress.cpp:250–261`).
- `Handoff` had no secret field (`session_ingress.hpp:47–50`).
- The bytes cannot be re-read after release (C:12, C:19).
- C:289 forbids a decode before the reservation.

The hook above respects all four: it decodes before release, inside the live scope, after
the reservation, and it adds only the inert handle. Production `try_begin_auth` still
answers `unavailable` and reserves nothing until #1280 (below), because production has no
concrete decoder and no registration: stock composition registers no AUTH route and no
decoder.

**Interim (binding, until #1280 (login and M1's guarded route)).** Production `try_begin_auth` receives no reserved job
in any handoff. It answers `unavailable` and reserves and admits nothing: no association,
no permit, no request or stage record, no job allocation, no lease. T1a must contain a row
proving exactly this. With no producer registered, `try_begin_auth` returns `unavailable`,
the permit stays free, no job exists and `inspect()` shows no new association or lease.

The same holds for `try_begin_guarded`: with no guarded route installed it receives no
reserved job and answers `unavailable` with nothing reserved (GE G2, C1266-1).

**Simulated producer (R600C-3).** The simulated producer in the `testing` namespace stays
a test-only path into `try_begin_auth`. It is defined in a translation unit linked only into
test targets. Production targets contain no registration entry point and no symbol for it,
and their producer slot is always empty. The test review checks this on the built
production library by a symbol and link check. Every row that uses it is listed with
evidence level "simulated", never "integrated". #1129's case table converts every row
that depends on admission or on the job, and every other row whose oracle reads a fact
that the real path writes differently, to rows through the hook, the reservation port
and the test-only grammar. It adds `RealAdmissionEqualsSimulated`, a leaf-level
comparison of every `inspect()` field, the deadlines, the job bytes, the selection and
the pin, with one mutant per field and passwords of 0 bytes, 1 byte and exactly
`password_bytes` (advisor 1129.4 Q3). It names each row that stays simulated, with the
reason.

**Follow-up.** #1280 [API-013-REG] "Register the AUTH route, real producer and login body
decoder in stock composition" registers them. Its concrete login body decoder follows
#973's schema. It is blocked by #1129, #973 and #1127, and #1127's erasure rows (§R8 G5:
HC31, the HC33 raw part, HC35, HC37 and HC40) must pass first. Real enablement still needs
C:81's transport budget (SESSION-012, #606) and C:479's DEPLOYMENT-007/008 admission of the
selected AUTH route and body profile.
