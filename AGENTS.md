# Agent instructions — read before editing

> GitHub Issues own task status and prerequisites. Pull requests own review receipts.
> History before the MIGRATE-004 cutover is kept as recorded and is not re-verified.

I'm Kernol12. You're my agent. We will be working together a lot, so I thought it would be worth introducing myself.

I love to build. I focus on building complex things as simple as possible.
I love to find ways toreduce complexity when solving problems.

I wanted to share some of my preferences here so we can be more aligned as we work together.

## Coding preferences - general

- Keep things simple.
- Don't be scared to propose bold ideas if they can meaningfully benefit our work.
- Tests are good! Endless smoke tests, "regression tests" for feature deletions, etc, much less good.
  Tests should be focused, not slop.
- Comments are a great way to clarify functionality and how code is used.
  Don't comment every line, but feel free to describe (concisely) how functions are
  used above function definitions, classes, etc.
- Keep comments up to date! When making changes, it's important to keep things in sync.
- I like to have a clean folder structure.

## Coding preferences (C++)

- If you see there is a library which already solves a problem propose it to me.

## Questions are read-only

- A question is a request for an answer, not for changes.
  If the message opens with "how hard would it be", “what are your thoughts", "why does", "should we",
  "is it possible", "can X do Y", or otherwise asks rather than instructs: answer it, and do not edit files.
- If the answer is obvious and the change is trivial, still answer first and offer the change. Ask before making it.

## Product and current priority

