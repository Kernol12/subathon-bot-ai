# Bounded host authentication continuations v1 rebase: corrections, part 3

Continues [`host-auth-continuations-v1-rebase-corrections-2.md`](host-auth-continuations-v1-rebase-corrections-2.md)
(RC17–RC19). It amends [v1](host-auth-continuations-v1.md) (cited `C:<line>`), the
[rebase](host-auth-continuations-v1-rebase.md) (cited `R:<line>` at r3) and
`server/src/api_host_auth.hpp` (cited `H:<line>` at `a2639aaf837740ef87009a391eda86de9aa0dffe`).
Round 7 of the #600 (API-013) tier A review, the last owner-approved round: **owner item
F** (owner decision, 3 Dec 2026 06:19 CET, issue #600), on **advisor decision 600.14**.
It makes exactly one correction. Where a quoted sentence is corrected here, this text
governs; every other rule of the four files and of every import stays binding.
DOCUMENT ONLY.

## RC20. Compiled stage-kind list registered at dispatcher binding (owner item F)

**Why.** 600.14: R:14–16 and R:44 supersede C:196 only for "policy/generation,
installation/readiness"; R7 (R:277–282) concerns payload and result shapes. The host's
phase check of C:196 and C:223–224 therefore stays live, but the rebase interface gave the
host no list to check against. A **phase** below is a `StageKind` value (H:60–67); phase
transitions and stage order stay the consumer's (C:144–145, R:281–282).

**Old** (C:144–145): "Composition registers one compiled `AuthStageDispatcher` per allowed
purpose with bounded stage kinds, phase transitions and payload/result shapes."
**New:** "Composition registers one compiled `AuthStageDispatcher` per allowed purpose with
bounded stage kinds, phase transitions and payload/result shapes. The dispatcher declares
its stage kinds as a compiled list through `stage_kinds()`, which the host reads once, when
`AuthHost` binds that dispatcher (its constructor, from `AuthPorts`), and keeps for the
host's life. Later return values are never read. Only the six named `StageKind` values
(R:279–280) can be members; any other value in the list is ignored."

**Header (additive).** In `AuthStageDispatcher` (H:148–156):

```cpp
// RC20: the compiled stage kinds of this purpose, read once at binding.
virtual std::span<const StageKind> stage_kinds() const noexcept = 0;
```

**Old** (C:196): "The host checks request/phase/stage membership, kind/ordinal, …"
**New:** "The host checks request/phase/stage membership (the phase part under RC20),
kind/ordinal, …"; the rest of C:196–197, as R:44 leaves it, is unchanged.

**Membership refusal.** `try_stage` on `AuthRequestHandle` (H:217) and on `AuthCompletion`
(H:142) refuses **`unavailable`** when its `StageKind` is not in the list registered for
Q's purpose. A foreign kind is a missing registration for that kind (C:154–155 "Missing
registration refuses BEFORE reservation/copy/post"), and v1 answers a missing producer
`unavailable` (C:358 "Missing producer returns unavailable BEFORE a lookup"), as the tests
stage does for HC41's no-dispatcher case. No `AuthFailure` value is added (R600C-5). The
refusal:

- comes after the owner-thread check and before every other `try_stage` check, since it
  needs no request state;
- happens before execute and before reservation, copy or post: no stage record or ordinal,
  no stage copy bytes, no writer unit, no body, settle or completion, and no new job
  ownership, permit acquisition, lease or reply;
- reads no UTC clock, no elapsed source and no SQL, and calls no directory port;
- changes nothing else: Q's state, cause, credits and stored facts stay as they were, and a
  later `try_stage` of a registered kind is judged as if the refused call had not happened.

Because the list is fixed at binding and both `try_stage` paths check it, no stage record
of a foreign kind exists, so entry, facade calls and completion (C:223–224) need no
separate phase check. A host without the check fails HC41's foreign-phase row.

**Old** (C:631, HC41 oracle): "No registration refuses before job ownership/post. Host phase
rejects before execute."
**New:** "No registration refuses before job ownership/post. Host phase rejects before
execute: a `try_stage` of a kind outside the dispatcher's registered list refuses
`unavailable` under RC20." The rest of the HC41 row is unchanged.

## RC20 example rows (HC41 foreign phase)

The consumer of `sign_in` registers {`initial_read`, `accept_verified`}. Q is admitted and
live, its password work ended.

| Case | Input | Required |
| --- | --- | --- |
| Foreign kind, handle | One `q.try_stage(k, …)` for each k of `upgrade_read`, `upgrade_check_before`, `upgrade_check_after`, `save_upgrade`, and each value outside the six (6, 255) | `unavailable`. Auth inspection and host `accepted_units` equal their values before the call; no body, settle or directory call; Q live with no cause. |
| Foreign kind, completion | The same kinds, one per row, through `AuthCompletion::try_stage` inside the completion of a committed `initial_read` stage | `unavailable`; inspection inside the completion is unchanged across the call; after a bounded drain only the first stage's body and settle exist. |
| Registered control | `q.try_stage(initial_read, …)`, then `accept_verified` from that stage's completion | Both admitted; each runs one body whose `StageView::kind` is the posted kind. |

Mutant: a host that skips the membership check posts the foreign stage, so its body runs
and the row fails. Evidence level: simulated (R4).
