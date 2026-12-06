# Agent workflow

GitHub Issues own task status, assignment and prerequisites. Pull requests own review
receipts. `progress/proofs` holds proof records for tier A tasks only. History before
the MIGRATE-004 cutover is kept as recorded and is not re-verified.

This file is the single source for the task sequence and the review rules. Other
documents link here instead of repeating them.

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
  `tools/binary_closures/`. The credited passing run is required CI on the reviewed
  PR head; the PR names the head commit and the tested merge commit and links the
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
  remains the merge gate and the only credited pass.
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
issue body is the brief and defines scope and acceptance. Every new task ID gets
a short tracked pointer file under `docs/tasks` with one line each for `Task ID`,
`Work type` and `Issue`. Use the full GitHub issue URL for `Issue` and include
the pointer in a complete reviewed stage for publication.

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
   runs them red. Only the final head, with every required check passing, merges.

For a task in the trial's fourth slot, apply "Fourth slot" in the checkpoint when
the tests stage closes, before starting implementation.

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
  specification" and "Escalated to the owner" in [the advisor page](ADVISOR.md)
  and "Contract corrections" in the checkpoint.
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
- **All kinds in the first Codex review.** The brief of the first Codex review of
  a tests stage asks for every kind of gap in one pass, and for the kind of each
  finding. That is the verification in tier A, and the independent review in
  tier B when it is assigned to Codex. The recorded review sequence and the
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
  [the advisor page](ADVISOR.md), and an unresolved question under the existing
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
  passing credit. The checkpoint's limits on assignments, refusals and local test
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
  disposition and evidence are kept in the implementation PR's review record. In
  tier A the coordinator writes the existing implementation proof after the
  final closing approval, against the final reviewed candidate; the test-only
  review receipts remain linked receipts. The implementation reviewer checks that
  required CI on the final head selects the added tests, or that the existing
  ADR-0014 local-only exception is recorded for a test that cannot run on a
  hosted runner. An entry closes when the
  independent implementation reviewer accepts the evidence; in tier A the closing
  reviewer confirms it on the final reviewed candidate. Before code approval the
  frozen baseline and the added tests run on the clean candidate, and a
  disposition affected by a later change is checked again. An open entry blocks
  approval and merge. Required CI on the latest head stays the only credited
  pass. A proposal to drop an obligation or to transfer it to another task
  changes owner-approved scope and goes to the owner.
- **Sweep and rounds.** A carried obligation keeps its original finding ID, its
  kind and any sweep-miss record. The sweep rule and the class audit apply in the
  stage that makes the fix. When an obligation is addressed in an existing
  implementation fix round, the test-only review, the code fix and their
  re-checks belong to that same round, and the approval and small-round rules
  apply to the full round. A separate test-only commit or review packet does not
  restart its count. The checkpoint's revision rule applies to a genuinely new
  review, and its owner stop to new defects found after a fix round.

## Roles

The coordinator selects dependency-ready tasks inside the owner scope, assigns paths,
sets the review tier, integrates shared files and merges. Authors produce bounded work
and factual evidence. Reviewers stay read-only and assess requirements, oracles,
implementation and gaps.

- The coordinator decides routine run mechanics itself: paths, environment, ref
  refreshes, rebuilds and merge-conflict resolutions. A choice is routine when it
  changes no test's isolation, needs no sandbox exception and weakens no check or
  assertion. Isolation changes go to the advisor and sandbox exceptions to the
  owner, and a standing owner rule in the checkpoint that stops a particular
  conflict for the owner still applies.
- An author never approves their own work. A reviewer who writes a fix cannot approve
  that fix.
- The default split is Codex authors and Claude reviewers. While the Claude trial
  under "Roles and providers" in
  [the checkpoint](../progress/coordinator-checkpoint.md) stands, Claude authors and
  Codex reviews as that paragraph says, with the exception in its item "Codex
  authors and helpers". The coordinator chooses the model for each
  review within these rules and records the actual provider/model in the review
  comment.
- Use a fresh implementation session per task and separate worktrees for concurrent
  writers. Never assume an old assignment is a live session.
- If no authorized model is available for a required review, leave the gate pending
  and continue other authorized work. Do not waive the review, switch providers or
  buy usage without the owner.

## Review tiers

The coordinator states the tier in the PR description when the task is claimed.

