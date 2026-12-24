# Agent workflow

GitHub Issues own task status, assignment and prerequisites. Pull requests own review
receipts. `progress/proofs` holds the proof records written until December 2026; no
new record is written. History before
the MIGRATE-004 cutover is kept as recorded and is not re-verified.

This file is the single source for the task sequence and the review rules. Other
documents link here instead of repeating them.

For assignments under "Codex side track (owner decision, 2026-12-14)" in
`docs/COORDINATION.md`, that section supplies the task branch, PR base, author and
reviewer providers, and side merge checks. This exception applies during "Until the
first running version" and under the standing workflow. For merges into
`side/codex-track`, its recorded local candidate checks satisfy the project's CI
evidence gate. GitHub-required checks, required reviews, resolved discussions and
branch protections still apply. A new suite's CI enrolment may be deferred to the
adoption PR, which must meet the ordinary CI and enrolment rules for `main`.

## Until the first running version

**Owner decision, 2026-12-13.** This section applies from its merge until the owner
says that the first running version runs. "Design tasks" below defines the
exception for design mock-ups. Where it disagrees with another part of
this file, with `AGENTS.md`, with [the coordination page](COORDINATION.md) or with
[the test strategy](TEST_STRATEGY.md) about the task sequence, reviews or fix
rounds, this section applies. Everything it does not name stays in force, among it
required CI, branch protection, review receipts as PR comments, "Agent rules" and
tier C in "Review tiers", "Temporary files", and that an author never approves
their own work.


- **One PR per task.** A task has one branch and one PR that holds its tests, its
  code and any contract change it needs. There is no separate tests stage, tests
  review, tests PR or contract PR. "Case tables", "End of a tests stage" and the
  line limit of a tests stage do not apply. The author writes one test per
  acceptance criterion and per row of the examples table. Unreviewed tests need
  not stay local: the draft PR may open once tests and code are committed, and the
  same PR adds a new suite to its CI job.
- **Two classes.** The coordinator states the class on the issue when the task is
  claimed and in the PR description, in place of tier A or B. In the PR template
  and the review template, enter the class where they ask for the tier and
  `implementation` where they ask for the stage.
  - **Careful:** work on time, score or money calculations, login and sessions,
    or the single database writer. The author commits the tests before the code
    and records in the PR one plain local run of that tests commit that fails for
    the intended reason; the first bullet of "Task sequence" says what does not
    count as red. One independent review covers tests and code together. If the
    review has blocking findings, follow "Two fix rounds" for verification. No
    closing review follows.
  - **Normal:** all other work that tier A or B covered. One independent review.
    For fix checks, follow "Two fix rounds".
  - When the class is unclear, the advisor decides and records the reason on the
    issue.
  - Who reviews is the same for both classes (owner decisions, 2026-12-18 and
    2026-12-23): a fresh session of the reviewer's provider, as "Roles" and
    "Reviews" in "Roles and providers — Claude default" in
    [the coordination page](COORDINATION.md) say.
- **What blocks.** A finding blocks the merge only if it shows one of these, and
  the reviewer marks it with the letter:
  - (a) behaviour that a user of the product would see as wrong;
  - (b) wrong time, score or money, or lost data;
  - (c) a security hole;
  - (d) a broken build or CI failure.
- **Follow-up issue.** Every other finding goes to a follow-up: a missing test
  combination, wording, a citation or line number, an evidence label. A task has
  at most one follow-up issue. The coordinator opens it before the merge, lists
  the finding IDs and links the review receipts. It gets the `after-mvp` label and
  never `mvp`. The follow-up issue of a careful task also gets the `hardening`
  label; the coordinator creates that label when it first needs it.