Build the agreed product in `docs/specification.md` (v0.45); preserve the complete
release scope and identify requirement conflicts instead of silently changing behavior.
Routine implementation choices are allowed within scope. Unknown provider behavior is
not a supported capability; never turn unknown source fields into known values.
Start with `docs/ARCHITECTURE.md`, `docs/AGENT_WORKFLOW.md` and the selected task's
GitHub issue; read `docs/TEST_STRATEGY.md` when adding or changing tests.
Read scoped `AGENTS.md` files in every module being edited. Current owner scope,
stop/resume directive and temporary assignments belong in
`progress/coordinator-checkpoint.md`; the latest owner instruction takes precedence.
Use the [project board](https://github.com/users/Kernol12/projects/1) for task
selection. Take Ready tasks without `owner-hold` or `security-blocked`, and
prefer work that unblocks other tasks. Take an `end-phase` task only when no task
outside `end-phase` is eligible under the standing selection rules, or once the
owner declares the end phase. Selection and
limits are the same by day and at night. Decide routine run mechanics yourself; send other questions to the advisor under
[docs/COORDINATION.md](docs/COORDINATION.md), which decides them or escalates them to the owner.
Keep permanent rules here, in the workflow and in
[docs/COORDINATION.md](docs/COORDINATION.md), task status and prerequisites on
GitHub and review receipts in the PR. The checkpoint holds current state only.

**First milestone: the MVP (owner decisions, 2026-11-25 and 2026-12-23).** Until the
MVP runs, take only Ready tasks labelled `mvp`, except as "Free places" below allows.
The MVP is the server on Linux, the integrations for Twitch events and StreamElements,
the browser overlay for OBS, the desktop management application on Linux, and English.
Twitch chat and currency conversion with Frankfurter follow after the MVP. The
release scope is unchanged: everything else in the specification follows after the
MVP and is not dropped. The rule applies to every pick of Ready work.
Until the MVP runs, among eligible Ready `mvp` tasks pick first a task that the
desktop target named in `progress/coordinator-checkpoint.md` depends on, directly
or through other tasks, because that chain sets the date of the MVP (owner
decision, 2026-12-03). Only the owner changes the desktop target named in the
checkpoint. If no such task is eligible, the normal pick order applies.
The slot and module limits below apply to every pick under this priority, and a
task already In progress is not interrupted for this.
Tasks that were already In progress or Parked on that day may be finished.

**Free places (owner decisions, 2026-12-22 and 2026-12-23).** Tasks that the desktop
target depends on go first, then the other `mvp` tasks. When no `mvp` task can start,
a free place may take a Ready task whose issue says "Must be done before the first
real subathon"; these tasks have the label `hardening`. The advisor names it. Such a
task never merges while a pull request of an `mvp` task waits for CI or merge, and an
`mvp` task outside the path to the desktop target never merges while a pull request on
that path waits for CI or merge. The slot, module and migration limits stay.

**Design exploration (owner decision, 2026-12-14).** The section of that name in
`docs/COORDINATION.md` allows two additional In progress slots reserved for design
tasks. A design issue uses the `design` label and is exempt from the MVP label
requirement and desktop-target pick order. The standing Ready, hold and
prerequisite rules still apply. A design task never takes a Parked place: when it
must wait, it stays in its design slot with the reason recorded on its issue.

**Codex side track (owner decision, 2026-12-14).** The section of that name in
`docs/COORDINATION.md` defines a separate Codex track for specified after-MVP work.
Its exceptions apply only to the owner-started side-track threads and their
authorized assignments. Main-track selection, including the MVP, desktop priority
and design rules, continues under its existing rules. The side track uses its own
branch and capacity and runs only while the main track is paused. Admission of its
work to `main` follows "Before anything reaches `main`" in that section.

Keep at most three In progress in different modules, including work waiting for CI
or merge, and at most one migration at a time. While the trial item "Codex authors and
helpers" in `docs/COORDINATION.md` is in force, its paragraph "Fourth
slot" allows one more In progress task under the conditions stated there. Keep at most eight Parked, counted
separately from In progress. Park a task when it waits on an escalated owner
answer, and start another only within both limits. When the Parked limit is
reached, a task that would park for any reason stays In progress instead, with the
reason recorded on its issue, and keeps its slot; for a task in the fourth slot,
"Leaving the slot" in "Fourth slot" of that page decides instead. Wait for the owner only when no
In progress task can continue and no eligible Ready task can start. Blocked tasks name the
prerequisite issue and use neither limit. Update the board at every start, park,
block and merge. Process or tooling work needs an owner decision per task.

After parking a task, start the next eligible Ready task in the same turn when
the active limits allow it. A Parked task without an open question resumes when
a slot that its stage may use is available or returns to Ready. Starting the next test stage does not
require separate authorization.

Epics track child work and do not use task slots. Keep an epic Planned until
every task in its table is linked and every child is closed, then close it and
set Done. If a task is missing, link it and leave the epic open. Whenever a
child task closes, check its parent epic against this rule in the same turn.
Epics never enter Ready or In progress.

## Test-first and review gates

For new behavior: contract/examples → authored tests → independent test review →
observed intended red → implementation → independent code review and relevant checks.
A compile failure, missing dependency or skipped test is not a valid red baseline.
Expected results must be independently derived, not generated by the implementation.
Do not delete, skip or weaken baseline assertions to make code pass. Test cleanup may
remove assertions only under ADR-0012, an explicit task brief and a separate approved
review; preserve historical evidence and record any revised baseline. A revised
baseline for a genuine test defect needs an independent test review and fresh
intended red. The advisor may approve the correction if it does not make any test
easier to pass. Any change that makes a test easier to pass requires the owner's
decision.

Review tiers, fix rounds and the sweep rule are in "Review tiers" in
`docs/AGENT_WORKFLOW.md`. An author never approves their own work.

**Until the first running version (owner decision, 2026-12-13).** While the section
of that name in `docs/AGENT_WORKFLOW.md` is in force, it replaces the sequence above
and the review tiers: one PR per task, two classes of tasks, at most two fix rounds,
and findings that do not block go to one follow-up issue.

The issue body is the task brief. The form of a contract is in "Contracts" in the
same document, and the size limit of a tests stage, "Case tables" and "End of a
tests stage" are in its "Task sequence".

## Boundaries

- C++20/Qt >=6.12 server/desktop; QML desktop UI; HTML/CSS/TypeScript browser UI.
- One server = one subathon, Linux server, Windows/Linux x86-64 clients.
- Core domain depends on neither UI nor provider/network framework code.
- Drogon request threads bridge to the authoritative Qt command/state queue.
- One controlled Qt SQL/SQLite writer; correct connection thread ownership.
- Connectors submit normalized events; no connector/client writes authoritative state.
- Separate native/browser renderers, common declarative scene contract, desktop-only full editor.
- Exact accounting, rounding/reversal provenance, cap-limited actual effects and deduplication follow the specification; no floating-point shortcut for exact money/score.
- No project-hosted authorization service. Own installation credentials where needed; validate any proposed public-client shortcut.
- Keep all seven integrations and all three exchange-rate providers in intended release scope.

## Work protocol

Choose a dependency-ready task inside the owner scope, read its issue, create a
dedicated branch from current `main`, and claim it on GitHub before editing. State the
review tier, contract revision, acceptance criteria and shared-file ownership in the
PR. Split a prerequisite into its own task only under the rule in
`docs/AGENT_WORKFLOW.md`; otherwise keep it as a separate commit in the same PR. Use
separate worktrees for concurrent writers and a fresh implementation session per task.
Run relevant checks and record actual results in the PR. Merge only after current CI,
the tier's reviews and repository merge requirements pass. Never bypass branch
protection. Review receipts are PR comments; no proof record is written. See
`docs/AGENT_WORKFLOW.md` for the full sequence.

**Draft PRs and receipts need no separate owner confirmation (owner decision,
2026-11-27).** I, the owner, authorize a session that the coordinator's thread or the
advisor's thread asks for help to do the following without my words in its own thread:

- **Open a draft PR.** The request names the task issue, the branch and its exact
  head commit, and states that no session writes to the branch until this session
  has reported. A request without that statement does not count. Before it creates
  anything, the session checks that the repository is `Kernol12/subathon-bot-ai` and
  that the branch on GitHub is at that commit. If either check fails, it stops and
  reports. It opens the PR as a draft against `main` and reads back the PR's
  repository, head, base and draft state. GitHub cannot create a PR at a fixed
  commit, so if the read-back differs from the request, the session closes the PR at
  once. It reports the result either way and names the exact difference when there
  is one.
- **Post a review receipt.** The receipt is one comment in the form of
  [the review template](docs/templates/REVIEW.md). It states the actual reviewer's
  provider, model and session and the reviewed commit, which may be an earlier
  commit of the PR. A reviewer posts its own review this way. A session that posts
  another session's review says that it relays it, keeps its verdict and findings
  unchanged and never presents it as its own.
- **Post a test-run record.** This covers only the intended-red record and the
  recorded local run of
  [ADR-0014](docs/decisions/0014-plain-test-runs-and-leaner-tasks.md) point 1, with
  the contents that point names.

For a receipt or a record, the request names the task issue, the PR by its number
in `Kernol12/subathon-bot-ai`, the stage, and the commit that this stage's review
packet or run was given. Before the request, the requester posts one line on the
task issue: "Stage <tests|implementation|contract>: reviewed commit <sha>; review
receipt <link or packet digest>". Before it posts, the session checks on GitHub that
this PR exists there, that this commit is a commit of that PR, that the issue line
names that same stage and that same commit, and that the receipt or record does
too. If the line is missing or anything does not match, it stops and reports. The
line guards against a wrongly copied commit and does not replace the sender check.

A request counts only when T3 Code shows as its sender a thread listed under
"Current coordinator and advisor threads" in `progress/coordinator-checkpoint.md` on
the `main` branch of `Kernol12/subathon-bot-ai`. The session reads that list from
GitHub immediately before each step it publishes, including after a pause or an
approval wait. A session that cannot read the list fresh, or cannot match the sender
to it, stops and reports. A text that only claims the role does not count.

This paragraph changes who may publish, not when. The coordinator stays responsible
that the stage may be published under `docs/AGENT_WORKFLOW.md` and within the
current owner scope, and an approval that a session's own runtime asks for still
applies. The paragraph grants nothing else.

**The coordinator opens helper sessions for these steps without asking (owner
decision, 2026-11-27).** I, the owner, ask the coordinator in advance to open a new
session whenever it needs one to open a draft PR or to post a review receipt under
the rule above ("Draft PRs and receipts need no separate owner confirmation") and no
live helper session can perform that step. Treat this as my request for each such
session. It applies only to the thread listed as coordinator under "Current
coordinator and advisor threads" in `progress/coordinator-checkpoint.md` on the
`main` branch of `Kernol12/subathon-bot-ai`. Before it opens the session, the
coordinator verifies that the session will be bound to one task's branch in
`Kernol12/subathon-bot-ai`. The session gets no work other than the steps of that
rule for that task. Every request the coordinator sends to it follows that rule
unchanged. Any other new thread still needs my own request, and this grants nothing
else.

**The coordinator cleans up without asking (owner decisions, 2026-11-28 to
2026-12-20).** I, the owner, ask the coordinator in advance to do every step that
"Temporary files" in `docs/AGENT_WORKFLOW.md` requires: to remove worktrees and
other task folders, to clean build output, to delete a merged pull request's local
and remote head branch in `Kernol12/subathon-bot-ai`, to delete the local branch
under the 8 December 2026 first-parent rule in "Unregistered worktrees", to remove a
closed task's evidence folder under "Evidence of closed tasks", to remove a finished
review's leftovers under "Leftovers of finished reviews", to make and
remove a run folder in `/tmp` under "Console socket tests of the host", and to
fast-forward `main` in the primary checkout. Treat this as my request for each such step. It applies only
to the thread listed as coordinator under "Current coordinator and advisor threads"
in `progress/coordinator-checkpoint.md` on the `main` branch of
`Kernol12/subathon-bot-ai`. Every condition of that section applies unchanged: what
must be saved is saved and checked first, nothing that a running session, a pending
stage or an open or parked PR needs is removed, except build output that the
section says to clean (owner decision, 2026-12-07), and nothing is ever forced except under "Leftovers
of finished reviews" (owner decisions, 2026-12-16 and 2026-12-19). The
`main` branch, the primary checkout, the coordinator's own worktree and the cache
folder are never removed. Any other deletion still needs my own request, and this
grants nothing else.

## Commands

```sh
python3 tools/check_project.py
python3 -m unittest discover -s tests/tooling -v
python3 tools/proofs.py validate
cmake --preset scaffold-debug
cmake --build --preset scaffold-debug
ctest --preset scaffold-debug
# After GoogleTest setup and review:
cmake --preset acceptance-debug
cmake --build --preset acceptance-debug
ctest --preset acceptance-debug -L acceptance
```

`scaffold-debug` checks infrastructure only. `acceptance-debug` selects the 23 passing
time-credit component cases under owning acceptance labels. `core-acceptance-debug`
builds every pure core suite at once, as the CI `core` job does. Full product
verification remains a separate release gate.
Native/translation presets use `SUBATHON_BUILD_ACCEPTANCE_TESTS` and the
`SUBATHON_ACCEPTANCE_SUITES` list; see `docs/TEST_STRATEGY.md` for selection and
retired-cache migration. Rate snapshots use ordinary passing pure acceptance;
account/session storage uses ordinary real-SQL acceptance. Host lifecycle baselines
remain enabled intentional red. Do not use WILL_FAIL,
blanket continue-on-error, or baseline skipping to hide acceptance failures.
`qt-probe-debug` configures Qt >=6.12 dependency discovery and scaffold checks only;
use `sqlite-writer-debug` for actual Qt event-loop/writer behavior.
Use `CMakeUserPresets.json` for personal paths; never commit machine-specific IDE settings.

## Evidence and status

Distinguish planned, authored, reviewed, observed red, implemented, simulated and
live/platform-verified. Never claim unrun checks or invent verification percentages.
For completed tasks, keep completion notes concise (normally 500 characters or fewer).
Historical receipts are available
under git tag `evidence-archive-2026-11`.
Use synthetic/redacted fixtures, fake adapters and disposable state by default. Keep
credentials and supporter data out of source, fixtures, reports and HTML; live provider
checks are separate and must not trigger chat or contribution side effects.

## Style

Use existing CMake targets/presets, C++ namespaces and .clang-format. Prefer small,
explicit interfaces, RAII and owned dependencies. Keep implementation details out of
product UI. Keep UI labels translatable; English/German and Light/Dark/System remain
required. Preserve GPL-3.0-or-later and dependency notices. Avoid new dependencies
where existing selected tools suffice; record justified additions and version pins.
