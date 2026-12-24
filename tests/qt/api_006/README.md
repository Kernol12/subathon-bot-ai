# API-006 connector intake tests

Tier A tests for [#288](https://github.com/Kernol12/subathon-bot-ai/issues/288).
Frozen r3 and owner correction 175 A (`contract-correction-175-fix1.md`, SHA-256
`fac33e5f…cf4`) supply the expectations. The corrections below are numbered, and
none relaxes a frozen expectation. C-1, C-3, C-6, C-7 and C-9 change setup only. C-2,
C-10 and C-11 are approved revised baselines for genuine defects: an exact seed-derived
ContributionId, the #780 import order basis, and Review's separate decision and
application eligibility. C-4 and C-5 change call shape only, C-8 corrects 175 A's
gap-upper source against shipped code, C-12 records how #780-delegated routes report an
uncertain COMMIT, and C-13 bounds the live disjoint-partition reading.

## Corrections

- **C-1 (937.OQ-1), correction to 175 A.** The frozen seeded head (`review-initial`,
  `cfg`, Active Main 80000 with grace 120000, debt 0, score 90, count 3) used the
  `test.fixture` envelope, which the shipped `OriginalApplicationService` cannot read.
  `Fixture` now retains the same values through the shipped `encode_reference_state`
  (`intake_fixture.hpp`, `service_head`). The codec needs an initial clock observation
  that the old envelope did not carry: no basis and no segments, the ACCT-004 award
  ports' lineage `acct009.clock-lineage` and policy revision `acct009.policy.r1`
  (#937), observation `api006.obs.seed` at UTC 1795300000000 ms, and checked head and
  configuration equal to the snapshot's. `priorReadersRetainOriginalAcrossV20` keeps
  STORAGE-026's own default head; it executes no award.
- **C-2 (937.6), revised baseline of a frozen predicate.**
  `legacyAdoptionKeepsUnprovedHistoryAtIntake` asserted a nonzero ContributionId for
  the post-cut item, which `docs/contracts/sqlite-contributions-v1.md:140-150`
  forbids. It now asserts the exact ID from the seed: `Fixture` creates no
  contribution, the legacy original is asserted as ContributionId 0, the adoption
  submissions admit no item, and the shipped allocator returns `last + 1` (here 1).
- **C-3 (288.3 = a; 148 A / 175 A L271-273), setup only.** `ContributionReview::execute`
  refuses `unavailable` below the shipped Review limits, but `Fixture` runs on the narrow
  `work_profile`. The five Review executions now reopen the same file with
  `review_profile` (768 statements, 65536 SQL-text bytes, 8585216 bound bytes, 768 result
  rows, 16105472 result bytes) just before building their Review service:
  `firstEligibleReceiptOwnsEvidence`, `recoveryModes(review)`, S7
  `revokedExecutionLeavesGapAndDoesNotAuthorizeReview` (preview stays on the narrow
  writer; execution uses a new service after the reopen),
  `independentReviewAndConfirmationBlockers` (back to `work_profile` before its later
  intake) and S10 `handoffRetainsPendingOriginalAndFencesOldSource`. All other work,
  including every S9 byte-edge and intake-budget row, stays on `work_profile`.
- **C-4 (288.6), call shape.** 175 A L28-36 gives first connect its own activation
  overload, with no zero-fence selector. The six zero-fence first-connect `submit` calls
  become `f.activate(...)`, and the two legacy adoption calls become `f.adopt(...)`, which
  uses the read-back pending fence (F4). The two S10 handoff calls keep the selected
  overload.
- **C-5 (288.7), call shape.** #811 configures at most one lane per exact scope, so
  `aggregateLaneCannotCreateIndividualSupport` puts the aggregate member on account B of
  the same installation and submits its totals there.
- **C-6 (288.8), setup only.** The preseeded constructor and the revoke, over-byte page,
  page-cap and quota rows seed catch-up O through `Fixture::seed_catch_up`. It stores real
  IOP1 intent with the shipped `stage_operation` and then sets the same ordinal, revision
  and slots as storage_026 `catchup()`. The protected byte-edge control keeps the storage
  seed.
- **C-7 (288.13), setup only: raw position, no encoder applies.** The preseeded constructor
  sets the seeded gap G's `upper_cut` (storage_026 seeds it NULL) to
  `page().request.upper.position`. Only that column changes, on exactly one row named by
  its full scope, epoch and `gap_ref`; storage_026 is untouched.
- **C-8 (288.12/288.13), contract correction to 175 A L182-184.** The upper against G is
  the owner's own `CutPurpose::gap_upper` observation, passed in `GapOpening.upper_cut` as
  the raw upper position. Shipped `stage_gap` stores it verbatim and does not retain
  `cut_request` (`sqlite_connector_intake_history.cpp:525-571`); #780 selects the
  catch-up's `gap_upper` cut and compares G's raw upper with the operation and every page
  (`connector_history_profile.cpp:190-192`, `:753`, `:804-812`). `GapEvidence` carries no
  upper. In `gap()` the fixture therefore registers the gap-upper cut at OpenGap (D1), and
  `f.history.upper = "14";` moves unchanged from `policy_tests.cpp:53` to `:50`.
- **C-9 (288.14), setup only: seeded catch-up policy encoded with the shipped #811
  encoder; an undecodable retained policy fails closed in the owner.** storage_026 seeds
  policy 1 as the literal `review-policy`, which does not decode as a #811 policy. The
  preseeded constructor sets only that row's `document` (installation and revision 1,
  exactly one row) to the Review-mode policy-1 document shipped #811 `register_first`
  writes on the reviewed api_031 fixture's store at `cfg-1`. storage_026 is untouched.
- **C-10 (288.16), revised baseline for a genuine defect.** The two import page requests
  (`firstConnectAndExplicitImport` and `legacyAdoptionKeepsUnprovedHistoryAtIntake`) named
  the order basis `ordered-key`. The #780 contract gives import as inclusive/exclusive
  date-membership/`position-order` (API-029 `contract-fix2.md:210`,
  `tests/qt/api_029/history_tests.cpp:360`); the rows predate it (2cc29c24). Only that
  literal changes in each row; no assertion changes.
- **C-11 (288.17), revised baseline for a genuine defect.** The preview assertion in
  `independentReviewAndConfirmationBlockers` expected `review_pending` among the `accept`
  preview's blockers. The preview returns "separate eligibility for the requested decision
  and its application" (`docs/contracts/contribution-review-writer-v1.md:25`), and shipped
  `ReviewPreviewFacts` splits them (`contribution_review.hpp:90-99`): `may_decide` is the
  decision side, which for `accept` requires a pending review
  (`contribution_review_domain.hpp:612-614`); `blockers` is computed after
  `review = accepted` (`:654-657`). Only that assertion and its message change, to
  `may_decide` and blockers `{payment_evidence_required, missing_rate}`.
- **C-12 (288.18), contract correction to 175 A L53-57 for #780-delegated routes.** On
  #780-delegated routes the writer completion is not exposed (shipped #780 maps
  outcome_unknown and post-COMMIT throws to `unavailable`, `connector_history_profile.cpp:106-116`);
  the owner treats such `unavailable` as uncertain per 175 A L55-57; completion exposure is
  follow-up #1001. Handoff and adoption carry their real completion through
  `HandoffOutcome::work`. No row changes.