- **Two fix rounds.** A PR has at most two fix rounds. A re-check belongs to the
  round it checks. The approval steps of "Fix rounds", the "Sweep rule" and "Small
  rounds" in "Review tiers" do not apply. The initial reviewer checks the fixes, for
  both classes (owner decision, 2026-12-18), subject to
  the standing provider and refusal rules in
  [the coordination page](COORDINATION.md); "Codex side track" there keeps a
  separate verifier for Careful side work. The assigned reviewer checks each submitted fix
  round once. Keep that reviewer across rounds unless those rules authorize a
  replacement. If a blocker remains
  after two fix rounds, the advisor decides whether to allow one more round or
  put the blocker in the follow-up issue. Escalate that decision to the owner
  only for a money finding or security hole. Merge only when required checks and
  reviews pass and GitHub permits the protected merge. Follow the
  [short PR check and merge rules](COORDINATION.md#ci-and-merges) for both classes.
- **Test check.** The reviewer checks that every acceptance criterion has a test
  and that each of these tests fails without the code. Reviewers write no
  alternative or deliberately wrong implementations to search for untested cases,
  and ask for no combinations beyond the acceptance criteria and the examples
  table. A defect a reviewer sees in the code is still reported under "What
  blocks".
- **Daily demonstration.** The daily end-to-end demonstration is the main
  evidence that the parts work together. From the day a server program that is not the
  development skeleton exists on `main`, the coordinator runs one end-to-end
  demonstration a day on current `main` and reports the result to the advisor in
  the same turn. The advisor names the steps, extends them as parts are joined
  and puts each result in the owner's next digest.
- **Work already under way.** A review that is running finishes its current
  round, and its findings are sorted under "What blocks" and "Follow-up issue".
  Count earlier fix rounds on the PR that continues. If that PR has already used
  two or more rounds, apply the advisor's disposition rule to any remaining
  blocker. Keep completed test approvals and red records. Continue in the open
  PR, or open one implementation PR if the tests PR already merged. Use the
  follow-up rule for non-blocking findings. Obtain the owner's decision before
  transferring an obligation that belongs to owner-approved task scope.
- **Hardening pass.** Before the first real subathon, perform a hardening pass on
  the careful class, including careful work with no follow-up issue. Work through
  the open `hardening` issues under the standing workflow, the other sections of
  this file, without this section, even if it is still in force then. That the
  owner confirms every use of real providers, live credentials, real chat or
  payments is unchanged. The pass also completes every task whose issue says "Must
  be done before the first real subathon" (owner decision, 2026-12-23): among them
  currency conversion, the release of held tips, removal and repair of stored access,
  and backup and restore. A free place may take such a task earlier, as "Free places"
  in [AGENTS.md](../AGENTS.md) says; while this section is in force, it then applies
  to that task.
- **End.** This section ends on the owner's word. A documentation PR then removes
  it.

## Design tasks

**Owner decision, 2026-12-14.** A design task follows
[Design exploration (owner decision, 2026-12-14)](COORDINATION.md#design-exploration-owner-decision-2026-12-14).
Claim its GitHub issue before editing and use a dedicated branch from current
`main`. The design section supplies the assignment, publication and completion
steps in place of the task sequence, classes, tiers, tests, reviews, fix rounds,
pull requests and merges required for product work by this file, the work protocol
in `AGENTS.md` and the coordinator loop. "Temporary files" applies. The
documentation PR that establishes, changes or removes the design rules follows
"Agent rules". This section ends with the design exploration rule.

## Task sequence

For new behavior: contract/examples → authored tests → independent test review →
observed intended red → implementation → independent code review → relevant checks.

- Compile failures, missing dependencies and skipped tests are not red evidence.
- Before sending the first review packet for either stage, run each candidate suite
  once. In the tests stage, confirm setup and fixture reachability, including
  reaching the intended stub where applicable. Fix setup failures before review.
  In implementation, run the frozen tests against the candidate and fix any
  failures before review. Record the run in the handoff. These pre-review runs
  earn no test evidence.
- Test programs are admitted in CI ([ADR-0013](decisions/0013-ci-test-program-admission.md)):
  the `core` and `qt` jobs compare every program's library closure with its list in
  `tools/binary_closures/`. Required CI earns credit on the reviewed PR head,
  subject to [Continuous integration](#continuous-integration). The PR names
  the head commit and the tested merge commit and links the
  run. Intended red is one plain local run on the reviewed tests commit, recorded in
  the PR with its commit, command and failure summary.
- A suite that no CI job runs joins a CI job in its implementation PR
  ([ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md)). Adding a suite
  to its existing job, with its entry in `tools/binary_closures/`, is part of the
  task and needs no owner decision. Only a test that cannot run on a hosted runner
  at all has a recorded local run instead: one plain local run on the reviewed
  head. It is not a credited pass. The PR records the commit, the command, the
  result and the reason CI cannot run it, states the proof level as "implemented,
  local run only" and lists the missing CI run under its remaining gates. The code
  reviewer reads that record before approving. Required CI on the reviewed head
  remains the merge gate. See [Continuous integration](#continuous-integration)
  for tests that run only in full CI.
- A local test run needs no pin, seal, approval record or owner confirmation, and
  no merge hold is set for it. Seals and identity checks that a CI job performs
  itself, such as the `native` job's SDK gate, are unchanged.
- Expected values come from the specification, never from the implementation.
- Do not delete, skip or weaken reviewed assertions to make code pass. Correct a
  genuine test defect only with specification-based reasoning and a separate reviewer
  (ADR-0012 covers planned cleanup).
- A reviewed red baseline is not an implemented feature. Implementation is done when
  the reviewed tests pass, its review approves and the PR is merged.

One feature is one GitHub issue with two stages, tests and implementation. The
issue body is the brief and defines scope and acceptance. No task file is kept in
the repository: the `docs/tasks` folder was removed in December 2026 and a new task
gets no pointer file.

An imported issue may name a separate `…TEST-nnn` baseline task. Read that as
the tests stage of the same issue. A tier A task uses one PR per stage. A tier B
task uses one PR for both stages:

1. The tests are reviewed on the local commit; unreviewed test source stays local.
2. After that review approves, observe intended red locally, push the reviewed
   tests commit and open the draft PR. Post the tests review and the red record as
   its first comments.
3. Add the implementation commits to the same PR and post the code review there.
4. Keep the new tests behind the task's default-OFF build option until the
   implementation commits enrol them in their CI job, so that no required check
   runs them red. Only the final head merges, with all required checks passing
   under the [merge and local-run rule](COORDINATION.md#ci-and-merges).

The tests stage adds at most 800 lines of tests and fixtures unless the issue names
a larger number and the reason. Write one test per row of the examples table and
per named edge case. The test reviewer names every test that could be removed
without losing a specified behaviour.

**Case tables (owner decision, 2026-12-05, "table rule yes").** These rules apply
to a tests stage that starts after this rule merged. A stage that started earlier
continues under its recorded limits and review sequence.

- **When a table is needed.** A tests stage requires a case table if the
  behavior under test includes a specified format, including a text, file, byte
  or wire format, specifies which refusal takes precedence when more than one
  applies, or specifies an outcome or transition that depends on the current
  state and an event.
- **Table first.** The author writes the table before the tests, from the
  contract and never from the implementation. The table lists the
  contract-relevant values or ranges of each dimension, for example tag value,
  payload length and trailing bytes, or state and event, and covers every
  applicable combination. Cases are grouped into one row only where the contract
  treats them alike, and the row says why. Every row gives its expected result,
  its place in the contract and the test that covers it. A missing or conflicting
  requirement is not guessed: it goes the usual way, under "Readings of the
  specification", "Escalated to the owner" and "Contract corrections" in
  [the coordination page](COORDINATION.md).
- **Where the table is.** The first review packet includes the case table. A
  re-check packet includes the changed rows and any table the sweep rule
  requires. In tier B these packets stay local until the tests review approves
  and intended red is observed; the tables are posted with the tests review when
  the draft PR opens. Where a PR already exists, the tables are posted with the
  review receipt they belong to. Unreviewed test source stays local as before.
- **Review of the table.** The test reviewer checks the table against the contract
  for missing dimensions, missing rows and wrong grouping before reading the
  tests, and then checks that each row's test asserts the row's result, all under
  the normal blocker rules. A stage that requires a table and has none is sent
  back before review. The review order of the sweep rule still applies.
- **All kinds in the first review.** The brief of the first review of
  a tests stage asks for every kind of gap in one pass, and for the kind of each
  finding. The recorded review sequence and the
  blocker rules are unchanged, and a blocker found later is reported as usual.
- **Size from a draft.** For a stage that requires a case table, the author
  drafts the tests and fixtures from the table and counts the lines the stage
  adds. The coordinator uses that count to set the initial stage limit and
  records it in the task issue before the first review. The default ceiling
  stays 800 lines; if the stage needs more, the issue names the larger limit and
  the reason, as above. The review packet records the draft count and the initial
  stage limit.
- **One raise by the advisor.** The advisor may raise the stage limit once per
  tests stage, only when the round's changes consist of adding tests and every
  finding it addresses repeats an earlier kind under the sweep rule. A round that
  rewrites existing tests or addresses any new kind needs the owner's approval
  for the raise. The new total is at most 130% of the stage limit in force when
  the first review began, rounded down to whole lines. For a stage without a case
  table that limit is 800 lines, unless the issue already named a larger number
  and the reason. The stage limit counts here, whatever smaller cap a fix round
  has. If the new stage limit exceeds 800 lines, record the new total and the
  reason in the issue before the round proceeds. Only the
  owner may raise a limit the owner set, and only the owner approves a raise
  outside these conditions. The advisor records the stage, the initial and the
  new limit, the round and the earlier findings on the task issue and in the
  owner's next digest. The raise applies to that stage only. It approves no fix
  round: fix-round approvals, smaller round caps, the sweep rule, the blocker
  rules and every owner stop still apply.

**End of a tests stage (owner decision, 2026-12-05, "stage end rule yes").** This
rule applies to tests stages that require a case table under "Case tables". The
owner may authorize applying it to an earlier stage; all conditions below then
apply to that stage.

- **Coverage.** The coverage requirement of the tests stage is met when the case
  table is complete against the contract and every row has a test that
  demonstrates the row's expected result. The stage closes as before: after the
  tests review of the task's tier approves and intended red is observed on the
  reviewed baseline. Publication rules and owner stops are unchanged.
- **What blocks the tests stage.** A finding blocks the tests stage if it
  identifies a distinction the contract requires that is missing from the table,
  an incorrect expected result or grouping, or a test whose setup, inputs or
  assertions fail to demonstrate its row's expected result. The finding cites the
  requirement and names the distinction or the gap in the test. It is fixed in
  the tests stage under the fix-round rule. The separate blockers for setup,
  baseline integrity, weakened assertions and expected values taken from the
  implementation stay as they are. A missing or conflicting requirement is
  resolved through the existing contract decision rules.
- **Obligations.** If the row already demonstrates the required distinction, and
  the finding names a specific contract violation that the suite could still
  miss, the reviewer records an obligation instead of a blocker. The coordinator
  copies it into the task issue under its finding ID, with its kind, any
  sweep-miss record, the review receipt, the violation it describes and the place
  in the contract. Recording an obligation changes no file and is not a fix round.
- **Disputed classification.** A disputed classification is recorded with the
  contract citation, the affected row or test and the reviewer's reason. A
  disputed reading of the contract goes under "Readings of the specification" in
  [the coordination page](COORDINATION.md), and an unresolved question under the existing
  escalation rules. The dispute is resolved before the stage is approved. A
  classification decision grants no fix-round approval and does not replace the
  independent review.
- **Checked against the real code.** Implementation starts after the tests
  review and the intended-red record, as before. The implementation author checks
  each obligation on the actual candidate:
  - First the author checks whether the unmodified candidate already violates
    the contract in the way the obligation describes. If it does, the author
    runs the applicable reviewed test on that candidate: a failure at the
    assertion for the violation establishes that the test detects it. If no
    reviewed test detects it, a test is added as described below and its failure
    at that assertion is recorded before the code is fixed. The record names the
    defective and the fixed commit and the test result on each.
  - If the unmodified candidate is correct, the author makes the described
    behaviour occur in an uncommitted local copy of the candidate in the author's
    assigned worktree. The deliberate wrong change stays out of every commit and
    every PR. A reviewed test detects the behaviour only if it passes on the
    unmodified candidate and fails on the changed copy at the assertion for that
    behaviour.
  - A setup failure or a failure at an unrelated assertion supplies no evidence
    of detection.
  - If the design rules the behaviour out, the record cites the specific code
    invariant and explains why it holds.
  - An inconclusive check leaves the obligation open.

  These runs are local diagnostic runs. They earn no intended-red credit and no
  passing credit. The coordination page's limits on assignments, refusals and local test
  runs apply to them.
- **A test that has to be added.** If no reviewed test detects the behaviour, the
  author writes a test for it with its expected result from the contract, never
  from the implementation, as a test-only commit in new test source. The exact
  local commit is reviewed under the task's recorded tier and provider rules
  before the behaviour it covers is changed: tier A uses the initial review, the
  independent verification and a fresh closing review; tier B uses one
  independent reviewer, who also re-checks fixes. The source stays local until it
  is approved. Each local review receipt is kept with its exact commit, verdict
  and findings. Once the approved test-only commit is on the implementation PR,
  which in tier B is the task's one PR, publish each review receipt for that
  exact commit under the standing rules, one comment per review. Keep receipts
  for commits outside the PR in the local packet and reference them on the PR by
  reviewed commit and packet digest. If the unmodified candidate is wrong, the record
  shows the reviewed test failing there for the intended reason before the code
  is fixed. If the candidate is correct, the record shows the reviewed test
  passing there and failing for the intended reason on the deliberately wrong
  copy. Frozen paths stay intact: if a frozen or proof-bound path would have to
  change, its existing owner, baseline-review and proof-binding rules apply
  first. Obligation tests stay focused, and each test-only review receipt names
  each test that could be removed without losing a specified behaviour.
- **Record and close.** The implementation handoff carries each obligation ID and
  its review receipt from the task issue, and the first implementation review
  packet includes each disposition or open finding. For each ID, record the test, command and
  assertion. If the candidate already violated the contract, record the
  defective and fixed commits and the result on each. If the candidate was
  correct, record its commit and the results on the clean candidate and the
  deliberate local variant. If a code invariant rules out the violation, record
  the code reference and reasoning. Link the approved test-only commit where
  there is one. Each obligation's final
  disposition and evidence are kept in the implementation PR's review record. The
  test-only review receipts remain linked receipts. The implementation reviewer checks that
  required CI on the final head selects the added tests, that the
  [credit rule](#continuous-integration) covers tests left out, or that the existing
  ADR-0014 local-only exception is recorded for a test that cannot run on a
  hosted runner. An entry closes when the
  independent implementation reviewer accepts the evidence; in tier A the closing
  reviewer confirms it on the final reviewed candidate. Before code approval the
  frozen baseline and the added tests run on the clean candidate, and a
  disposition affected by a later change is checked again. An open entry blocks
  approval and merge. A proposal to drop an obligation or to transfer it to another task
  changes owner-approved scope and goes to the owner.
- **Sweep and rounds.** A carried obligation keeps its original finding ID, its
  kind and any sweep-miss record. The sweep rule and the class audit apply in the
  stage that makes the fix. When an obligation is addressed in an existing
  implementation fix round, the test-only review, the code fix and their
  re-checks belong to that same round, and the approval and small-round rules
  apply to the full round. A separate test-only commit or review packet does not
  restart its count. The coordination page's revision rule applies to a genuinely new
  review. New defects found after a fix round follow "Fix rounds" below.

## Roles

The coordinator selects dependency-ready tasks inside the owner scope, assigns paths,
sets the review tier, integrates shared files and merges. It reviews the specification
references of the issue brief when it dispatches the task and again when it closes it.
Authors produce bounded work
and factual evidence. Reviewers stay read-only and assess requirements, oracles,
implementation and gaps.

- The coordinator decides routine run mechanics itself: paths, environment, ref
  refreshes, rebuilds and merge-conflict resolutions. A choice is routine when it
  changes no test's isolation, needs no sandbox exception and weakens no check or
  assertion. Isolation changes go to the advisor and sandbox exceptions to the
  owner.
- **Merge conflicts (owner decision of 6 December 2026).** The coordinator
  resolves merge conflicts. A conflict in a CI file or a frozen test goes to the
  owner. Under the owner's 6 December decision "AG: A", the coordinator resolves a
  CI conflict only when it consists solely of two tasks each adding one line to
  the same list. Keep both added lines verbatim, carry through all
  non-conflicting changes from both sides, and make no other edit. Show the
  combined diff to the reviewer. Send every other CI conflict to the owner.
- An author never approves their own work. A reviewer who writes a fix cannot approve
  that fix.
- The table in "Roles" in "Roles and providers — Claude default" in
  [the coordination page](COORDINATION.md) names the provider that writes, the
  provider that reviews and the provider that helps (owner decision,
  2026-12-23). After a refusal by OpenAI's content filter, or when a Codex
  reviewer itself declines a review, one fresh Claude
  session takes the refused Codex session's brief. While the weekly limit of
  Codex is used up, "Codex weekly limit" there says who reviews and who helps.
  The details are in the items "Roles", "Reviews", "Codex weekly limit",
  "Claude session after a filter-refused Codex session" and
  "Authors, reviewers and helpers" there, with the design exception under
  "Design exploration (owner decision, 2026-12-14)". The table also names the
  model and the effort; the coordinator records the actual provider and model
  in the review comment.
- Use a fresh implementation session per task and separate worktrees for concurrent
  writers. Never assume an old assignment is a live session.
- If no authorized model is available for a required review, leave the gate pending
  and continue other authorized work. Do not waive the review, switch providers or
  buy usage without the owner.

## Review tiers

While "Until the first running version" above is in force, it replaces tiers A and
B, the fix-round approvals, the sweep rule and small rounds of this section.

The coordinator states the tier on the task's issue when the task is claimed, and in
the PR description when the PR opens.

| Tier | Applies to | Review |
| --- | --- | --- |
| A — full cycle | Accounting (including exact accounting, rounding and reversal), authentication, sessions, credentials, permissions, migrations (including SQL migrations), the single writer, concurrency (including thread ownership, host lifecycle and shutdown), and contracts that define any of these. | Initial review → the author's fixes with a separate verification → fresh closing review, each by its own session of the reviewer's provider |
| B — single review | All other code, tests, contracts, build and CI changes. | One independent review; the same reviewer re-checks the fixes |
| C — checks only | Documentation, briefs, checkpoint and comments that change no requirement, test, build, evidence claim or instruction for agents | Required CI |

- When the tier is unclear, use the higher one. Any reviewer may escalate a change.
- **Agent rules.** Any change to instructions for agents, wherever recorded,
  requires the owner's decision on the content, one independent Codex review and
  required CI.
- Each stage (tests, implementation) gets its own review at the task's tier. Complete
  the tests review before observing intended red. The pre-review run above does
  not replace that review.
- **Fix rounds.** The author may make the first two fix rounds of a review
  without a round approval. Rounds three to five need the
  [advisor's](COORDINATION.md#advisor) approval. From the sixth round on, the advisor may
  approve a small round as defined below, up to and including the tenth; every
  other round from the sixth on, and every round after the tenth, needs the
  owner. A re-check of a fix belongs to the same review and keeps its round
  count: sending a fix commit for re-check starts no new count. New defects
  found after a fix round on the same revision use the next round. The first two
  rounds need no round approval, rounds three to five need the advisor, and a
  round addressing any such new defect from round six onward needs the owner.
- **Sweep rule.** A finding repeats a kind when the same specific rule is broken
  in the same way as in an earlier finding of the same task; a shared symptom is
  not enough. For such a finding the author does not fix only the reported
  place. The author links the earlier finding and puts a table in the PR with one
  row for every place where that kind can occur, including affected paths
  outside the edited lines. Each row names the place, the fix or why the place
  was already correct, and the test or code that shows it. The author fixes all
  of them in the same round, and the re-check packet links the table. When a
  tier B tests stage has no PR yet, the sweep table is included in the local
  re-check packet instead and posted with the tests review when the draft PR
  opens. The
  reviewer checks the match with the earlier finding and the table for missing
  rows before anything else. A later finding of that kind in a place the table
  missed is recorded as a sweep miss in the review receipt and is judged under
  the normal blocker rules: a blocking miss stays open, and a further fix follows
  the fix-round rule above.
- **Small rounds.** For rounds six to ten the advisor may approve a round
  without the owner only when all of these hold:
  - every finding the round addresses repeats a kind already found in the task;
  - the patch changes only tests, or only the order of the same checks; a
    reorder keeps each check itself intact and keeps the side effects the
    contract requires of it;
  - the patch changes no stored data, wire format, money, score or time;
  - no test loses coverage or becomes easier to pass wrongly, also not through
    a changed fixture or test selection;
  - the defect writes or credits nothing wrong, and the test evidence meets the
    normal credit rules;
  - the sweep rule is applied to every repeated kind on the proposed revision.

  Every other escalation rule and every review gate still applies. The advisor
  records each such approval in the owner's next digest.
- A material change after approval needs a re-review of the changed part. In tier A
  that means the verification plus a new closing review, not a new initial review.
- In tier A, if the initial review finds no blockers, still obtain the
  verification before closing. Do not invent changes to exercise the cycle.

## Review handoffs and receipts

Give the reviewer one packet per stage: task and brief, exact commit, owned paths,
the contract sections and acceptance criteria that apply, checks actually run and open
findings. Link the relevant sections instead of sending the whole contract closure.
For a re-check, send the changed commit, the findings and their resolutions, and
any changed case-table rows. Link the required sweep table when a PR exists. For a
tier B tests re-check before the PR opens, include the sweep table in the local
packet.

For each SQLite catalog step, list every existing reader and its version and
migration marker checks in the first catalog review packet. Include one upgrade
control per reader that exercises its normal entry point after advancing from the
protected catalog to the proposed version.

Each review is one PR comment using [the review template](templates/REVIEW.md): tier,
stage, reviewed commit, provider/model/session, verdict and findings with stable IDs,
blockers marked. Lead with the verdict. Never delete a rejected review. Keep every
pre-PR review and re-check in the same form with its local packet. When the draft
opens, post one comment per receipt whose exact reviewed commit is in the PR. Keep
other receipts in the local packet and reference them on the PR by reviewed commit
and packet digest.

The reviewer verifies the commit and worktree before reviewing and may read
surrounding code beyond the diff.

## Proof records (stopped)

The PR comments are the review record. No new proof record is written, in any tier
(owner decision of 6 December 2026). A fact that a rule placed in a tier A proof is
recorded in the pull request instead: the authors of a stage, a replacement review
with its re-checks, and the link to an owner decision.

The records under `progress/proofs`, `progress/proof-policy.json` and their tools stay
as history. `python3 tools/proofs.py validate` still checks them.

## Contracts

By default the contract for a task is its public header or schema plus a table of
examples in the issue or PR. Put edge-case detail in tests, where it is executed,
rather than in prose. The specification stays the single statement of what to build.

- Write a file under `docs/contracts` only for a boundary that no single header
  covers: the wire protocol, the database schema, the scene format. Keep it under
  300 lines; split it or move detail into tests if it grows.
- Existing contracts stay as they are. Trim one when a task next revises it, and
  prefer the header and tests over the prose once the code exists.
- Inside one module, write no new prose contract. The public header or schema is
  the contract, together with the case table where "Case tables" calls for one.
- Write no new `-corrections` file. A correction goes into the contract it corrects.
  A task that next revises a contract with corrections files folds them into that
  contract and removes them.
- Record each dependency capability a task relies on and whether it is contracted,
  observed or unknown. Unknown provider behavior is never a supported capability.
- A prerequisite found during a task becomes its own issue only when it can merge on
  its own and either blocks more than one task or is larger than about one day of
  work. Otherwise it is a separate commit in the same PR. Do not silently shrink scope.
- Before the first task of an epic starts, a design note of at most one page settles
  the schema steps and their order, the public interfaces and the shared files. Post
  it as a comment on the epic's issue and obtain one tier B review.

## Branches, pull requests and merging

1. Start a branch from current `main` and claim the issue on GitHub. A task has one
   branch, or one per stage when its stages have separate pull requests.
2. Open a focused PR with [the template](../.github/pull_request_template.md); keep it
   a draft while work or review remains. A draft still runs CI, so keep unreviewed
   test source local until its review passes and observe intended red locally.
3. Merge only when latest-head required CI passes, the tier's reviews approve,
   discussions are resolved and GitHub permits the protected merge. Recheck after new
   commits. Never bypass branch protection or hide a failure.
4. After merging, read back the merge commit. When the merge finishes the task's
   last stage, complete final cleanup under "Temporary files", then close the
   issue with the PR link. An earlier-stage merge leaves the issue open. Do not open a follow-up PR only to record the merge.

Keep commits focused and do not overwrite another writer's work. Park a blocked
branch until its prerequisites merge, then integrate `main` once before resuming.
Before resuming any work, check the actual checkout, PR head and state, required
checks and the latest owner instruction.

## Temporary files

Cleanup is part of finishing (owner decision of 6 December 2026). A task is done,
and its slot is free, only when every folder made for it is gone or is listed on its
issue with the reason it stays. No amount of free space starts, delays or replaces a
cleanup.

- **Where files go.** Every session works in the worktree assigned to it, never in
  the coordinator's own worktree, another session's worktree or the primary
  checkout. Its build output and scratch files go under `build/TASK-ID/<session>/`
  in that worktree, with `TMPDIR` set there. Nothing goes in `/tmp`. Put helper
  copies and scratch files inside the registered session worktree. The one
  exception to these three sentences is the temporary folder of the test
  command that "Console socket tests of the host" below names. The
  coordinator names the worktree and that folder in every assignment and review
  packet.
- **The cache folder.** The checkpoint names one cache folder for the compiler
  cache and for downloaded libraries and tools. It is the only place that is never
  cleaned per task. Sessions put nothing else there.
- **The folder list.** The coordinator keeps one comment on the task's issue, the
  folder list. Register each folder's exact path, session and purpose when it is
  created. When a folder goes or must stay, the coordinator writes that on its
  line, with the reason for staying.
- **When a folder goes.** In the turn a session finishes, remove its eligible
  worktree or clean its eligible build output. A review finishes when it owes no
  re-check and its receipt has been posted or, for a pre-PR review, saved and
  verified in the local packet. When the draft opens, publish or reference the
  receipt as required under "Review handoffs and receipts". An author finishes when its stage merge is
  read back. Keep and explain any folder that cannot be removed by an approved
  command. Run final cleanup before closing the issue as Done or freeing its
  slot. When a helper finishes its assignment or a session ends without a merge,
  apply the same cleanup checks that turn. Before any cleanup, verify that the
  exact target still belongs to the recorded task and session. Keep and report a
  reused or unverifiable target.
- **Idle tasks keep no build output** (owner decision of 7 December 2026). When a
  task moves to Blocked or Parked, or otherwise has no running session and no
  stage that starts in the same turn, clean the build output of every folder on
  its folder list in that turn. Check live session state and actual stage starts
  in the coordinator's current turn. An issue assignment, a pending gate or a
  retained slot alone does not count as either. The worktrees stay, with their
  source, local commits and uncommitted edits. An expected rebuild is no reason
  to keep build output. Record each clean on the folder list.
- **A round's build output goes with the round** (owner decision of 7 December
  2026). When a fix round or a review finishes, clean its build output in that
  turn, even while the task keeps running. If the idle rule applies, clean every
  eligible build tree. Otherwise, keep only the finished round's or review's
  build tree for the exact commit under review or waiting for CI, if there is
  one. Apply "Save first" and "How" to both rules.
- **Save first.** `git worktree remove` deletes ignored files without a warning.
  Save and verify required records before any cleanup command. For each
  save, use a fresh private directory under
  `build/evidence/TASK-ID/<worktree directory name>/` in the primary checkout,
  which is ignored and never committed. Later handoffs and reviews locate the
  saved records through that directory's manifest. Keep every record
  required by the workflow, checkpoint, coordination page or an open escalation. When
  a handoff, receipt or review names a directory, preserve its records with their
  relative paths. Save a manifest of original paths, SHA-256 hashes and
  executable bits, then verify that the saved regular files match it exactly.
  Record the evidence directory on the issue's folder list. Evidence is what a
  later reviewer or the owner needs to check a recorded claim and cannot get
  again from Git and the recorded commands (owner decision of 11 December
  2026). Treat an uncertain file as a record, unless a form below says that its
  kind is not copied. The forms are:
  - *Records:* logs, test results, red-run records, review packets, receipts,
    notes, checksums and manifests, scripts written for a review, raw evidence,
    a `Testing/` directory, `CMakeCache.txt`, and any file that a handoff,
    receipt, review or open escalation names. Copy them with their relative
    paths.
  - *Compiled programs and libraries,* builds of deliberately broken variants
    included, wherever they lie: not copied. Record the base commit, the patch
    (each variant as its own diff), the build command and the SHA-256 hash of
    the binary.
  - *Copies of source trees* (exports, base trees, variant trees): not copied.
    Record the commit or tree each copy came from and save a patch of every
    difference against it. If no base can be found, save the copy as one
    compressed archive with its SHA-256 hash, not as loose files.
  - *Symbolic links:* one line each, with path and target.
  - *Edits that are not committed:* Apply the other saving forms to staged,
    unstaged and untracked paths first. Save the remaining staged and unstaged
    edits and untracked files as a patch that includes binary changes. Record the base commit and
    verify that restoring the patch there reproduces the saved changes. If Git
    refuses ordinary worktree removal, keep the worktree and record why, unless
    "Leftovers of finished reviews" applies.
  - *Commits that exist only locally:* Save local-only commits in a
    self-contained bundle. Verify the bundle and check that its advertised ref
    names the exact saved tip.
  - *Downloaded archives and tools,* downloaded libraries included: not copied.
    Record one line per item with its origin, version and SHA-256 hash.
  - *Build output* that the recorded command makes again from committed inputs
    is not saved.

  Apply the forms to the individual records inside a source-tree copy before
  saving the tree as a patch or archive, and keep its required logs, scripts
  and other records with their relative paths. For a program or library that a
  handoff, receipt, review or open escalation names, save the build record
  above and any recorded output needed to check the claim. If the saved
  records cannot support the claim, keep the original folder and report why.
  If a patch was saved for a source-tree copy, verify before removal that its
  recorded base will remain available and that the patch restores every
  difference required by the saving forms above. If an archive was saved,
  verify its SHA-256 hash and check its contents against the manifest before
  removal.

  If a single save would write more than 1 GB of evidence, including any
  generated patch, bundle or archive, stop before saving. The folder stays,
  the coordinator names it and its size in the next cleanup report or digest,
  and the owner decides. If there is nothing to save, the folder list says
  "nothing to save". If anything cannot be saved or a check fails, the folder
  stays and the folder list says why.
- **Evidence of closed tasks** (owner decision of 11 December 2026). Two days
  (48 hours) after a task's issue was closed, the coordinator may remove that
  task's evidence folder, `build/evidence/<issue number>/` in the primary
  checkout, as a whole. At final task cleanup, the folder list records why the
  evidence folder stays. Immediately before the removal, the coordinator
  verifies on GitHub that the issue is still closed and that at least 48 hours
  have passed since its most recent closing. Apply "When a folder goes" and
  "What stays". The folder stays, and the folder list says why, when any of
  these holds:
  - an open task, an open or parked pull request, a pending stage, an open
    escalation or an active hold names or needs the folder or any of its
    contents. Check their comments and linked handoffs and receipts, and the
    holds recorded on the closed issue itself, in the checkpoint, on the
    coordination page and by the advisor;
  - its task is security-blocked or handled on the advisor's Claude track;
  - a tracked file at the current tip of `main` on GitHub cites the folder or a
    path in it;
  - it holds write-protected content;
  - any of these checks cannot be completed.

  Before the removal, verify that the target is the real directory
  `build/evidence/<issue number>/` inside the primary checkout, with no
  symbolic link anywhere in that path. Once every condition here passes, remove
  the folder without making a new save of the evidence already stored in it.
  Remove it with `rm -r -- <exact path of the folder>`, run from the primary
  checkout, one folder per command, with no glob, no force option and no
  permission change. This section allows `rm` only here and in "Console socket
  tests of the host", each under its own conditions.
  Record the removal and the freed size on the issue's folder list. A folder
  under `build/evidence/` whose name is not an issue number stays until the
  owner decides. Removing only part of an evidence folder, or thinning copies
  saved under the previous rule, needs the owner's own word, per copy or as one
  decision.
- **Write-protected content.** Before removing a worktree or cleaning a build
  tree, check it for write-protected files or directories. If any are present,
  skip the removal or clean, list the protected paths on the task issue, and
  report them to the owner. Do not change permissions. Read-only files that Git
  itself writes into the object store of a Git repository inside a task's build
  tree do not count as write-protected content (owner decisions of 7 and
  8 December 2026). The object store is `.git/objects/` of a checkout, for
  example `<build tree>/_deps/*-src/.git/objects/` in a FetchContent source
  checkout, or `objects/` of a bare repository such as
  `<build tree>/review.git/objects/`. List them on the folder line, then run the removal or clean
  as usual, with no force option and no permission change. If the removal or
  clean fails, record and report the exact error or refusal. Do not retry with
  force, except as "Leftovers of finished reviews" allows. For a refused cleanup command, follow "Refusal" below. Read-only files
  anywhere else remain write-protected content.
- **How.** Remove a worktree with `git worktree remove` and its exact path, one
  per command, with no glob and no force option, except as "Leftovers of finished
  reviews" allows. Clean build output in a worktree
  that stays with the build tool's own clean command, for example
  `ninja -C <exact build tree> -t clean`, one tree per command. Before a build
  clean, preview its exact targets and verify each is a regenerable build product
  inside that tree and that configuration and records will survive. Leave build
  output untouched for security-blocked tasks and tasks on the advisor's Claude
  track. Leave build output untouched if the checkpoint, coordination page or an
  open escalation requires it to be kept. For a clean due under the idle or round
  rule, arrange for any session using the tree to finish using it before the
  clean that turn. For other build cleans, leave output that a running session
  needs untouched. A
  pending stage or an open or parked PR keeps the worktree, not its build output.
  Never delete a folder or files in it with `rm` or a similar command, except
  as "Evidence of closed tasks" and "Console socket tests of the host" allow.
- **What stays.** Keep folders with nested worktrees and any folder needed by a
  session, pending stage, or open or parked PR. Build output in such a folder
  still follows "Idle tasks keep no build output" and "A round's build output
  goes with the round". If any check is impossible, keep
  the folder and record why. A folder also stays when its task is
  security-blocked or is handled on the advisor's Claude track, when the
  checkpoint, the coordination page or an open escalation requires it, when saving
  failed, or when it holds write-protected content. The folder list gives the
  reason. The coordinator's own worktree, the primary checkout and the cache
  folder are never removed.
- **Unregistered worktrees.** After fetching `origin`, apply the first-parent
  rule first (owner decision of 8 December 2026). Remove an unregistered
  worktree and its checked-out local branch when all of these hold: a local
  branch other than `main` is checked out; HEAD and that branch tip name the
  same commit on the first-parent history of `origin/main`; the worktree is
  clean as described below; no T3 thread bound to it has a running session; its
  path and branch were not reused; and no check is uncertain. This rule applies
  regardless of historical PR matches. A worktree on that first-parent history
  to which the rule does not apply, for example one with a detached HEAD, is
  kept and reported.
  - **Clean.** Check for staged and unstaged edits and list ignored and other
    untracked files, for example with
    `git status --porcelain=v1 --untracked-files=all --ignored --ignore-submodules=none`.
    Check for `assume-unchanged` and `skip-worktree` entries, for example with
    `git ls-files -v`. Verify independently that those entries hide no local
    edits. If that cannot be verified, keep and report the worktree.
    The worktree is clean when it has no staged or unstaged edits and every
    untracked or ignored path is output of a build in a build tree of that
    worktree. `git worktree remove` deletes ignored files without warning, so
    if any path fails that check or its purpose is uncertain, keep and report
    the worktree.
  - **Checks.** Apply every general cleanup check of this section, including
    "When a folder goes", "Save first", "Write-protected content", "How" and
    "What stays". If the path is missing from the folder list, verify the exact
    worktree, task and session from the available T3 and task records, then add
    the path and its disposition to the task's folder list. If ownership cannot
    be verified, keep and report the worktree.
  - **Removal.** Recheck the worktree's identity, clean state and live session
    use immediately before the removal, and arrange that no new session uses it
    during the cleanup. After removing the worktree, verify that the local
    branch still points to the same first-parent commit and that no worktree,
    session, open or parked PR or pending stage uses it. Exclude concurrent ref
    writers from that final tip check through `git branch -d`. Use no force
    option. If a check cannot be completed or Git refuses either command, keep
    and report what remains and follow "Refusal" below, unless "Leftovers of
    finished reviews" applies.

  For every other unregistered worktree, keep and report it if its HEAD is on
  the first-parent history of local `main`. Otherwise, find every PR in this
  repository whose head branch matches the checked-out branch or whose commits
  include the detached HEAD. Remove only after exactly one same-repository PR
  matches, its merge has been verified on GitHub, and its task issue is still
  closed. Otherwise keep and report the worktree. Keep and report the worktree if its path or branch was
  reused or any check is
  uncertain. Apply the same save, use and removal checks as for a registered
  worktree. Keep and report the worktree unless its
  current HEAD is an ancestor of `origin/main`.

  In the turn a task closes, apply the unregistered-worktree rules above and any
  applicable merged-PR branch checks below to one more closed task from the
  backlog, until the backlog is clear.
- **Branches.** After reading back a merge, the coordinator deletes the pull
  request's remote head branch and its local branch. Before each deletion it
  fetches and checks that the branch tip is the merged head commit, that this
  commit is in `main` on GitHub and that no worktree, session, open or parked
  pull request or pending stage uses the branch. For the remote branch it names
  that commit as the expected value in the delete command. Fast-forward local `main`
  first. After verifying that the local branch still belongs to the merged PR,
  run `git branch -d` from the primary checkout on `main`, with concurrent ref
  writers excluded from the final tip check through deletion. Keep and report the branch if this cannot be verified or Git refuses, unless
  "Leftovers of finished reviews" applies.
- **Leftovers of finished reviews** (owner decisions of 16 and 19 December 2026). A
  finished review can leave its own worktree or its own never-pushed local branch
  behind, which Git removes only by force because of the review's saved records.
  The coordinator removes such a leftover when all of these hold:
  - **Finished.** The folder list or the review's receipt names the target as the
    reviewer's own, its path or branch was not reused, the review is finished as
    "When a folder goes" defines it, and the issue of the reviewed task is closed
    on GitHub.
  - **Unused.** "Save first", "Write-protected content" and "What stays" allow the
    removal, and no other worktree, running session, open or parked pull request
    or pending stage uses the target. A branch was never pushed and is not the
    head branch of a pull request.
  - **A worktree.** Every object named by its HEAD, its private refs (for example
    `refs/worktree/`) and their reflogs is a commit. Each of these commits is in
    `origin/main` or is a saved review commit (owner decision of 19 December
    2026): a commit that the review itself made, that "Save first" saved in a
    self-contained bundle, and that is the commit the bundle's advertised ref
    names or an ancestor of it. "The bundle check" below passed immediately
    before the removal. A worktree
    in which one of them names anything else, such as a tag, a tree, a file
    object or a commit that is neither in `origin/main` nor a saved review
    commit, does not qualify: it is kept and reported. No tracked file has a
    staged or unstaged edit, also not one hidden by `assume-unchanged` or
    `skip-worktree`. Every untracked or ignored file is identical by SHA-256 to a
    saved copy or is build output that "Save first" does not save.
  - **A local branch.** Take every commit that the branch and its reflog name and
    that is not in `origin/main`, with its ancestors outside `origin/main`. Every
    file version that these commits add is identical by SHA-256 to a saved copy,
    and a saved text file lists the ID, parents, author, date, full message and
    changed paths of each commit. For such a branch the owner accepts these copies
    in place of the bundle that "Save first" asks for, and accepts that the commits
    themselves can then not be restored.
    Alternatively, every such commit is a saved review commit as "A worktree"
    defines it, the bundle's advertised ref names the exact current branch tip,
    and "The bundle check" below passed immediately before the deletion (owner
    decision of 19 December 2026).
  - **The bundle check.** It applies to every commit accepted as a saved review
    commit. Verify from the review's session records that the review made the
    commit; a commit by an author or of uncertain origin is not a review commit.
    Then restore the saved bundle into a fresh, empty bare Git repository with
    no alternate object store, in a new registered scratch folder under
    `build/TASK-ID/<session>/` in the checking session's assigned worktree,
    outside the removal target and outside the saved evidence. Keep the bundle,
    record the result of the check with the task's saved records, and apply
    the ordinary rules of this section to the scratch folder. Verify there that the bundle needs no prerequisite
    commits, that its advertised ref restores the exact saved tip, that every
    commit accepted through this bundle is that tip or an ancestor of it in the
    restored repository, and that `git fsck --full` succeeds. A passing
    `git bundle verify` alone is not enough, because it does not prove that the
    bundle holds the objects. Keep and report the target if any part fails or
    cannot be completed.

  For a target that meets these conditions, this item takes precedence over
  "Unregistered worktrees" and "Branches". For every other target the other rules
  of this section apply unchanged, without force.

  First arrange that no session starts in the target, and exclude file and ref
  writers from the last check through the removal. After these checks, run the
  ordinary command: `git worktree remove <exact path>` or
  `git branch -d <exact name>`. If Git itself refuses it, and only because of the
  saved untracked files or because the branch is not merged, repeat the checks and
  run `git worktree remove --force <exact path>` or `git branch -D <exact name>`
  once. Run every command from the primary checkout, with one target and no glob.
  Give `--force` only once per command, so that a locked worktree stays. Record
  the target, its commit, the saved copies and the result on the issue's folder
  list. Keep and report the target if a check fails or is uncertain, if Git
  refuses for another reason, or if the forced command is refused. "Refusal"
  below applies to every refusal by a permission check. This section allows force
  for nothing else, and never for an author's worktree or branch.
- **Console socket tests of the host** (owner decision of 20 December 2026). The
  tests in `tests/qt/api_009a_host` open a Unix socket inside their temporary
  folder. Under a `TMPDIR` inside a worktree the socket path is longer than Linux
  allows, so these tests cannot run there. They run with their temporary folder
  in `/tmp`, in a run folder that the coordinator makes for them and removes
  again. This item is the only exception to the `/tmp` rule in "Where files go":
  - **The run folder.** Before it assigns a session that has to run these tests
    locally, the coordinator makes one run folder for that session with
    `mktemp -d /tmp/sbt-host-XXXXXX`. The command picks a new name and fails
    rather than reuse an existing one. The coordinator records the exact path
    and the device and inode numbers that `stat` reports for it, and registers
    the folder on the folder list of the task's issue with the session and this
    purpose. A run folder serves one session and is never reused.
  - **The runs.** The assignment or review packet names this item, the run
    folder and the exact test commands. A run is one invocation of a test
    command that runs only these tests, with every process it starts. The
    session sets `TMPDIR` to the run folder for each such test command and for
    nothing else, and puts nothing else there. The build directory, helper
    copies, logs and every record that a run produces stay under
    `build/TASK-ID/<session>/` in the session's worktree. The session deletes
    nothing in `/tmp`. When its last run has ended or was interrupted, it
    reports that, with the results and whether any process of a run may still be
    alive.
  - **Ended.** The coordinator removes nothing before it has confirmed itself
    that every run in the folder has ended: each test command has returned, and
    no process is left that a run started, including a server that a test
    launched. The session's report alone is not enough. While this is not
    confirmed, the folder stays, the coordinator reports its path on the folder
    list for the owner's digest, and it gives that session no further run of
    these tests.
  - **Only test folders inside.** These tests leave folders in the run folder
    that are named after their test program, then `-` and six characters. The
    test programs are the ones that `tests/qt/api_009a_host/CMakeLists.txt`
    builds: each is named `server_api_009a_host_` followed by a program name
    of lowercase letters, digits and underscores, for example
    `server_api_009a_host_host`, `server_api_009a_host_wire`,
    `server_api_009a_host_signal` or `server_api_009a_host_timer` (owner
    decision of 20 December 2026, "FC: A": a new test program of that folder
    needs no new decision). Before the removal the coordinator lists the names and kinds
    of the entries directly in the run folder, without opening any file. The
    run folder qualifies only if every such entry is a real directory with a
    name of that form that belongs to the user who runs the sessions. A run
    folder with any other entry, for example a log, a symbolic link or a folder
    with another name, does not qualify: the whole run folder stays, nothing in
    it is removed, and the coordinator reports it. "Write-protected content"
    applies to the run folder as to a build tree, and "What stays" applies
    unchanged.
  - **The removal.** In the turn in which it confirms the end, and after it has
    arranged that no session uses the run folder any more, the coordinator runs
    `stat` on the run folder again. It removes the folder only if the path is
    the recorded one, it is a real directory directly in `/tmp` and not a
    symbolic link, it belongs to the user who runs the sessions, its device and
    inode numbers are the recorded ones, and "Only test folders inside" holds.
    It runs these checks and then `rm -r -- <exact path>` directly after one
    another, with nothing else in between, with that one literal path, with no
    glob, no force option and no permission change, and records the result on
    the folder list. A qualifying folder goes whether the tests passed or
    failed.
  - **Kept and reported.** If a check fails or cannot be completed, the folder
    stays and the coordinator reports its path and the reason on the folder
    list for the owner's digest. If the removal command fails or is refused,
    the coordinator does not repeat it. It records the exact error and whether
    the run folder's own path still exists, and states that what is left inside
    is unknown unless it could be listed. "Refusal" below applies to every
    refusal by a permission check.

  The folders that these tests leave hold only their scratch state, so "Save
  first" asks for no copy of a run folder that passed "Only test folders
  inside". This item allows no other file in `/tmp` and no other deletion
  there. Anything that these tests leave in `/tmp` outside a run folder, and
  everything else in `/tmp`, still needs the owner's own word.
- **Local `main`.** After every merge, fetch `origin`. In the primary checkout,
  verify that `main` is checked out, the checkout is clean and local `main` is an
  ancestor of `origin/main`. Run `git merge --ff-only origin/main`. If a check or
  command fails, leave it in place and report the reason.
- **Refusal.** Every cleanup command runs through the normal permission check. A
  refused one, except a refusal by Git that "Leftovers of finished reviews"
  covers, follows the cleanup provision in "Refused steps" in
  [the coordination page](COORDINATION.md) and is excluded from
  "Plain second attempt".
- **Checked.** Every advisor turn, perform the cleanup check in step 5 of
  "Advisor loop" in the coordination page. Every digest
  gives free space, the count of all registered task folders still on disk and
  each kept path with its reason.

Under "Work protocol" in [AGENTS.md](../AGENTS.md) the owner asks the coordinator
in advance for each of these steps. That request applies only to the thread listed
as coordinator under "Current coordinator and advisor threads" in the checkpoint
on `main`, and it grants no other deletion.

## Continuous integration

Follow the [merge and local-run rule](COORDINATION.md#ci-and-merges).
Required PR CI credits only the tests it ran, including only the sampled
cases. For a test left out of PR CI but included in full CI, credit comes
first from a local pass on the head that merges or on its
[local join](COORDINATION.md#ci-and-merges) with `main`, recorded in the PR with
command, commit and count, then from the next green full run on `main`.
Name any such test the task adds or changes in the PR.

Add a suite to [the CI workflow](CI.md) when its module lands. Adding a suite to its
existing job, with its library-list entry, is routine task work; any other CI or
`tools/` change needs the owner first. Keep actions and
dependencies pinned and permissions limited. Intentional-red baselines and live
credential checks stay out of passing gates. Never use `WILL_FAIL`,
continue-on-error or skips to hide a failure. Renaming or removing a required job
needs the ruleset's required checks updated in the same change.

## Evidence and privacy

- Distinguish planned, authored, reviewed, observed red, implemented, simulated and
  live/platform-verified. Never claim an unrun check.
- Put commands, results, proof level and open gates in the PR. Add no receipt files
  under `docs/evidence`.
- The [checkpoint](../progress/coordinator-checkpoint.md) holds current state: the
  thread list, the desktop target, the cache folder and open notes. It is not a
  ledger and holds no rules.
- Use fake connectors, synthetic fixtures and disposable databases. Automated tests
  must not trigger real chat or payment effects; live checks are separate.
- Keep raw evidence in ignored private storage. Inspect every outgoing commit, not
  only the final tree: deleting a file does not remove it from earlier commits.