| Tier | Applies to | Review |
| --- | --- | --- |
| A — full cycle | Exact accounting, rounding and reversal; authentication, sessions, credentials and permissions; SQL migrations and the single writer; thread ownership, host lifecycle and shutdown; contracts that define any of these | Claude initial review → the author's fixes with a separate Codex verification → fresh Claude closing review |
| B — single review | All other product code, tests, contracts, build and CI changes | One independent review; the same reviewer re-checks the fixes |
| C — checks only | Documentation, briefs, checkpoint and comments that change no requirement, test, build or evidence claim | Required CI |

- When the tier is unclear, use the higher one. Any reviewer may escalate a change.
- Each stage (tests, implementation) gets its own review at the task's tier. Complete
  the tests review before observing intended red. The pre-review run above does
  not replace that review.
- **Fix rounds.** The author may make the first two fix rounds of a review
  without a round approval. Rounds three to five need the
  [advisor's](ADVISOR.md) approval. From the sixth round on, the advisor may
  approve a small round as defined below, up to and including the tenth; every
  other round from the sixth on, and every round after the tenth, needs the
  owner. A re-check of a fix belongs to the same review and keeps its round
  count: sending a fix commit for re-check starts no new count.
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
  that means Codex verification plus a new closing review, not a new initial review.
- In tier A, if the initial review finds no blockers, still obtain the Codex
  verification before closing. Do not invent changes to exercise the cycle.

Tiers B and C are a trial that began on 2026-11-14. After ten tier B tasks the
coordinator reports to the owner any defect found later that a full cycle would
plausibly have caught; the owner then keeps, widens or narrows tier A.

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
blockers marked. Lead with the verdict. Never delete a rejected review.

The reviewer verifies the commit and worktree before reviewing and may read
surrounding code beyond the diff.

## Proof records (tier A only)

The PR comments are the review record. For a tier A task the coordinator also writes
`progress/proofs/TASK-ID.json`, in one commit after the final closing approval and
immediately before merge. That commit adds the record and its entry in
`progress/proof-policy.json`.

- Do not enroll a pending record first and do not commit after each review.
- Record only what happened: actual identities, commits, verdicts and comment URLs.
  Omit unknown times rather than estimating them.
- Check the record before merge:

```sh
python3 tools/proofs.py validate
python3 tools/check_publication.py --base origin/main --head HEAD \
  --task TASK-ID --stage implementation --schema-python .venv/bin/python --complete
```

Repeat `--stage` for every required stage. The schema interpreter comes from the
[isolated schema setup](schema-validation.md). The checker verifies recorded bindings
and outgoing paths; it does not authenticate reviews or grant merge authority.

Tier B and C tasks need no proof record. The 120 tasks finished before the cutover
keep their frozen historical records and exemptions.

## Contracts

By default the contract for a task is its public header or schema plus a table of
examples in the issue or PR. Put edge-case detail in tests, where it is executed,
rather than in prose. The specification stays the single statement of what to build.

- Write a file under `docs/contracts` only for a boundary that no single header
  covers: the wire protocol, the database schema, the scene format. Keep it under
  300 lines; split it or move detail into tests if it grows.
- Existing contracts stay as they are. Trim one when a task next revises it, and
  prefer the header and tests over the prose once the code exists.
- Record each dependency capability a task relies on and whether it is contracted,
  observed or unknown. Unknown provider behavior is never a supported capability.
- A prerequisite found during a task becomes its own issue only when it can merge on
  its own and either blocks more than one task or is larger than about one day of
  work. Otherwise it is a separate commit in the same PR. Do not silently shrink scope.
- Before the first task of an epic starts, a design note of at most one page settles
  the schema steps and their order, the public interfaces and the shared files. Post
  it as a comment on the epic's issue and obtain one tier B review.

## Branches, pull requests and merging

1. Start a branch from current `main`, one per task, and claim the issue on GitHub.
2. Open a focused PR with [the template](../.github/pull_request_template.md); keep it
   a draft while work or review remains. A draft still runs CI, so keep unreviewed
   test source local until its review passes and observe intended red locally.
3. Merge only when latest-head required CI passes, the tier's reviews approve,
   discussions are resolved and GitHub permits the protected merge. Recheck after new
   commits. Never bypass branch protection or hide a failure.
4. After merging, read back the merge commit and close the issue with the PR link.
   Do not open a follow-up PR only to record the merge.

Keep commits focused and do not overwrite another writer's work. Park a blocked
branch until its prerequisites merge, then integrate `main` once before resuming.
Before resuming any work, check the actual checkout, PR head and state, required
checks and the latest owner instruction.

## Temporary files

Build directories and scratch files of a task are disposable. They go under one
directory named after the task, for example `${TMPDIR:-/tmp}/TASK-ID/`, with one
subdirectory per session.

- Before reporting, a delegated author may remove only its exact disposable
  scratch subdirectory, after saving and checking its records and confirming
  that no session or pending stage needs it, including under another task. The
  same checks apply to shared task scratch, and a refused deletion stops the
  cleanup. If a scratch directory contains a build tree or a worktree, the
  author keeps it, and the specific cleanup rule below for that tree applies.
  For review sessions, follow the build cleanup rule below and retain the
  session's records.
- Before deleting, the session writes the commands and results it relies on into its
  handoff or review comment. Raw evidence that must be kept moves to ignored private
  storage outside the task directory, and the comment says where it is.
- **Build output of a review session (owner decision, 2026-11-30, "build rule
  yes").** When a review session has posted its review and owes no re-check, the
  coordinator cleans the build-system output directories that the session left,
  for example a CMake build tree. It does not wait for the merge.
  - A review session builds only inside the worktree assigned to it, never in
    the coordinator's own worktree, an author's worktree or the primary
    checkout (owner decision, 2026-12-03, "Q: yes"). The coordinator says so in
    every review brief and names the worktree path there and in the review
    receipt on GitHub.
  - Clean only a build-system output directory in the worktree assigned to that
    reviewer for the same task, or one that the review session nonetheless left
    in the coordinator's own worktree. The output directory may be
    `build/TASK-ID/<session>/` itself or a directory beneath it. Before cleaning
    it, check its contents and preserve all session records, including logs, test
    results, checksums, notes and raw evidence, under the evidence rules above.
  - Clean with the build tool's own clean command (owner decision, 2026-11-30,
    "build clean"). For a Ninja tree, set `build_tree` to the exact path and run
    `ninja -C "$build_tree" -t clean`. Do not delete the directory or files in
    it with `rm` or a similar command. When a tree has no such clean command,
    leave it in place and report it.
  - Before either build clean, of a review build or of an author build, apply
    the record and regeneration rules under "Save the records first" below,
    including when a handoff, receipt or review names only a directory. Verify
    that every path the command would remove is a regenerable build product
    inside the exact build tree and that the command preserves the tree's
    configuration and all required session records. For a
    Ninja tree, the dry run `ninja -C "$build_tree" -n -t clean` lists those
    paths and removes nothing. If you cannot verify this, leave the tree in
    place and report it.
  - Keep the review session's build trees while its latest posted verdict or a
    pending review stage requires that same session to re-check. Clean an exact
    build tree that is verified to belong to the review session only after its
    review is posted, it owes no re-check, and no session or pending stage needs
    the tree, including under another task.
  - The coordinator cleans one exact build tree per command, with no glob and no
    force option.
  - It cleans nothing that the checkpoint, the advisor page or an open
    escalation requires to be kept, nothing of a task that is parked as
    security-blocked, and nothing of an author session before that session's
    pull request is merged and read back.
  - **Author build output after the merge (owner decision, 2026-12-03, "Q:
    yes").** After reading back the author's merge, the coordinator cleans only
    an exact build tree that it has verified to belong to that author session,
    in a worktree that must stay under "What stays" below. It keeps the build
    while any session or pending stage needs it, also under another task.
    Apply every build-clean safeguard above, including the record and
    regeneration rules, the dry run, the build tool's clean command for one
    exact tree per command with no glob or force option, the keep rules for
    protected material and security-blocked tasks, and the permission and
    refusal rules. For an author build, the author's verified assignment
    and the merge read-back establish ownership and timing.
  - Run each clean command through the same permission check. If it is refused,
    leave the tree in place, stop and follow "Refused steps" in
    [the checkpoint](../progress/coordinator-checkpoint.md) for escalation to the
    owner. A clean command deletes files and is excluded from "Plain second
    attempt". The checkpoint's cleanup provision governs the scope of this stop.
    No session retries or takes over the refused command.

  Treat this as the owner's request for each such cleaning. It applies only to
  the thread listed as coordinator under "Current coordinator and advisor
  threads" in the checkpoint on `main`, and it grants no other deletion.
- After each merge read-back the coordinator checks the worktrees it assigned to
  that pull request under "Removing a session's worktree" below. It verifies
  that each exact path still holds the worktree assigned to that pull request,
  and keeps and reports a worktree whose path was reused or whose assignment
  cannot be verified, unless "Closed tasks" below applies. It removes a
  worktree only when no session or pending stage uses it and it holds no
  uncommitted or unpushed work. Otherwise it keeps the worktree and reports it; it
  never forces a removal. It keeps the shared task directory while any session or
  pending stage needs it, and before deleting it saves the records it holds under
  the evidence rules above.
- **Removing a session's worktree (owner decision, 2026-12-01, "folders rule
  yes").** This item says how the coordinator applies the item above to each
  worktree.
  - **When the pass runs (owner decision, 2026-12-03, "Q: yes").** In the same
    turn in which a task's issue is closed, next to the epic check, the
    coordinator runs this item and the branch item below for that task, and
    then for one more closed task of the backlog until the backlog is done. It
    does not wait for a free moment. Before starting any new stage, it reads
    the space available on the file system that holds the worktrees. Below
    100 GB, it checks closed tasks in the order of how much space their
    eligible worktrees can free, largest first, under the usual removal and
    refusal rules. It stops at 100 GB or more, or when no eligible cleanup is
    left to try. The stage may then start, also below 100 GB, and the
    coordinator reports the available space to the advisor for the owner's
    next digest.
  - **Older pull requests.** By the same owner decision, the coordinator uses
    these checks for a pull request that merged before the decision, including
    one whose worktrees an earlier coordinator assigned. It does this as a
    backlog pass, task by task, and reads back the pull request's merge commit
    first. A worktree belongs to that pull request only when a record from that
    time names the exact worktree, the session and the pull request: the
    assignment message in a coordinator's thread, the session's own thread, its
    review receipt or its author handoff. The branch that is checked out in a
    worktree is not such a record. Verify that the worktree registered at that
    path now is the one the record identifies. If the path was reused, require
    a record from that time for the current worktree. If you cannot establish
    which worktree the record identifies, keep and report the current worktree.
    Keep and report any worktree whose assignment cannot be verified this way,
    unless "Closed tasks" below applies.
  - **Closed tasks (owner decision, 2026-12-03, "Q: yes").** For a task whose
    issue is closed and that has no open or parked pull request, this rule
    replaces the assignment record and nothing else. Find every pull request
    in the repository, merged or not, whose head branch in the same repository
    is the worktree's checked-out branch, or whose commits include its
    detached HEAD. There must be exactly one, it must be merged, and it must
    belong to that closed task. Read back that pull request's merge commit
    first. Before a removal, confirm that the
    issue is still closed and that no current assignment, session, pending
    stage, or open or parked pull request needs the worktree, including work
    tracked under another issue. The worktree may then go when its records are
    saved and checked as below and no other case under "What stays" applies. Keep and
    report the worktree when the match is ambiguous, when its path or branch
    was reused for other work, when its HEAD is on the first-parent history of
    `main`, because it may then be a new session's start, or when any of
    these checks cannot be made.
  - **When a worktree may go.** A review session's worktree may go once the pull
    request it reviewed is merged and read back, its review is posted, and
    neither its latest posted verdict nor a pending review stage requires that
    session to re-check. This holds while the task stays open for a later pull
    request, because a later stage gets fresh review sessions. An author
    session's worktree may go once its pull request is merged and read back and
    no later stage of the task will use that session. When the coordinator
    cannot tell, the worktree stays at least until the task's issue is closed.
    For every worktree removal, also after the issue is closed, keep and report
    the worktree unless you can verify that no session, pending stage or open
    or parked pull request needs it, including under another issue.
  - **Save the records first.** `git worktree remove` deletes ignored files
    without a warning. The records are every ignored file in the worktree that
    is not a regenerable build product: the session's logs, test results,
    red-run records, checksums, notes and raw evidence, under `build/` or
    elsewhere. They also include every file that the workflow, the checkpoint,
    the advisor page or an open escalation requires to be kept, even when it is
    regenerable. If you cannot tell whether a file is a regenerable build
    product, treat it as a record.
    Treat a build output as a regenerable build product only when you can
    recreate it from the recorded build command and configuration and from
    inputs that are committed to git or saved and checked as records. Keep any
    evidence that a handoff, receipt or review identifies, also when it names
    only the directory. These are always records: test results, logs, notes,
    checksums, a `Testing/` directory and `CMakeCache.txt`. Source files are
    records too, except a verified copy of a recorded git tree such as
    `build/src-<sha>`. For that exception, check the paths, file types,
    contents and executable bits against the recorded commit, with no missing
    and no extra entry. If any check fails, the whole copy is a record.
    After checking the worktree for records, skip steps 1 to 3 when there are
    none. Make no directory for that worktree under `build/evidence/`, and
    write "no records to save" in its line of the task's removal record.
    1. List the records in the worktree and write the path, the SHA-256 hash
       and the executable bit of each regular file, taken from the worktree,
       into two lists: the hashes and the executable bits.
    2. Make a new directory `build/evidence/TASK-ID/<worktree directory name>/`
       in the primary checkout. `build/` there is ignored and is never
       committed. If a directory of that name exists, leave it as it is and add
       a suffix to the new one. Store the lists from step 1 in it as
       `SHA256SUMS` and `MODES`, and copy the records, keeping relative paths
       and executable bits, into its subdirectory `files/`.
    3. Check that the relative paths of the regular files under `files/` are
       exactly the paths in `SHA256SUMS`, with none missing and none extra, and
       that each copied file matches the original's SHA-256 hash in
       `SHA256SUMS` and its executable bit in `MODES`.

    If a record is a symbolic link or another special file, if any record
    cannot be copied, or if either check in step 3 fails, keep the worktree and
    report why.
  - **What stays.** A worktree stays, and is reported, in each of these cases:
    it holds uncommitted or unpushed work, including an untracked file; its
    current HEAD is not an ancestor of the current `main` on GitHub, checked
    after a fetch, where the local `main` branch does not count and a squash or
    rebase merge alone does not satisfy the check; a running session uses it; it contains another registered worktree; it
    cannot be matched to a merged pull request; its task is security-blocked or
    is handled on the advisor's Claude track; it holds material that must be
    kept and that has not been saved and checked as above; or the checkpoint,
    the advisor page or an open escalation requires the worktree itself to be
    kept. The coordinator's own
    worktree and the primary checkout are never removed.
  - **How.** Remove with `git worktree remove` and the exact path, one worktree
    per command, with no glob and no force option. Do not delete a worktree's
    directory or files in it with `rm` or a similar command.
  - **Record.** Keep one line per checked worktree in
    `build/evidence/TASK-ID/removed-worktrees.md` in the primary checkout.
    For each checked worktree, write the exact path, its branch or detached
    HEAD, and its last commit before deciding whether to attempt a removal.
    Then write the outcome and the reason, also when no removal is attempted:
    removed, or kept and why. Write where the records were saved, that there
    were none to save, or why they could not be saved. Post one comment on the
    task's issue with the number removed and the number kept.
  - **Refusal.** Run each removal through the same permission check. If it is
    refused, leave the worktree in place, stop the cleanup and follow "Refused
    steps" in [the checkpoint](../progress/coordinator-checkpoint.md) for
    escalation to the owner. A removal deletes files and is excluded from "Plain
    second attempt". The checkpoint's cleanup provision governs the scope of
    this stop. No session retries or takes over the refused command. The same
    holds for a refused branch deletion under the next item.
- After the merge read-back the coordinator also deletes the task's local and remote
  branches. During the backlog pass for older pull requests it checks, after
  each merge read-back, that pull request's local and remote head branches under
  the same conditions. It deletes a branch only when all its commits are in
  `main`, no worktree or session uses it and no open or parked PR or pending stage
  needs it. "In `main`" means that the current tip of the exact local or remote
  branch is an ancestor of the current `main` on GitHub, after a fetch. It
  deletes the branch only if it still belongs to the merged pull request, and
  the deletion is conditional on the branch tip still being the exact commit
  that was verified. Delete a local branch only if the deletion itself checks
  that the tip still equals the verified commit, and the usual protections
  against deleting a checked-out or unmerged branch still apply; keep and
  report the branch if you cannot enforce those conditions. For a remote
  branch, name the verified commit as the expected
  value in the delete command, so that GitHub refuses the deletion when the tip
  has moved; when no such condition can be given, keep the branch and report
  it. Otherwise it keeps the branch and reports it; it never forces a
  deletion.
- When a task stops without a merge, the coordinator applies the same checks and
  deletes only what no pending stage needs.
- Delete only the task's own directory and worktrees. Never clear a shared temporary
  location or the files of another live session.
- Apply this cleanup after every merge and include the available space on the
  volume that holds the worktrees in each morning coordination report.

## Continuous integration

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
- Put commands, results, proof level and open gates in the PR. Keep
  [the evidence summary](evidence/README.md) short and add no per-task receipt files.
- The [checkpoint](../progress/coordinator-checkpoint.md) holds the owner scope, live
  assignments, blockers and the next action. It is not a ledger.
- Use fake connectors, synthetic fixtures and disposable databases. Automated tests
  must not trigger real chat or payment effects; live checks are separate.
- Keep raw evidence in ignored private storage. Inspect every outgoing commit, not
  only the final tree: deleting a file does not remove it from earlier commits.
