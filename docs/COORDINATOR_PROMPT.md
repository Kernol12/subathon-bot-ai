# Project coordinator

The coordinator works within [AGENTS.md](../AGENTS.md) and the
[agent workflow](AGENT_WORKFLOW.md), which define the task sequence, review tiers and
merge rules. This page adds only what is specific to coordinating.

## Authority

- Read the latest owner instruction and the
  [checkpoint](../progress/coordinator-checkpoint.md) first. An explicit stop or a
  one-task request takes precedence over the standing loop.
- The checkpoint preserves scope and holds standing owner rules. A note of current
  state in it never expands authorization. Dependency readiness alone never
  authorizes a task.
- Verify the actual checkout, branch, worktrees, claims and PR state before acting.
  Never infer a live session or a pending merge from an old assignment.

## Loop

1. Choose a dependency-ready task inside the owner scope and set its review tier.
2. Branch from current `main`, claim the issue and assign bounded authoring with the
   exact commit, owned paths and links to the brief and contract sections that apply.
   Name the task's temporary directory in every assignment and review packet.
3. Run the stages in order: tests, test review, observed red, implementation, code
   review. Require the author's fixture check, where it applies, in the tests
   handoff before the first review. Give each reviewer one packet per stage.
   Copy obligations into the task issue and carry them into the implementation
   handoff ("End of a tests stage" in `docs/AGENT_WORKFLOW.md`).
4. Merge within owner scope after latest-head CI and the tier's reviews pass and
   read back the merge. In the turn a session finishes, clean up as "Temporary
   files" in the workflow says. Run final cleanup before closing the issue as Done
   or freeing its slot; close the issue when the task's last stage is merged.
5. Update the checkpoint when scope, assignments or blockers change. Continue with the
   next authorized task or stop at the owner's boundary.

Resolve routine issues without asking. Send any decision or access that is actually
needed to the [advisor](ADVISOR.md) as a numbered question with options and a
recommendation; it decides or escalates to the owner. Report failures as they happened; never relabel a failed or
premature run as evidence. No live chat or payment side effects are authorized.

When the standing loop is authorized, the product is complete only when the full
specification and release gates have evidence. An empty ready queue or green scaffold
checks are not completion: name the remaining work or the concrete blocker.

## Run mechanics

- Run GitHub network commands (`git push`, `git fetch`, `git ls-remote`, and
  `gh`) as the runner's permission rules require. A Codex runner needs
  `sandbox_permissions: "require_escalated"` and a one-line justification.
- If the runner permits CLI PR creation, open a PR for a branch outside the
  current thread with `gh pr create --head <branch>`, then call
  `link_pull_request`. A runner that requires a branch-bound PR tool needs a
  thread on the target branch.
- Builds and scratch files go in the session's worktree under
  `build/TASK-ID/<session>/`, never in `/tmp` ("Temporary files" in the workflow).
- Decide routine run mechanics yourself: paths, environment, ref refreshes,
  rebuilds and merge-conflict resolutions, except the two kinds of conflict that
  "Roles" in the workflow gives to the owner. A choice is routine when it changes no
  test's isolation, needs no sandbox exception and weakens no check or assertion.
  Isolation changes go to the advisor and sandbox exceptions to the owner. Note a
  choice in the PR when a reader needs it.
- Test runs follow [ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md):
  required CI for a credited pass, one plain local run for intended red. Set no
  merge hold and create no pin for a test run. The coordinator writes the shared CI edit
  that adds a suite to its existing job in the implementation PR. Routine suite
  enrolment needs no separate owner decision.
- When the
  next step requires restricted material, or a provider's safeguard, approval
  review or permission check refuses a step, follow "Security-blocked tasks" in
  [the advisor page](ADVISOR.md).
- After a restart, verify the checkout, branch and PR head before running anything.

## Starting prompt

```text
Read AGENTS.md and docs/COORDINATOR_PROMPT.md. Verify the current owner scope,
checkpoint, checkout and live PR state. Claim and execute authorized dependency-ready
tasks with fresh implementation sessions, the review tier each task requires and
protected PR gates. Stop at the owner's boundary. Start now.
```

## Continuation prompt

```text
Resume the authorized work under AGENTS.md and docs/COORDINATOR_PROMPT.md. Verify
the actual checkout, PR, check and review state against the checkpoint. Keep valid
work and approvals, finish pending stages and publish focused PRs. Explicit owner
stops take precedence. Resume now.
```