- **C-13 (288.19), bounded reading of a proved disjoint partition (r3 L72-73).** Live
  disjoint support without verified activity is admitted only for an item from the declared
  overlap set's current registered primary source under its current authority policy, with
  non-empty proof bytes, and only from this fixture's profile (today the only producer).
  Non-empty bytes are not a proof under the contract; validation by the provider profile is
  follow-up #1002, and no production connector may emit a live `disjointness_proof` before
  it. No row changes.

## 175 A composition (288.5, F1-F9)

`Fixture` composes the shipped owners that the 175 A entry (`connector_intake.hpp`)
borrows. The owner is rebuilt for every call, so a reopen never keeps one bound to a
retired writer (F7). The product entry is `server/src/connector_intake_owner.cpp`.

- #811: account, session and permission-graph bootstrap copied from
  `tests/qt/api_031/fixture.hpp`, the real startup authority, Register then Activate with
  the baseline's mode approved per attempt under `cfg-1` (F3), and CheckpointFirst over
  the closed live prefix through 11 before OpenGap (F5).
- #780: a request-keyed cut and page transcript, a per-scope profile whose page evidence
  comes only from facts the test sets on each item, the gap observation producer and cut
  witness. `gap()` and the imports rebind their pages from the retained IOP1 (F1, F2).
  Seeded heads use the same registry (F8).
