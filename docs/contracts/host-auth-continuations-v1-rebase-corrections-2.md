# Bounded host authentication continuations v1 rebase: corrections, part 2

Continues [`host-auth-continuations-v1-rebase-corrections.md`](host-auth-continuations-v1-rebase-corrections.md)
(cited `K:` by correction number), whose file is at the 300-line limit. It amends that
file, the [rebase](host-auth-continuations-v1-rebase.md) (cited `R:<line>` at r3) and
[v1](host-auth-continuations-v1.md) (cited `C:<line>`). Round 6 of the #600 (API-013)
tier A contract review: Codex verification receipt `codex-verify-07be3d23-01a238b9.md`,
ruling 600.10 (Fable, under the owner's delegation), limited to the items below. Where a
quoted sentence is corrected here, this text governs; every other rule of the three files
and of every import stays binding. Source citations are files at base main
`03ec357594eed1e12090948f8711b389adf9dfc7`. DOCUMENT ONLY.

## RC17. Original installation facts are set exactly once (V600C-1)

Q's original `StoredInstallationFacts` are set **exactly once**, by whichever of these
two paths establishes them first in a committed stage:

- the first `read_bound_local_credential` that returns a value; or
- RC7 item 4's internal `read_installation` after a `missing` answer.

They are never replaced. Every later bound read, value-bearing or `missing`, compares
against them under R3, RC7, RC12 and RC16.

**Old** (R:130–132): "`AuthRequest` stores the complete `StoredInstallationFacts`
(reference, epoch, revision) from its first successful `read_bound_local_credential`,
plus its SESSION-010 Pin."
**New:** "`AuthRequest` stores the complete `StoredInstallationFacts` (reference, epoch,
revision) exactly once, from whichever path establishes them first (RC17), plus its
SESSION-010 Pin."

**Old** (K RC1 item 1): "the **storing read**: Q's first successful
`read_bound_local_credential`, which stores the original `StoredInstallationFacts`
(R:130–132)."
**New:** "the **storing read**: the value-bearing `read_bound_local_credential` that
establishes Q's original `StoredInstallationFacts` under RC17. A value-bearing read after
facts were already established by RC7 item 4 is not a storing read; it is item 2 if its
facts match, and a failed comparison otherwise."

**New example row.** Q's first bound read answers `missing`; its internal read stores E
(RC7 item 4) and the stage commits. An ordinary forwarded unit then commits E→F. Q's next
stage calls `read_bound_local_credential`, which returns a value read with installation
facts F. Required: F is compared with the stored E, the comparison fails, nothing of the
read is exposed, Q ends `unavailable`, the stored facts stay E, and no `finish_auth` of
either kind is accepted for the rest of Q.

## RC18. `read_bound_local_credential`: storage call and host-facing result (V600C-2)

**Old** (C:359): "forward actual `read_local_credential(installation,account)` unchanged.
Return complete local/account/install facts and snapshot; … Missing/invalid/unavailable/
resource distinctions stay real."
**New:** "Call actual `read_local_credential(installation,account)` unchanged: same
arguments, bounds and storage semantics (metadata-before-payload, the 256-byte account and
revision caps, the 127 verifier cap, full closure and source variant bounds). The
host-facing result follows R3, RC7, RC12 and RC16 (with RC17):

- the host comparison passes: a value is returned as the complete local/account/install
  facts and snapshot; a `missing` answer is returned as `missing`. These distinctions stay
  real;
- the comparison fails (any failed comparison under RC1, RC7, RC12 or RC16, including a
  storage answer of `invalid_data`, `unavailable` or `resource_limit`): the host-facing
  result is `unavailable` and nothing of the storage answer is exposed."

The rest of C:359 (bounds, "No attempt reference is invented by storage") is unchanged.

## RC19. Citation and description fixes (V600C-3, under 750.34)

Each fix is quoted old → new; the merged texts are not edited.

- **K RC5.** Old: "(`api_host.cpp:698–726`) calls the supplied completion directly, then
  `after_callback`". New: "(`api_host.cpp:698–727`) calls the supplied completion
  directly, then `after_callback`" (line 727 is `after_callback(r);`).
- **K RC14.** Old: "Every `try_copy` copy shares it (`api_host.cpp:1388–1390`)". New:
  "Every `try_copy` copy shares it (`api_host.cpp:1387–1390`)" (line 1387 is
  `p->response = impl_->response;`).
- **R:95.** Old: "(`writer-transactions-v1.md:83–84`)". New:
  "(`writer-transactions-v1.md:83–85`)", covering the end of the quoted sentence.
- **R:176–177, description only.** Old: "when a differing publish finds that budget full,
  the policy latches (`:274–276`) and all account ingress is unavailable until a new owner
  publishes." New: "when a differing publish finds that budget full, the policy latches
  (`:274–276`) and account ingress is unavailable until a later successful publish by the
  same `Policy` clears the latch (`:284–294`, `latched_ = false`)." No rule changes: the
  Pin-release rule and the sizing note stand.
