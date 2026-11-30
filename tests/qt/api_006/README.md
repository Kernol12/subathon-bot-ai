# API-006 connector intake tests

Tier A tests for [#288](https://github.com/Kernol12/subathon-bot-ai/issues/288).
Frozen r3 and owner correction 175 A (`contract-correction-175-fix1.md`, SHA-256
`fac33e5f…cf4`) supply the expectations. The corrections below are numbered
revised baselines; none relaxes or moves a frozen expected value. C-1 changes setup
only; C-2 tightens a predicate to an exact seed-derived value.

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
- **C-3 (288.3 = a; 148 A / 175 A L267-269), setup only.** `ContributionReview::execute`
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