- Cut invocations and their cut facts (upper and per-scope proof) are keyed by the fixture
  from authorized readback and the approved successor before the owner runs (V288S2-1,
  V288S2-4). The checkpoint witness binds the test-authored item 11 and the fixture's
  captured arrival; its generation, provenance, disposition and attempt come from owning
  readback (V288S2-2, V288S2-5).
- Legacy adoption with the old-side and relation validators, whose envelope facts come
  from the test's own inputs (F4). The ACCT-009 award ports are lent to the owner.
- Setup step 3 (288.10): the award ports are armed for the three intake-path awards (F6),
  and S10 enrolls B through #815 with its own peer adapter and new-side validator (F4,
  180 B). B is enrolled at gen_B = g4 and A's `previous` is re-read afterwards
  (`docs/contracts/connector-later-enrollment-v1.md:42`). Enrollment readback supplies B's
  fence, the fixture's `successors` table supplies B's handoff generation g5, and B's
  envelope is fixture-owned and empty in S10. The peer answers only B and keeps its own
  record of the cuts it issued.

## #1002 disjointness rows

`disjointness_tests.cpp` holds rows D1–D11 with D9b of the PR #1080 contract. It builds
with the other API-006 suites and runs under the `api-006` label in the `qt` CI job.
`receipt_unit` (`server/src/connector_intake_live.cpp`) admits a live proof only on the
registered profile's `proved` verdict. The fixture's `OwnerInputs` validator proves only the
bytes its current revision declares; by default revision `r1` declares only
`proved-partition`, the only bytes the frozen live rows use. Changing
`disjointness_revision` is the revision seam (C1002-2): registry binding, selection,
fence and cut stay unchanged. `slot_overlap` is the D7 seam that replaces the overlap
the fixture derives for a history slot.

The #1079 rows are in the same file: `historyEvidenceDecidesAdmission`, one data row per case,
and `sharedReceiptCreditsOnce`. `canonical_witness` is their seam: the test declares, per intake
key, the canonical receipt identity that the profile proves; the default is none. U1, D1 and L0
of that task are D7, D8 and D5.

## #1348 TWITCH-005b rows

`twitch_intake_tests.cpp` holds one QtTest function per row of
[TWITCH_INTAKE_EXAMPLES.md](TWITCH_INTAKE_EXAMPLES.md), the contract table of
`server/include/subathon/server/twitch_intake_profile.hpp` (advisor decision 1348.1). It
builds with the other API-006 suites and runs under the `api-006` label in the `qt` CI job;
it also carries the `twitch-005b` label. V, A, P and M rows call the profile, validator and
mapping directly. O rows run the shipped owner through `Fixture`: `Registry::bind(scope,
profile)` is the 1348.1 test seam that binds an outside profile (here the Twitch one, or null)
to a scope, which a later generation bind then leaves unchanged; every other scope keeps the
fixture's own profile. The O rows use the fixture scope, profile `history-v1` and cursor
`cursor-contract`, which the fixture's authority and registry accept, and a non-monetary capture
because #335 reports no cash. Each refusal row first passes a positive control.

## #1078 StreamElements intake rows

`streamelements_intake_tests.cpp` holds one QtTest function per row of
[STREAMELEMENTS_INTAKE_EXAMPLES.md](STREAMELEMENTS_INTAKE_EXAMPLES.md), the contract table of
`server/include/subathon/server/streamelements_intake_profile.hpp` (advisor decisions 1078.1 to
1078.3). It builds with the other API-006 suites and runs under the `api-006` label in the `qt`
CI job; it also carries the `streamelements-intake` label. C, P and M rows call History, Live,
the profile and `to_item` directly; T comes from shipped #369 `ingest` on a synthetic frame. A,
L and the P3 owner part run the shipped owner through `Fixture`, binding the StreamElements
profile (and, for A1/A2, the Twitch profile on account `B`) through the 1348.1
`Registry::bind(scope, profile)` seam. Each refusal row first passes a positive control. Every
L row expects the fail-closed `held` (audit only, settled observed only, no contribution).
