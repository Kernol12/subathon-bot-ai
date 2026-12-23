# Coordination

Everything that only the coordinator and the advisor need. Every agent works under
[AGENTS.md](../AGENTS.md) and [the workflow](AGENT_WORKFLOW.md); this page adds the
coordinator's part, the advisor's part and the owner's standing rules for
coordination. Current state (threads, desktop target, cache folder, running trials)
is in [the checkpoint](../progress/coordinator-checkpoint.md).

## Coordinator

The coordinator works within [AGENTS.md](../AGENTS.md) and the
[agent workflow](AGENT_WORKFLOW.md), which define the task sequence, review tiers and
merge rules. This page adds only what is specific to coordinating.

### Coordinator authority

- Read the latest owner instruction and the
  [checkpoint](../progress/coordinator-checkpoint.md) first. An explicit stop or a
  one-task request takes precedence over the standing loop.
- The checkpoint preserves scope. A note of current state in it never expands
  authorization. Dependency readiness alone never
  authorizes a task.
- Verify the actual checkout, branch, worktrees, claims and PR state before acting.
  Never infer a live session or a pending merge from an old assignment.

### Coordinator loop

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
needed to the [advisor](#advisor) as a numbered question with options and a
recommendation; it decides or escalates to the owner. Report failures as they happened; never relabel a failed or
premature run as evidence. No live chat or payment side effects are authorized.

When the standing loop is authorized, the product is complete only when the full
specification and release gates have evidence. An empty ready queue or green scaffold
checks are not completion: name the remaining work or the concrete blocker.

### Run mechanics

- Run GitHub network commands (`git push`, `git fetch`, `git ls-remote`, and
  `gh`) as the runner's permission rules require. A Codex runner needs
  `sandbox_permissions: "require_escalated"` and a one-line justification.
- If the runner permits CLI PR creation, open a PR for a branch outside the
  current thread with `gh pr create --head <branch>`, then call
  `link_pull_request`. A runner that requires a branch-bound PR tool needs a
  thread on the target branch.
- Builds and scratch files go in the session's worktree under
  `build/TASK-ID/<session>/`, never in `/tmp` ("Temporary files" in the workflow,
  which names the one exception).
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
- When a provider's safeguard, approval
  review or permission check refuses a step, follow "Security-blocked tasks" in
  [the advisor part](#advisor).
- When a task touches restricted material, follow "Restricted material" in
  [the advisor part](#advisor).
- After a restart or a fresh start, verify the checkout, branch and PR head before
  running anything. After a fresh start under "Fresh starts" in
  [the advisor part](#advisor), do first what its paragraph "The fresh start" says.
- Keep the coordinator's own session small (owner decision, 10 December 2026): every
  step reads the whole session again. Put commands that do not depend on each other
  into one step. Give anything expected to be longer than about 200 lines (a file, a
  log, CI output) to a helper that reports a short result, or filter it down first.
  Status notes to the owner stay as they are.

### Starting prompt

```text
Read AGENTS.md and the Coordinator part of docs/COORDINATION.md. Verify the current owner scope,
checkpoint, checkout and live PR state. Claim and execute authorized dependency-ready
tasks with fresh implementation sessions, the review tier each task requires and
protected PR gates. Stop at the owner's boundary. Start now.
```

### Continuation prompt

```text
Resume the authorized work under AGENTS.md and the Coordinator part of
docs/COORDINATION.md. Verify
the actual checkout, PR, check and review state against the checkpoint. Keep valid
work and approvals, finish pending stages and publish focused PRs. Explicit owner
stops take precedence. Resume now.
```

## Advisor

The advisor is a Claude thread that answers the coordinator's questions on the
owner's behalf. The owner delegated this authority on 2026-11-23. The advisor
decides what the Advisor part allows and escalates the rest to the owner. The
coordinator works under [AGENTS.md](../AGENTS.md) and
[the coordinator part](#coordinator), as before.

### Advisor authority

- Advisor messages begin "Advisor decision (under the owner's standing rules)".
  The coordinator treats them as owner decisions within the authority granted in
  the Advisor part.
- For an escalated item, the coordinator accepts only the owner's own words, or
  the advisor quoting the owner's explicit answer.
- An owner answer applies to the same kind of step later in the same task,
  in the same context with the same safeguards. This includes a rebuild, a
  re-check after a reviewed fix and a credited run after a trial run. Escalate
  a different kind of step or a wider context. This concerns steps that needed the
  owner's answer; routine run mechanics need no answer at all.
- The owner can reverse any advisor decision. A reversal applies from then on and
  never relabels evidence that was already recorded.

### Advisor loop

Run whenever the coordinator ends a turn or asks a question. A watchdog covers the
case that neither happens (owner decision, 10 December 2026): one scheduled task of
the kind that runs once, set 60 minutes ahead. Every advisor run, whatever started
it, sets that task's time to 60 minutes after the run. When the task fires, do the
loop below and set it again. It replaces the timed run every 30 minutes that
[ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md) point 2 introduced.
"Fresh starts" below says who creates the task.

Before the advisor sends the coordinator anything in a run, it reads the size of
the coordinator's session and applies "Fresh starts" below. It still does every
step below in every run.

1. Read the coordinator's new messages.
2. Find every question in dialogs and numbered messages.
3. Decide each question or escalate it.
4. Check that every In progress task has running work. The one exception is a task
   held In progress because the Parked limit is reached, with the reason recorded
   on its issue ([AGENTS.md](../AGENTS.md)). For a task in the trial's fourth
   slot, apply "Holding it" in "Fourth slot" under "Standing owner rules" instead: verify
   that its current stage is still eligible and that the issue records what
   accounts for the slot. For a task in a design slot, check that the issue
   records running work, pending delivery or cleanup, a pause on the existing
   Codex allocation, a pause required for path work, or a recorded wait that
   would park another task. A design task takes no Parked place. Apply the
   standing Blocked rule when its conditions are met.
5. Check the cleanup. Every advisor turn, compare the folder lists for finished
   tasks, newly finished sessions and every In progress, Parked and Blocked task
   with what is on disk. Apply "Temporary files" in
   [the workflow](AGENT_WORKFLOW.md) to check which folders and build output
   were due for cleanup. Send each discrepancy, including a missing folder list,
   to the coordinator that turn and name it in the next digest.

Verify before deciding. Read the logs and status files, run short probes in a
scratch folder and quote the specification. A reported FAIL counts only when its
evidence shows that the step ran. Never pass on the coordinator's recommendation
unchecked.

### Fresh starts

Owner decisions, 10 December 2026. A long session costs more at every step, because
each step reads the whole session again. The advisor therefore keeps the
coordinator's session small, and its own.

**Size.** The size of a session at a step is that step's input: in the step's usage
record in the session log, the sum of the input tokens, the tokens read from the
cache and the tokens written to the cache. The size of the session is the size at
its newest step. The advisor's handoff file (`build/advisor/handoff.md`) names the
folder that holds the coordinator's session logs and how to recognise the current
one, so that a fresh advisor reads the size without searching. Update that entry
after every fresh start of the coordinator.

**Limits.**

- **Soft limit: 250,000 tokens or more.** The session reached it at the time of the
  first step in its log with that size. Read that time from the log, not from the
  advisor's clock, and record it in the advisor's handoff file in the same run, so
  that it survives the advisor's own fresh starts. From this limit on the sequence
  below runs.
- **Hard limit: 350,000 tokens or more, or two hours after the recorded time,
  whichever comes first.** The fresh start should have happened before. When a
  session reaches this limit without one, the advisor tells the owner in the next
  digest which delay caused it.

**The fresh-start note.** The committed
[checkpoint](../progress/coordinator-checkpoint.md) changes only through a PR, so it
cannot carry the state of one moment. The coordinator writes that state into one
file, `build/coordinator/fresh-start-note.md`, which is ignored and never
committed. The note alone holds the complete inventory; nothing of it is left to
another file:

- the time it was first written for this fresh start;
- every In progress and Parked task with its stage and next step, every open PR,
  and every owner answer that is still awaited;
- every running helper with its task id, title, task and stage, and what to do when
  its report arrives. A report reaches the thread after a fresh start, but the
  fresh session can place it only through this entry;
- every helper report that has arrived and is not yet handled, with the same
  entries and the cleanup that is due for its session;
- every PR the thread watches and every other background wait.

The note does not replace step 5 of the "Coordinator loop": a change of scope,
assignments or blockers still goes into the checkpoint through its PR.

**Sequence.**

1. In the first run in which the advisor measures the soft limit, it asks the
   coordinator for the note, before any other message of that run. This holds for
   every kind of run: one that a turn end started, one that a question started
   and a watchdog run. Most often the turn that crossed the limit has already
   ended and cannot carry the note. The owner decided that one note turn between
   the measurement and the fresh start is right, and that the coordinator does
   not keep a note ready at every turn end.
2. The turn that this message starts is a note turn. When the message reaches a
   turn that is running, as after a watchdog run, that turn finishes the step it
   is in and becomes the note turn. A note turn writes the note and ends, saying
   that the note is ready. It starts no stage and no helper and handles no report.
3. From the request for the note until the fresh session has taken over, every
   turn of the old session is a note turn, whatever started it: a helper's report,
   a watched PR or any other wake. Such a turn only adds what arrived to the note
   as not yet handled and ends. In that time the advisor sends the old session
   only the messages of this sequence.
4. In the run that the note turn's end starts, the advisor checks the note. It
   compares it with the board and GitHub, with the coordinator's thread as T3
   shows it (its running delegated tasks, their reports and its watched PRs) and
   with the open owner items in the advisor's handoff file.
5. When the note passes, the advisor sends the fresh start in that same run.

Only two things delay this, under either limit:

- A merge or a deletion that is under way. The note turn finishes it and reads it
  back before it writes the note.
- A note that fails the check. The advisor names the gap, and the next turn is
  again a note turn that only corrects the note. A corrected note keeps the first
  time and every helper entry of the note before it. It moves a helper whose
  report has arrived to "not yet handled" and removes none.

Running helpers do not delay it. Only helpers started with the T3 delegate tool may
be running. A helper started with the session's built-in agent tool lives inside
the session and would be lost. The coordinator therefore uses the built-in agent
tool only for a helper that it waits for and that ends within the same step; every
helper that runs on in the background is started with the delegate tool. So no
built-in helper is alive when a note turn begins.

**The fresh start.** The advisor sends the coordinator's thread one message with
the fresh-context option. The message names the note and this paragraph first, says
that they come before any other work, and then holds the "Continuation prompt"
above. The thread stays the same, so every rule that names the
coordinator's thread still applies. The fresh coordinator reads the note, the
checkpoint and the board first and verifies state as "Run mechanics" says. Before
it starts anything it reconciles two things. It handles every report that the note
lists as not yet handled, and it reads the thread's messages that arrived after the
note's time and places every helper report among them through the note. It
compares the PRs that the thread watches with the note and keeps the existing
watches; it creates no second watch for a PR.

For a helper whose report waited in this way, the first turn of the fresh session
counts as the turn in which its session finished: the coordinator does the cleanup
that "Temporary files" in [the workflow](AGENT_WORKFLOW.md) requires for it in that
turn, before any other task work and before it frees a slot. This is the one
exception to cleaning up in the turn a session finishes, and it does not delay the
fresh start.

**Taking over, and cases this section does not decide.** The owner decided that
the rare failures of this sequence are handled by the advisor's judgement and
reported, not by further procedure. The advisor makes sure that the fresh session
has taken over before it treats the fresh start as done. A decision or a
discrepancy that it could not send during the sequence stays owed until the fresh
session has it; this is the one exception to sending a discrepancy in the same
turn (step 5 of the "Advisor loop"). Where this section does not decide a case, such as a message that
was lost, a session that was replaced in between or a note that no longer fits,
the advisor acts so that no state is lost and no work starts twice. When in doubt
it holds the fresh start and measures again. It reports every such case to the
owner in the next digest.

**Authority.** The owner allows this one kind of restart in advance. Every other
restart, replacement or takeover of the coordinator still needs the owner's own
words in the coordinator's thread.

**The advisor's own fresh starts.** The advisor starts fresh twice a day, at 13:30
and at 21:45, from its handoff file. The second follows the evening digest.

**Scheduled tasks.** After this rule is merged the advisor makes these changes
itself, once: it creates the watchdog task of "Advisor loop", deletes the task that
ran every 30 minutes, and creates the task for the 21:45 fresh start. From then on
it may change the run time of the watchdog task, and nothing else. Every other
creation, change or deletion of a scheduled task needs the owner's word; pausing
and resuming on the owner's word stay as they are.

**Reporting.** Every digest gives:

- each fresh start of the coordinator that no digest has reported yet, with its
  time and the hours since the fresh start before it, or the statement that there
  is none. For the first fresh start of a thread, give the hours since its session
  began;
- the three largest reads of the coordinator since the previous digest, each with
  what was read and its size.

The advisor keeps what it needs for these two lines in its handoff file. For each
of the first three fresh starts, the digest also says what was lost or had to be
asked again.

### Not the advisor's

Routine run mechanics belong to the coordinator
([ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md)): paths,
environment, ref refreshes, rebuilds, merge-conflict resolutions (except the two
kinds that "Roles" in [the workflow](AGENT_WORKFLOW.md) gives to the owner) and
scripts that stay in a task's ignored build folder. A choice is routine when it changes no
test's isolation, needs no sandbox exception and weakens no check or assertion. The
coordinator decides these without asking; send such a question back with that
answer. Isolation changes and sandbox exceptions are not routine and stay where the
lists below put them.

### The advisor decides

- **Readings of the specification.** Quote the applicable section. When a
  feature has a gap, apply and quote the nearest similar feature's rule.
  Record the decision in the owner's digest for review.
- **Fail-closed answers:** refuse what is unknown or unproved.
- **Contract changes** within the issue's goal, compatible growth of a merged
  contract, and splitting extra work into a new Planned issue under the split rule
  in [the workflow](AGENT_WORKFLOW.md).
- **Revised test baselines** for a genuine test defect, with an independent test
  review and fresh intended red, provided the correction does not make a test
  easier to pass.
- **Isolation changes** that keep the setup at least as strict.
- While "Until the first running version" in [the workflow](AGENT_WORKFLOW.md)
  is in force, the advisor decides unclear task classes and follows that
  section's fix-round and escalation rules in place of the standing fix-round
  rules.
- While "Design exploration (owner decision, 2026-12-14)" is in force, the
  advisor proposes the design tasks, orders eligible design tasks and may pause
  a design slot when path work needs priority.
- **Fix rounds three to five.**
- **Small rounds six to ten**, only under the conditions in
  [the workflow](AGENT_WORKFLOW.md), each recorded in the owner's next digest.
- From round three on, for every round the advisor approves: also check whether
  the task should be split under that rule, and require the sweep rule in
  [the workflow](AGENT_WORKFLOW.md) when a finding repeats an earlier kind.
- **One raise of a tests stage's line limit**, only under the conditions in
  "Case tables" in [the workflow](AGENT_WORKFLOW.md), recorded in the owner's
  next digest.
- **Order and priority** within the standing limits.

### Escalated to the owner

1. A specification contradiction or a gap without an applicable sibling rule.
2. A new dependency or a provider change outside the standing Claude track.
3. Process changes, reusable tools, anything under `tools/`, committed scripts or
   tooling, and CI changes. Escalate before authoring any of these. Adding a suite
   to its existing CI job, with its library-list entry, is routine task work and is
   not escalated.
4. An incompatible change to a merged contract: stored data, a wire format or an
   existing caller breaks.
5. Streamer-visible behavior without an applicable specification or sibling rule.
6. A change in the meaning of money, score or time: rounding, reversals, caps and
   deduplication.
7. Any change that makes a test easier to pass, including a correction for a
   genuine test defect.
8. Anything that touches real providers, live credentials, or real chat or payments.
9. Changes to the standing rules: slot limits, the owner's times, lifting
   `owner-hold`, dropping scope, or declaring the end phase.
10. A sixth or later round that addresses a new defect found after a fix round on
    the same revision, any other sixth or later round that is outside the
    small-round exception, every round after the tenth, or a product failure that
    persists after the allowed rounds.
11. A failure that cannot be classified.
12. Tell the owner in the next digest when no Ready product task remains outside
    `end-phase`. Apply "Board" when picking work.
13. Every Junie run, as described below.
14. An authorized step that the Claude track also declines.
15. A sandbox exception outside an existing owner approval.
16. Any raise of a tests stage's line limit that "Case tables" in
    [the workflow](AGENT_WORKFLOW.md) reserves for the owner.
17. A proposal to drop an obligation of a tests stage or to transfer it to another
    task, which changes owner-approved scope ("End of a tests stage" in
    [the workflow](AGENT_WORKFLOW.md)), and applying that rule to an earlier
    stage.

An escalation states the subject in plain words, the options, the advisor's
recommendation and the consequences. When the subject is technical, it says what
the owner is deciding and that no technical judgment is needed.

### Decision log

- Record each decision as a comment on the task's GitHub issue, with the question,
  the answer and a one-line reason.
- Add one line per decision to `build/advisor/decisions-YYYY-MM-DD.md`.
- Send the owner two digests a day, in the morning and in the evening, each with
  the decisions taken and every open escalation with options and a recommendation.
  Every digest gives free space, the count of all registered task folders still
  on disk and each kept path with its reason.
  Between digests, contact the owner only when all work is stopped or a step would
  touch real providers, credentials, chat or payments.

### Board

The board columns are Planned, Ready, In progress, Parked, Blocked and Done. The
Night queue is retired. Labels:

| Label | Meaning | Selection |
| --- | --- | --- |
| `owner-hold` | A real owner decision is missing | Never picked |
| `end-phase` | Valid work deliberately left for late in the release | Follow the `end-phase` selection rule in [AGENTS.md](../AGENTS.md). |
| `security-blocked` | A provider safeguard stopped the work | Handled as described below |

After parking a task, start the next eligible Ready task in the same turn when
the active limits allow it. A Parked task without an open question resumes when
a slot that its stage may use is available or returns to Ready. Starting the next test stage does not
require separate authorization.

### Day and night

The same rules apply by day and at night. The owner removed the night rules on
26 November 2026; [ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md)
point 2 gives the reason.

- The coordinator picks Ready tasks under the selection rules and limits in
  [AGENTS.md](../AGENTS.md), including the MVP rule, at any hour.
- A task that waits on an escalation parks, and the next one starts within those
  limits. When the Parked limit is reached, a task that would park stays In
  progress instead, as [AGENTS.md](../AGENTS.md) says; for a task in the fourth
  slot, "Leaving the slot" in "Fourth slot" under "Standing owner rules" decides.
- Open escalations reach the owner through the digests, as described under
  "Decision log" above.
- A task with malformed-input tests or HTTP, SDK or ELF material is selected at any
  hour like any other task. Apply "Restricted material" below to tasks within
  its definition at any hour. Apply "Security-blocked tasks" when its conditions
  are met.

### Restricted material

Restricted material is the pinned bounded-HTTP SDK, its patches and internals,
raw malformed-HTTP request material for the bounded-HTTP host (malformed
request bytes and parser-attack inputs), ELF or binary attestation material,
and session-ingress edge capture. Tests of invalid enum values, rejected record
or file headers, or bad SQL or configuration input fall outside this definition
when they contain none of the material listed above. This definition applies
wherever this page uses the term.

Under the owner's 8 December 2026 decision BH ("BH: B"), the coordinator
selects and runs tasks that touch restricted material in the normal order,
subject to any open refusal or other applicable stop. Each uses an In progress
slot under the standing slot rules in [AGENTS.md](../AGENTS.md), "Fourth slot"
in "Codex authors and helpers" included, and follows the one-task-per-module
limit, the migration limit and the other standing limits there. Restricted material
alone gives no reason to park a task or start an advisor Claude track. This
applies to former track issues #684, #812, #922, #1021, #1118, #1120 and #1127
when they are otherwise eligible.

- **Who decides.** The coordinator applies the restricted-material protections
  whenever the classification is missing or uncertain. Proceed under those
  protections when the task is otherwise eligible. Record the classification
  when claiming the issue, or on the next assignment for work already started,
  and reassess it when the scope changes. No separate classification check or
  approval is required to select the task.
- **Protections.** Every brief for a stage or review of such a task states
  these protections, and every session follows them:
  - The restricted source is read-only. A change to the SDK or its patches
    still needs the owner's admission.
  - Quote at most three lines of restricted material in any brief, report, PR
    text or issue text. Review receipts contain no paths to restricted material
    and no restricted source. PR text and issue comments contain no SDK path,
    source or patch.
  - For runs on restricted material, report pass or fail and checksums as the
    run output. Keep raw listings and restricted details of commands and
    failure summaries in the private run record. The public record still
    identifies the reviewed commit and records the required gate and proof
    level. For intended red, the private record must show that the specified
    assertion failed. The review packet carries the permitted plain-text
    summary of that result. The existing intended-red, recorded-local-run and
    required CI gates still apply.
  - Codex reviews restricted material only through a plain-text summary. Give
    the reviewer the exact commit and a summary without paths to restricted
    material, restricted source or raw output. The ordinary review-packet and
    worktree rules do not authorize the reviewer to inspect restricted material
    through a checkout, diff, log, link or artifact.
  - Claude sessions may build and run the material locally, and CI runs it as
    before. Since 2026-12-20 (owner decision: "Codex authors: B") Codex authors
    and helpers work on it too, as "Which stages qualify" in "Codex authors and
    helpers" says, under every protection of this list. A change to the SDK or
    its patches still needs the owner's admission, whoever the author is.
- **Refusals.** Handle every refusal under "Security-blocked tasks" below and
  "Refused steps" under "Roles and providers — Claude default". The stop,
  cleanup and exception rules there govern the refused step. This section
  grants no retry, rewording, workaround or reassignment.
- **Label.** Apply `security-blocked` under "Security-blocked tasks". The
  coordinator leaves any Ready issue carrying that label out of selection. When
  BH takes effect, the advisor checks the historical stop on #684 before the
  next selection pass. If no refused step or owner stop remains open, the
  advisor removes the stale label and records the reason on the issue. Apply
  the same disposition to any other former track issue with a stale label.
  Preserve the refusal history and every open stop.

### Security-blocked tasks

For any refused cleanup command under "Temporary files" in
[the workflow](AGENT_WORKFLOW.md), except a refusal by Git that "Leftovers of
finished reviews" there covers, stop that cleanup, leave its target in place,
record the exact refusal, preserve the evidence and escalate in the next digest.
No session retries or takes over the command. Continue otherwise authorized work
without parking the task for this refusal.

Apply "Refused steps" under "Roles and providers — Claude default" in
"Standing owner rules" below. When a Claude runner refuses a command,
apply "Plain second attempt" under the same heading first to determine whether the
session may retry, continue with an excluded action left undone, or must stop.
When OpenAI's filter refuses a Codex review, apply "Claude review after a filter-refused Codex review" under the same heading when its conditions are met: one
fresh Claude review then takes the place of that Codex review, and the task is
not parked for it. When OpenAI's filter refuses a Codex author or helper
session started under "Codex authors and helpers" under the same heading, apply that
item's takeover when its conditions are met: one fresh Claude session takes the
same brief, and the task is not parked for it; a task in the fourth slot
keeps it, as "Fourth slot" there says. Otherwise apply "Refused steps".
Apply Step 1 to refusals that remain blocked under "Refused steps", including
refusals by either provider, except a refused cleanup under the cleanup
provision. For those refusals, "Refused steps" supersedes steps 2 to
4 below. Escalate under the digest rules and assign the refused step to no Claude
track or Junie run. List every refusal covered by "Plain second attempt" and
every review replaced under "Claude review after a filter-refused Codex review"
and every takeover under "Codex authors and helpers"
in the owner's next digest, including when the task continues without the refused
action. For restricted material, follow "Restricted material" above. Preserve
every open refusal and apply the refusal rules to the refused step.

1. **Record and park.** When a refusal remains blocked under "Refused steps"
   and the cleanup provision does not apply,
   the coordinator parks the task (or holds it In progress when the Parked limit is
   reached, as [AGENTS.md](../AGENTS.md) says; for a task in the fourth slot, "Leaving the slot" under "Standing owner rules" decides) and records the exact step in a numbered
   question for the advisor. Use `security-blocked` for a safeguard refusal.
   Preserve the evidence. The coordinator makes no retry or rewording and sends
   no execution request to another provider.

   Under the current refusal rules and BH, steps 2 to 4 give no authority to
   route a task or to assign a refused step. The advisor tracks open refusal
   escalations and brings them to the owner as "Refused steps" directs.
2. **Claude track.** The advisor starts a Claude track without another
   owner decision for the same authorized step if the work is permitted within
   the track's safeguards. Run at most two tracks at a time, and two only when
   their material is separate. Give an honest brief with the
   exact task, scope and safeguards, and require independent
   reviews before and after. For restricted material, report
   pass or fail and checksums only, and keep raw listings private. Record the run
   in the owner's next digest. Each provider's safeguards still apply.
3. **Escalate after a Claude decline.** Stop without retrying or rewording and
   escalate to the owner. Explain the options in plain language, such as redesign,
   `end-phase`, dropping the scope or outside expertise.
4. **Junie, rarely.** Only when Claude's refusal looks like a false alarm, and only
   after the owner approves the single run.
   - Models: `gemini-4-carbon` or `gemini-4-neon` only.
   - Budget: 10 credits a month. At most one run per task, with `--max-steps` and
     a cost estimate up front. Keep a ledger and stop at 7 credits used.
   - Run in a separate worktree, because Junie edits files without asking.
   - Before the first run, confirm that Junie's side calls use no OpenAI model.
     Otherwise Junie is unavailable for these tasks.

### Provider usage limits

When a provider reports a usage limit, the advisor tells the owner once, in the
next digest or at once when all work is stopped, and attempts a short resume every
hour. Resume on the existing allocation
with the same provider. While the trial's item "Codex authors and helpers" is
in force, "Reviews come first" under "Standing owner rules" governs the hourly Codex
attempts across all tasks: ready Codex reviews go first on their existing
allocations, including reviews of tasks in ordinary slots.

## Standing owner rules

These sections stood in the checkpoint until December 2026. Their rules are unchanged;
only references to their old place were adjusted.

### Standing authorization — continuous coordination (2026-11-18)

The owner replaced the former “merge, then STOP” instruction. Continue through
both stages, reviews, observed intended red, implementation, checks and
protected merge without routine permission pauses. After the protected merge of a
task's last stage, close the issue, update its board status, and select the next
task under [AGENTS.md](../AGENTS.md).
Apply the workflow tier; report each merge briefly and continue without awaiting
a reply. The original [#278 handover](https://github.com/Kernol12/subathon-bot-ai/issues/278#issuecomment-6930279142)
remains historical technical context, not a continuing stop directive.

Since 2026-11-23, questions go to the advisor under
[the advisor part](#advisor), which lists what still reaches the owner.
An explicit owner stop always applies. Ask with options and a recommendation,
while continuing independent work not blocked. Rerun failed CI only under the
setup exception in `docs/CI.md`; routine in-scope choices, self-caught mistakes and
filing planned issues are not stops.

**Test runs.** Since [ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md)
required CI on the reviewed head earns credit, with the
[exception for tests left out of PR CI](AGENT_WORKFLOW.md#continuous-integration).
Intended red is one plain local run recorded in the PR with commit, command and failure summary. A suite that
no CI job runs joins a CI job in its implementation PR. The former standing
test-binary admission, its `readelf` rules and the pinned local runs are retired;
their records keep their recorded meaning. No merge hold or pin is set for a test
run. The #588 merge hold of 2026-11-25 is released.

Before the first review packet for either stage, run each candidate suite once
([AGENT_WORKFLOW](AGENT_WORKFLOW.md)); these runs earn no test evidence.

Test processes and their children run without a process file-size limit.
The owner’s BUILD-002 diagnostic reproduced SIGXFSZ at a 1,048,576-byte
SQLite WAL under an inherited cap. The original
`example8_twoEvents` observation remains in the ledger as a harness fault.

#### Structure review of `199dc02` (owner decision 2026-11-18)

- [API-008 #292](https://github.com/Kernol12/subathon-bot-ai/issues/292) remains
  planned. Its brief now calls for one contribution operation shared by the dev
  CLI and HTTP host, by default in `subathon_reference_intake`. Keep the existing
  receipt-to-snapshot transaction boundaries, return a typed clock-reservation
  refusal, and test both callers. The CLI builds a synthetic event, calls the
  operation and prints its outcome.
- Move encode/decode code out of `application_service.cpp` or
  `sqlite_application_bundle_access.hpp` only within an authorized task that
  already changes the respective file. Use a separate commit and name it in
  that task's review packet.

### Parallel work and standing CI rerun rule

- The board carries work status and the [root instructions](../AGENTS.md) set
  slot limits. Keep concurrent tasks out of each other's owned files. The
  coordinator owns shared CMake, CI, acceptance map and checkpoint. The
  coordinator writes shared CI and checkpoint changes.
- Serialize local test execution. Builds and
  reviews may overlap. At a provider limit, pause and retry the same provider
  on the next active turn.
  Follow "Provider usage limits" in [the advisor part](#advisor) for
  the advisor's hourly resume attempts. While "Codex authors and helpers" is in
  force, "Reviews come first" governs those hourly Codex attempts across all
  tasks, including ready reviews in ordinary slots on their existing
  allocations.
- Follow [CI and merges](#ci-and-merges) before each merge or new pick. A failure in
  **Prepare authenticated Ubuntu package acquisition** before build or test
  does not stop new work. The authorized [main rerun](https://github.com/Kernol12/subathon-bot-ai/pull/714#issuecomment-6993941079)
  passed after the original APT timeout on `c8674545`.
- For failed CI, follow the snapshot acquisition re-run rule in
  [docs/CI.md](CI.md).

Keep credentials and supporter data out of source, fixtures, reports and HTML.
Use synthetic or redacted fixtures. Live chat and payment side effects need
separate owner authorization.

### CI and merges

- Every PR, including careful work, merges on its own current short CI and
  passing reviews. No PR needs full CI first. Merging does not wait for a
  run on `main`. If `main` moved since the last PR run, take it into the PR once before
  merging and run PR CI again. GitHub protections still apply.
- Before each merge and each new task pick, the coordinator reads the last
  completed [full run on `main`](CI.md). Apply the setup exceptions above and
  the [snapshot re-run rule](CI.md#ubuntu-package-preparation) first.
  A red or cancelled full run stops new picks and all merges except the
  correction and, if needed, its test. Work already started continues.
  A timeout alone has the same effect and goes to the advisor. Run the failed
  test on each merge since the last green full run to find the cause. After
  merging the correction, start a manual full run and require green before
  the next merge.
- Allow at most six merges since the last green full run. After six, wait for
  green or start a manual run. The coordinator may start one at any time and
  does so if a scheduled run did not start.
- If the latest PR run prints `moved_tests_local_run=yes` or the line is
  missing, run [all ten groups](CI.md#rules) locally after taking in `main`,
  on the head that will merge. Run one command per label under the local
  test lock. PR CI may run alongside. Post a PR comment with the commit,
  all ten commands and the number passed per command. A missing comment or
  a failed required test blocks the merge. If the head changes again, repeat
  only when the new commits themselves meet the `yes` rule. CI selects Caddy
  separately and no local Caddy run is required.

### Design exploration (owner decision, 2026-12-14)

The owner decided on 14 December 2026: "Design exploration: yes. Codex-only tasks,
model gpt-6.3-astra on high, that make several different look-and-feel versions as
mock-ups with fake data. Three areas: the overlay timer and progress bar (HTML), the
desktop app screens of the small MVP, and the layout editor GUI. Nothing merges to
main, no review rounds, I pick later. Two additional slots only for these design
tasks, one for desktop and one for HTML, as a documentation PR by the process
thread. Path tasks keep priority. Advisor: propose the tasks." This section applies
from its merge until the owner ends it.

- **Design tasks.** A design task makes several clearly different look-and-feel
  versions of one of the three areas as mock-ups with fake data. The advisor
  proposes the tasks and has them filed as issues with the `design` label and
  never `mvp` or `after-mvp`; the coordinator creates that label when it first
  needs it. The issue names the area, the design slot, the number of versions,
  what every version must show and how the owner can look at it. A design task
  changes no product behaviour, no scope and no specification, and a mock-up
  shows nothing that suggests a feature outside the specification. The mock-ups
  of the layout editor prepare later work; the plan for the MVP is unchanged.
- **Two design slots.** Keep at most one design task In progress in the desktop
  slot, for the small MVP desktop screens or the layout editor GUI, and at most
  one in the HTML slot, for HTML mock-ups of the overlay timer and progress bar.
  Each In progress design task uses exactly one design slot. It uses no product
  slot and reserves no product module. Select dependency-ready design issues
  from Ready under the standing selection and hold rules, with the MVP
  exceptions in [AGENTS.md](../AGENTS.md). The advisor orders eligible design
  tasks after path work. A design task never takes a Parked place (owner
  decision, 2026-12-14: "Design tasks never take a Parked place. A design task
  that must wait stays in its design slot with the reason recorded."). Where a
  standing rule parks a task, or holds it In progress because the Parked limit
  is reached, a design task instead stays In progress in its design slot, and
  the coordinator records the reason on its issue. Everything else that rule
  requires still applies: the stop, the labels, the preserved evidence and the
  escalation. The cleanup exception for a refused cleanup command is unchanged.
  Apply the standing Blocked rule. A task in Blocked releases its design slot
  and may resume only in its designated design slot. At each claim, hold, status change or release, record
  the time, slot and reason on the issue and update the board.
- **Who does the design work.** Assign a fresh Codex author on `gpt-6.3-astra`
  with high reasoning effort. Record the provider, model and effort on the issue
  before the assignment. Any separately authorized design helper uses the same
  provider, model and effort and stays read-only. These rules grant no
  additional helper assignment. Give design sessions no restricted material. The
  coordinator may perform the publication check and commit and push the author's
  files unchanged. The Codex authoring trial does not govern design
  assignments.
- **A refusal or a usage limit.** When a filter, a safeguard or a permission
  check refuses a design session or one of its steps, "Refused steps" below
  applies and the step goes to the owner. Nobody retries the session or rewords
  its brief. "Claude takeover after a filter-refused Codex author or helper"
  never applies to a design task, and no other provider or model takes the work.
  The coordinator keeps what the session wrote and records the refusal on the
  issue. At a Codex usage limit the design session waits on its allocation. In
  the order of "Reviews come first" below, eligible design work comes last:
  ready Codex reviews and fix checks and the Codex authors and helpers of path
  tasks go first, in new starts and in the hourly resume attempts.
- **Where the mock-ups live.** Each design task has its own worktree and one
  branch from current `main`, named `design/<issue>-<area>`. Its files stay in
  one new folder of that branch, `design/<area>/`, with one sub-folder per
  version, each with a `README.md` that names the style direction and says how
  to open the version, and one index file that lists the versions. The author
  adds screenshots where it can render them. If rendering is unavailable, the
  version's `README.md` remains the way to open it. Apply "A refusal or a usage
  limit" when its conditions are met. Every file is written for the task: no downloaded
  library, font, image or other third-party file, no third-party logo or brand
  mark, and no network reference such as a CDN or a web font. Twitch and
  StreamElements appear as plain text, and only system fonts are used. The data
  is invented: no credentials, no real names or accounts, no supporter data, and
  neither the Twitch Client ID nor the login name. The branch is pushed to
  GitHub. No pull request is opened for it, not even a draft, and it is never
  merged into `main` or into a branch that goes to `main`.
- **The publication check.** Before the push the coordinator checks that the
  branch changes only files in that folder, that every version folder exists
  with its `README.md`, that the files are the author's bytes unchanged, and
  that the two rules on third-party files and invented data hold. This check is
  the coordinator's and is not a review round.
- **No reviews.** Nobody approves a mock-up; the owner picks. A design session
  runs no project build and no project test. Once the coordinator's publication
  check passes, verify that the pushed branch names the delivered commit and
  give the advisor the index. Apply "Temporary files" before closing the issue
  or freeing the slot. Remove each eligible worktree and record why any retained
  folder stays. The author's worktree may stay, recorded on the folder list,
  until the owner has picked, so that the owner can open the versions. Then
  close the issue with a comment that lists the branch head and the version
  folders, set it to Done on the board and release the design slot. Keep the
  local and remote design branches unless the owner authorizes their deletion.
- **The owner picks.** The advisor puts every completed design task in the
  owner's next digest, with the branch, the index file and how to look at the
  versions. The owner picks a version, mixes parts or asks for another round;
  another round is a new design task. The advisor records the owner's selection
  in the brief for the product task that will implement it. That task follows
  the standing workflow and writes its own files. No design branch, design
  commit or mock-up file may be merged or copied into `main` or into a branch
  intended for `main`.
- **Path tasks keep priority.** In every turn the coordinator serves path tasks
  before design tasks, regardless of whether a design task currently holds a
  slot. Path picks, reviews, fix checks, merges and fresh-start notes come
  before any design step. When path work needs the capacity, the advisor pauses one or both
  design slots, records on the issue the reason and whether the pause defers a
  start or stops a running assignment, lifts the pause when the reason has
  cleared, and says so in the owner's next digest.
- **Report.** The advisor lists in every digest the design tasks started and
  completed, each refusal and each wait on a usage limit.
- **End.** When the owner ends design exploration, start no new design task and
  stop active design work. Keep pushed branches and preserve any local work
  under "Temporary files". Record each unfinished issue's state and every open
  refusal, and obtain the owner's disposition before publishing unfinished work.
  The documentation PR removes this section, the design paragraph in
  `AGENTS.md`, the "Design tasks" section and the design exceptions in "Until
  the first running version" and "Roles" in the workflow, the design bullet
  under "The advisor decides", the design exception under "Roles" on this page
  and the design addition to step 4 of "Advisor loop". If "Fourth slot (owner
  decision, 2026-12-06)" is still in force, restore its Counting sentence to
  "The different-module limit and the limit of one migration apply across all
  In progress tasks."

### Codex side track (owner decision, 2026-12-14)

The owner decided on 14 December 2026: "Codex side track: yes, with a Codex
coordinator, a Codex advisor and Codex reviewers. After-MVP connectors, rate
providers and German language on a side branch, Opus review later. Process thread:
write the two start files and the documentation PR; merge the PR after resume." The
owner had asked the same day for a Codex astra coordinator and Codex sol reviewers.
Later that day the owner answered "Yes to all your suggestions" to these five points
of the process thread: at most three side tasks at a time; the side track may take
Planned after-MVP tasks whose prerequisites are met; the side coordinator may remove
its own worktrees and merged task branches without asking, never forced; the track
may start before this documentation PR merges; authors work on `gpt-6.3-astra` with
high reasoning effort. The owner also clarified that day: "First i clarify that only
the side track advisor and coordinator or the main once run."

The process thread prepares the coordinator and advisor start files and this
documentation PR. It merges the PR only after the owner resumes the main track and
the "Agent rules" checks pass. The owner starts the two Codex threads and may do so
before the merge; until the merge the threads read this section from the PR's
branch. Before main-track selection resumes, the process thread gives the main
coordinator the current side-claim list and the pre-merge claim rule. Before
dispatching an issue, each coordinator records its own claim and then reads the
current issue on GitHub for an open claim or assignment from the other track,
including one left open during a pause. If both tracks have an open claim or
assignment on the issue, hold any pending dispatch, pause any active assignment on
that issue and refer the conflict to the owner. Each start file identifies its role,
counterpart, repository, side branch and route for owner decisions. This section
governs the track until the owner ends it.

- **One track at a time.** Either the side track runs or the main track runs. To
  switch tracks, the owner directs the outgoing track to pause and authorizes the
  incoming track to start or resume. The outgoing track stops starting work, pauses
  its running sessions and records its state before the incoming track begins work.
  Scheduled wakes and provider-limit retries remain subject to the track pause. The
  claim, path-ownership and cleanup rules of this section also protect the work that
  the paused track has left open.
- **Separate roles.** The owner starts and identifies the Codex coordinator and
  Codex advisor. Each verifies the other's T3 thread and the repository before
  acting. Main-track threads leave side assignments and side questions to those
  roles. Use Codex for authorized side authoring, review and assistance. The side
  coordinator opens side PRs and posts run records under its own authorization. An
  authorized reviewer posts its receipt, or the authorized side coordinator relays
  it unchanged with attribution. Before publishing, verify the repository, PR base
  and exact commit or stage to which the record belongs. Obtain separate owner
  authorization for any thread or publication step that requires it. The
  checkpoint-listed draft PR, receipt, helper-launch and cleanup grants remain
  with the named main-track threads.
- **Scope.** Select open, unclaimed `after-mvp` issues without the `mvp` label for
  the five later connectors (betterplace public API, Patreon, Streamlabs, Ko-fi and
  TipeeeStream), the two later rate providers (ExchangeRate-API and Open Exchange
  Rates), and German language. Ready and Planned issues are eligible when their
  prerequisites are met. Ask the owner before taking an issue in any other board
  state or outside these groups, including an out-of-scope prerequisite. Apply the
  standing hold, security, end-phase and hardening rules. Refer any assignment that
  requires restricted material to the owner for disposition under "Restricted
  material" and keep it outside the side queue. Treat a prerequisite as met only
  when the issue records a disposition that satisfies it on the current side base,
  or its required work is present there in a verified side-track merge. Use
  synthetic or redacted fixtures and record any outstanding live verification on the
  PR. Real providers, accounts, credentials, chat and payments require the existing
  owner approval. Apply the standing scope and approval rules to specification,
  process, tooling and shared build changes.
- **Side branch.** When the owner has started the track, its coordinator verifies
  the repository and creates `side/codex-track` from the current tip of
  `origin/main`. Record the starting SHA and verify the published tip. If the ref
  already exists, verify its recorded origin and ownership before using it. Start
  each task branch from the current published side tip and target `side/codex-track`
  for every task PR. Use the PR count required by the workflow in force. The side
  coordinator may bring `origin/main` into the side branch by a merge that
  repository protections permit. Send every manual conflict resolution or other edit
  made during a sync through the applicable side review and check gates before
  updating the published side branch. Preserve shared branch history and keep
  side-track pushes and PRs within the side branch family.
- **Sequence and reviews.** Use the task sequence, classes, stages, review rounds
  and independence rules in `docs/AGENT_WORKFLOW.md` that apply at the time. For
  side work only, use Codex authors and substitute independent Codex sessions for
  every reviewer role assigned to Claude. The main-track Codex authoring trial,
  its fourth slot, and Design exploration apply to their own assignments. Authors
  work on `gpt-6.3-astra` with high reasoning effort and reviewers on
  `gpt-6.2-sol`; record the actual provider, model and session. Keep the required
  distinct reviewers and verifiers. The owner's decisions of 2026-12-18 for the
  main track change nothing for side work ("Side track: ok"): a Careful side
  task keeps a separate Codex session for its fix checks, and the side track
  keeps these models. Each required receipt identifies the commit it
  reviewed. Before merge, verify that all required approvals cover the current
  work and obtain a re-review for any subsequent material change. The coordinator
  and every session that authored or fixed the work are ineligible to approve it.
- **Checks.** The CI workflow automatically runs for PRs against `main` and
  on a schedule for `main`. For a PR into `side/codex-track`, run the applicable suites
  locally against the exact merge candidate and record the base SHA, head SHA,
  tested commit, commands and outcomes in the PR. Refresh the affected checks when
  the candidate changes. These runs are local side-track evidence. Merge only when
  the required reviews and local checks pass and GitHub permits the merge under
  all applicable protections. Record any deferred CI enrolment on the side PR and
  include it in the adoption PR against `main`, where the ordinary CI and
  suite-enrolment requirements apply.
- **Unknown provider behaviour.** Preserve unknown provider values as unknown.
  Record on the task issue what the documentation leaves unresolved and which
  acceptance criteria it affects. Continue independent in-scope work. If meeting an
  acceptance criterion requires a decision about the unresolved behaviour, hold that
  criterion and escalate through the side advisor before changing the approved
  scope.
- **Issues and board.** Before editing, verify that the issue has no main-track
  claim or active assignment. Record the side claim and apply `codex-track` before
  dispatch; the side coordinator creates that label when it first needs it. The main
  coordinator leaves a claimed issue alone and refers any conflict to the owner.
  Record side status, stage, branch, PR, merge SHA and holds in issue comments.
  Leave shared issue scope, prerequisites, assignment, other labels and
  project-board fields to their existing owners. When the workflow requires a
  follow-up issue, open and link the one required issue with its required labels,
  leaving board placement to the main-track workflow. On withdrawal or handoff,
  record the disposition and release `codex-track` on the owner's instruction. A
  released claim leaves the Opus gate in force for the side work. The side
  coordinator leaves issues open. Product task completion and issue closure follow
  the ordinary main-track rule.
- **Own limits.** Keep at most three side tasks at a time, in different modules.
  Count each side task from claim through its pending checks, reviews, holds and
  cleanup. A wait keeps its slot until the side coordinator records a release on
  the issue. Resume or start a task only within this cap and the
  different-module limit. Side work draws no ordinary, fourth, design or Parked
  place from the main track. Preserve the standing migration limit and serialized
  local test execution. Record owned paths before dispatch. If an active main or
  side assignment owns a needed path, defer the side change until that ownership
  is released.
- **Side-track advisor.** The Codex advisor orders eligible side issues and
  decides questions within the standing advisor remit that affect only side work.
  Record each decision and reason on the issue. Escalate owner decisions and
  questions affecting main scope, shared issue state or main capacity to the
  owner's process thread. The side coordinator records the wait and proceeds with
  eligible work within the side limit.
- **Refusals and usage limits.** For side work, this paragraph supplies the refusal
  disposition in place of main-board parking and every standing retry, takeover or
  substitute-review exception. For a refused cleanup, apply the separate cleanup
  provision in "Refused steps". For any other refusal, stop the exact step, preserve
  the evidence, record the side hold and leave every affected review gate pending.
  Escalate to the owner. Request any required shared safeguard label from the owner.
  Keep the stop in force across sessions and handoffs. Resume the step only after an
  owner disposition permits it and applicable safeguards allow it. For a usage
  limit, use the notice, hourly same-allocation resume and review-priority rules in
  "Provider usage limits". Continue eligible work that needs no limited allocation.
  Follow any pause the owner directs.
- **Folders.** Register each side task worktree's exact path, ref, session and owner
  on its issue before use. Register the two standing worktrees in the side start
  files and give their paths and refs to the main coordinator for the cleanup
  inventory. The main coordinator keeps registered side resources out of main
  cleanup. The primary checkout, its evidence and advisor folders, and main-track
  worktrees are read-only for side work. Apply the standing per-session worktree,
  save, verification, use, protected-content and refusal rules. Save evidence in the
  private location named in the side start files. The side coordinator may remove
  eligible registered side task worktrees by exact path with `git worktree remove`.
  It may delete a side task's local or remote head branch after verifying its merge
  into `side/codex-track`, confirming that the ref still names the merged head and
  checking that no worktree, session, pending stage or open or parked PR uses it.
  Protect the remote deletion with an exact expected ref value and exclude
  concurrent local ref writers through `git branch -d` from a side worktree. Use no
  forced deletion. Keep and record any target when a check or ordinary command
  fails. The standing worktrees, the published side base, standalone build cleans
  and every other side deletion require separate owner authorization.
- **Before anything reaches `main`.** The owner separately authorizes each
  adoption and commissions an independent Claude Opus review. The adoption PR
  links an approving receipt that identifies the side commits and the exact
  proposed changes against the target base. Obtain a fresh Opus approval for any
  material change to those proposed changes. Apply this gate to every
  side-derived change, including copies, cherry-picks and intermediary branches.
  Adoption is a main-track task under the workflow in force, with its own
  required reviews, CI and protected merge. A side-track receipt supplies
  provenance only.
- **End.** When the owner ends the side track, stop new and active assignments,
  preserve pending work and evidence, and record each issue's state, open stops and
  source commits. Leave the published side branch in place. Publish pending work
  only on the owner's instruction and within the applicable safeguards. Keep the
  adoption rule in force for every unadopted change after the operating rules are
  retired.

### Standing owner rules for this path

**Contract corrections.** Every correction to a task's contract is a numbered item in
the PR description and is named explicitly in each tier A review packet. It goes to
the owner first if it adds more than one SDK function or touches a first-party header
([rule](https://github.com/Kernol12/subathon-bot-ai/issues/616#issuecomment-6909553282)). Where no contract sentence governs a behaviour that a fix must decide,
bring the owner a numbered correction before the fix. A recorded reason for a
correction states the design reason; do not claim "matches earlier behaviour" without
measuring it.

**Rulings cover one case.** A coordinator or owner ruling applies to the case at
hand; it grants no class of future corrections or permissions.

**Class audit** ([rule](https://github.com/Kernol12/subathon-bot-ai/issues/616#issuecomment-6912622673)). When a review finding is one case of a class of defect,
the author audits the whole change for that class in the same fix round and reports
the sites checked. Since the sweep rule in [the workflow](AGENT_WORKFLOW.md)
(owner decision, 2026-12-03), a later finding of the same class is no longer a
non-blocking follow-up by default: it is judged under the normal blocker rules, and a
blocking one stays open. It is recorded as a sweep miss when it meets the workflow's
definition of the same kind and the sweep table left out its place. Put the class audit and the sweep rule into every
review packet and fix assignment.

**Failed CI runs and re-runs** ([rule](https://github.com/Kernol12/subathon-bot-ai/issues/616#issuecomment-6921048499)). An author's handback lists every failed
CI run on its branch with the cause. No author re-runs a failed required check
without the coordinator's say. The review packets name those runs. Never merge on a
green re-run of a failed check; find the cause first. Rerun failed CI only
under the [setup exception](CI.md#ubuntu-package-preparation). For full runs,
apply [CI and merges](#ci-and-merges). A change to a frozen
test follows "Test-first and review gates" in [AGENTS.md](../AGENTS.md): the
advisor may approve the correction of a genuine test defect, with an independent
test review and fresh intended red, and a change that makes a test easier to pass
is the owner's decision.

**Fix rounds (owner clarification, 2026-11-18).** Each separately reviewed revision,
including a coordinator integration revision, has its own two fix rounds. After a
fix round, verify the changed commit and the dispositions of the findings. New
defects found after a fix round on the same revision use the next round. The first
two rounds need no round approval, rounds three to five need the advisor, and a
round addressing any such new defect from round six onward needs the owner.
Findings from the first review of a new revision use
the new revision's fix rounds. A fix commit sent for re-check is not a new revision
and starts no new count. Use "Fix rounds" in
[the workflow](AGENT_WORKFLOW.md) to determine who approves the round. That rule
replaces the instruction of 2026-11-18 to ask the owner before a third round. The
other stop rules continue to apply.

**C++ compile gate (owner decision, 2026-11-18).** Compile each C++ source or
test revision before sending it for review. This gate is build-only, with no
test or product execution. Report compile failures to the author as ordinary
findings. They earn no intended-red credit and do not consume a fix round.

**Stop rule of a last pass** (API-016 third pass, [decision](https://github.com/Kernol12/subathon-bot-ai/issues/616#issuecomment-6924951572)). When the owner
grants a third and last author pass: the author first lists what the fix must cover
and the correction is limited to that list; an independent investigator then repeats
the whole measurement; any further regression means no new author pass, and the
coordinator brings the owner the fallback options instead. The verification and
closing re-check cover everything since the last approved head and name every defect
the measurement found that no frozen test covers.

**Measurement before merge** (API-016 fix round 2, [decision](https://github.com/Kernol12/subathon-bot-ai/issues/616#issuecomment-6921048499)). A defect that appears only intermittently in CI is
investigated, not re-run away. After a transport fix the investigator measures the
fixed build with the same method and sample size as the investigation, and the
unmodified frozen test runs at least 20 times locally; a non-zero failure rate stops
the task and goes to the owner.

**Provider flags.** If a Codex author run is flagged for cybersecurity risk, save the
uncommitted work as a patch and ask the owner; do not retry or switch providers on
your own. If a Codex verification is flagged, stop and bring it to the owner.

**Roles and providers — default restored (2026-11-17).**
The owner revoked the temporary 2026-11-16 split. Codex authors; Claude provides
initial and closing reviews for tier A and reviews for tier B; Codex verifies.
Investigations and measurements stay with Codex. Completed or running reviews
under the temporary rule remain valid and are not redone. The next new review
uses the default. Every review/investigation is a fresh session that did not
author or fix the work under review. If the required reviewer is unavailable,
leave the gate pending and continue other authorized work; do not substitute.
A provider flag stops for owner. Record actual provider/model in every review
comment; an author never approves its work. Any other provider or model switch
needs the owner. Other standing rules remain unchanged.

**Codex model — owner decision (2026-11-18).** The coordinator and every new
Codex child use `gpt-6.2-sol`, including authors, investigators and verifiers.
The provider stays Codex, so this is within the standing authorization. Existing
running sessions, completed reviews and receipts retain their original models.

**Roles and providers — Claude default (owner decision, 2026-11-29).** The owner
approved this trial with the words "plan yes, switch when ready". While this
paragraph stands, it replaces the three paragraphs above ("Provider flags", "Roles
and providers — default restored" and "Codex model") wherever they differ from it.
By the owner's decision of 6 December 2026 this paragraph is the normal rule and
no longer a trial, and the three paragraphs above stay replaced. Its item "Codex
authors and helpers", with the fourth slot, was a trial until the owner's decision
of 18 December 2026 made a Codex author the default for every stage; only the
owner ends that item.

- **Transition.** The owner's handover instruction in the former coordinator's
  thread stops that thread. The merge of the pull request that added this
  paragraph, [#936](https://github.com/Kernol12/subathon-bot-ai/pull/936), is the
  transition. From that merge the thread listed under "Current coordinator and
  advisor threads" is the coordinator for every rule that names the listed
  coordinator, under that rule's own conditions, and the former thread no longer
  is. The new coordinator starts after the merge. Work that Codex authored before
  the transition, and reviews completed or running at the transition, stay valid
  and are not redone. "Provider flags" above still applies to a Codex author
  session that is still running then.
- **Roles.** The coordinator is a Claude thread. Since the owner's decision of
  2026-12-18, Codex sessions author, fix, investigate, measure and do scope
  checks, as "Codex authors and helpers (trial, owner decision, 2026-12-04)"
  below says, and Claude sessions review. A Claude session writes part of a
  stage only in the cases that item names. "Design exploration (owner decision,
  2026-12-14)" and "Codex side track (owner decision, 2026-12-14)" keep their
  own rules for who writes and who reviews.
- **Reviews.** Since the owner's decision of 2026-12-18 ("no difference between
  normal and careful"), every review, verification, fix check and closing review
  of product work is done by a Claude session, in every tier and class, and no
  Codex review is assigned for it. Where a rule of this page or of
  [the workflow](AGENT_WORKFLOW.md) names a Codex review or a Codex verification
  of product work, a Claude session does that step. "Independence" below says
  which of these assignments need a fresh session, and the workflow says which
  reviewer checks the fixes. Tier A keeps its order: an initial review, a
  verification and a closing review, each by a separate Claude session. Tier B
  is one Claude review. One rule covers the change: a Codex review that
  completed or started before that day stays valid, and that same Codex session
  does every re-check its review still owes; every other review, verification
  or fix check that has no reviewer session yet goes to Claude. A change to
  instructions for agents still requires its independent Codex review.
- **Independence.** Each new review assignment and each investigation goes to a
  fresh session that is neither the coordinator thread nor a session that authored
  or fixed the work under review. In tier B the same reviewer session re-checks
  the fixes. In tier A the closing review goes to a separate fresh session. In
  tier A, the pull request lists as authors every session that wrote any part of
  the stage, including the coordinator thread when it wrote part of it.
- **Models.** Since the owner's decision of 2026-12-18 ("Astra 6.3 fallback
  opus", "Your process-rules Review: astra 6.3"), every new Codex author, helper
  and investigation session, and every new Codex review of a change to
  instructions for agents, uses `gpt-6.3-astra` with high reasoning effort. For
  new sessions this replaces "Codex model" above and the owner's decision of
  2026-11-30 ("Sol for all reviews"). A review that started on `gpt-6.2-sol` or
  `gpt-6.2-astra` stays valid and needs no rerun because of the model change
  alone. When such a review still owes a re-check, the same reviewer session
  does it on its original model. The owner has named no Claude model, and these
  rules name none. "Design exploration" and "Codex side track" keep the models
  that their sections name.
  The coordinator records the actual provider and model of every author and
  reviewer session, as before.
- **A Codex review at a usage limit.** The review waits and other authorized work
  continues. "Provider usage limits" in [the advisor part](#advisor)
  applies unchanged. While "Codex authors and helpers" below is in force,
  "Reviews come first" there governs the hourly Codex attempts across all
  tasks: ready Codex reviews go first on their existing allocations, including
  reviews of tasks in ordinary slots. The Codex gate stays pending, and this paragraph gives no
  permission to replace it with a Claude review. If the owner decides otherwise
  for one tier A review, the pull request links that decision.
- **A Codex author at a usage limit (owner decision, 2026-12-18).** The stage
  waits for Codex, whether it has started or not, and "Provider usage limits" in
  [the advisor part](#advisor) applies. No Claude author starts or takes over a
  stage because of a usage limit. Claude reviews and other work that needs no
  Codex session continue.
- **Refused steps.** One rule covers both providers and every role. When a
  provider's safeguard, approval review or permission check refuses an otherwise
  authorized step, no session retries it, rewords it, works around it or moves it
  to another provider or session. The only exceptions are these items after this
  one: "Plain second attempt", "Claude review after a filter-refused Codex
  review" and the takeover in "Codex authors and helpers". When this rule requires a stop, the coordinator records the
  exact step,
  preserves the evidence and parks the task, as step 1 of "Security-blocked tasks"
  in [the advisor part](#advisor) says, and the advisor escalates the step
  to the owner under its digest rules. For cleanups, the cleanup provision
  applies in place of parking: for any refused cleanup command under "Temporary
  files", except a refusal by Git that "Leftovers of finished reviews" in
  [the workflow](AGENT_WORKFLOW.md) covers, stop that cleanup, leave its target in place, record the exact refusal,
  preserve the evidence and escalate in the next digest. No session retries or
  takes over the command. Continue otherwise authorized work without parking the
  task for this refusal. A refused
  step is not a usage limit and is
  never resumed by the hourly attempt. A refused Codex review leaves its gate
  pending like one at a usage limit, unless "Claude review after a filter-refused
  Codex review" applies to it. For a refused step, this rule takes the place of
  steps 2 to 4 of "Security-blocked tasks" and of the
  sentence in point 2 of
  [ADR-0014](decisions/0014-plain-test-runs-and-leaner-tasks.md) by which
  the advisor starts a Claude track: no Claude track and no Junie run is assigned
  a refused step, apart from the one Claude review that item allows and the one
  Claude takeover that "Codex authors and helpers" allows. For
  restricted material, follow "Restricted material" in the advisor part.
  Preserve every open refusal and apply the refusal rules to the refused step.
- **Time-out of the Codex approval review (owner decision, 2026-12-22, "FV: A").**
  When the approval review of a Codex session runs out of time without a verdict,
  that is not a refusal. The same session may run exactly the same command once
  more, unchanged. If the review runs out of time again or refuses, apply
  "Refused steps". The session reports every time-out with its full text to the
  coordinator, who forwards it to the advisor for the owner's next digest. A
  refusal stays a stop at once.
- **Plain second attempt (owner decision, 2026-11-29, "perm rule yes").** This
  item applies only when the permission check of a Claude session's runner refuses
  a command, either its automatic check or its built-in command guard. It never
  applies when Claude, Codex or a provider's safeguard refuses the content of a
  task, and never to the Codex approval review. The session that received the
  refusal may try the same authorized step once more, under all of these
  conditions:
  - It first states in its thread each action it will take and what that action
    acts on.
  - It runs one action per command. Each action must have the same target and
    intended effect as that action in the original command. Leave out the actions
    listed below and any action that depends on one of them. Add no substitute
    actions.
  - Every command goes through the same permission check. The session uses no
    other tool, session, provider, permission mode or setting to get past the
    check, and it disguises nothing.
  - It leaves out every action that deletes, uses a force option, performs a
    merge, touches credentials or live services, or uses real providers, real
    chat or real payments. Any further attempt at an excluded action requires a
    separate owner decision.

  If the task requires an excluded action, apply "Refused steps" at once to that
  action, whether it was the whole command or part of it. If the task can continue
  without it, leave it undone and continue with any remaining eligible actions. If
  no eligible action remains, there is no second attempt. If any command on the
  second attempt is refused, stop the attempt immediately, run none of its
  remaining commands, and apply "Refused steps" to the action refused again.
  Record which actions had already completed. The session reports each refusal
  covered by this item to the coordinator, including whether it retried, left an
  action undone or stopped. Include the time, task, kind of command, trigger if
  known, outcome or current status, and any wait so far. The coordinator forwards
  each report to the advisor, who includes it in the owner's next digest and
  follows the existing escalation rules for any step that remains blocked.
- **Claude review after a filter-refused Codex review (owner decision,
  2026-11-30, "codex claude").** This item applies only when OpenAI's content
  filter refuses an otherwise authorized Codex review after the owner gave this
  decision (2026-11-30, 16:03 CET). It also applies to the refused tier A
  verification of #834 (PR #1003), the case that the owner decided on with these
  words. Every other earlier refusal stays under the existing escalation rules.
  The review can be a tier B
  review, a tier A verification or a re-check of either. The item never applies
  to a usage limit, to a refusal by the Codex approval review, a sandbox or a
  permission check, or to any step that is not a review. A change to
  instructions for agents still requires its independent Codex review. If that
  review is refused, leave the gate pending and escalate under "Refused steps".
  One Claude review then
  takes the place of that Codex review, under all of these conditions:
  - No session retries the Codex review, and no session rewords its brief.
  - The coordinator records the refused Codex attempt in a comment on the task's
    issue: the time, the session, the reviewed commit and the provider's message
    word for word. The same comment quotes this owner decision.
  - The coordinator starts exactly one fresh Claude session for the review. That
    session is not the coordinator thread, and it has taken no other part in the
    task: it did not author, fix or review any part of it.
  - The session gets the refused brief word for word and applies the same pass
    and fail rules. Its review names its actual provider and model.
  - When its review requests changes, the same session re-checks the fixes. No
    Codex attempt is made for those re-checks.
  - In tier A the closing review stays. It goes to a separate fresh Claude
    session, as "Independence" says.
  - The replacement review's receipt on the pull request links the issue comment
    named above. In tier A, the pull request records the replacement review and
    each of its re-checks as the verification, with the provider `claude` and
    the URL of that issue comment.

  The task is not parked as security-blocked because of the refused Codex review.
  If a safeguard also refuses the Claude session, "Refused steps" applies to that
  refusal and the step goes to the owner. The coordinator reports each case to
  the advisor, who lists it in the owner's next digest with the task, the
  refused review and the outcome of the Claude review.
- **Codex authors and helpers (trial, owner decision, 2026-12-04).** The owner
  asked for more Codex use after Claude's weekly usage limit stopped an author
  on 2026-12-04, and approved this item with the words "1166 yes" after reading
  its rules in plain words; the pull request that added it is
  [#1166](https://github.com/Kernol12/subathon-bot-ai/pull/1166). The trial
  starts when that pull request is merged. Until then OpenAI's filter had refused
  Codex work on the HTTP host and its sockets, account ingress, sessions, storage
  migrations and recovery, and the persisted rule chain (#288, #588, #609, #684,
  #685, #765, #776, #834, #837, #893). The trial opened Codex authoring only where
  no such refusal was on record. By the owner's decision of 2026-12-18 ("Astra
  6.3 fallback opus", "no pre filter just trying") a Codex author is the default
  for every stage, nothing is excluded in advance because of earlier refusals,
  and a Claude author is the fallback only after a refusal by OpenAI's content
  filter, as "Claude takeover after a filter-refused Codex author or helper"
  below says.
  - **Kinds of work.** Since 2026-12-18 the five kinds of the trial no longer
    limit Codex work. Codex authors write product code, tests, fixes,
    documentation and contract wording in every module, and Codex helpers do the
    read-only work under "Helpers".
    Build and CI files stay as before: process, CI and `tools/` changes keep the
    owner rule in [AGENTS.md](../AGENTS.md), and the coordinator keeps the shared
    CMake, CI, acceptance map and checkpoint, as "Parallel work" above says. One
    narrow exception exists: adding the stage's suite to its
    existing CI job with its library-list entry. The assignment records the suite-enrolment paths. The coordinator writes the
    shared CI edit, including the suite's existing-job entry, and records the
    library-list entry in the assignment. Every other CI or `tools/` change stays
    under the owner rule and is not part of an author's assignment.
  - **Which stages qualify.** Before assigning a stage, the coordinator lists in
    the assignment on the issue the files the stage changes, the files and
    behaviour the author must understand to do it (tests, fixtures and build
    files included), the tier or class and the reviewers.
    Every stage qualifies and starts with a Codex author, also when it touches
    authentication, sessions, credentials, tokens or permissions, the HTTP host,
    ingress or the proxy, SQL migrations, recovery or the single writer, the
    persisted rule chain or a provider connector. An earlier recorded refusal on
    a task, a file or one of these areas does not by itself exclude a new stage.
    Since 2026-12-20 (owner decision: "Codex authors: B") a stage that touches
    restricted material qualifies too and starts with a Codex author; the
    protections of "Restricted material" in [the advisor part](#advisor) apply
    to that author unchanged, and a Claude author writes such a stage only
    after a refusal, as "Claude takeover after a filter-refused Codex author or
    helper" below says. Two exceptions remain. A task
    handled on the advisor's Claude track stays there. A step with an open
    refusal stays stopped under "Refused steps" until the owner's disposition.
    When the author finds
    that it needs a file or behaviour outside the recorded list, it stops and
    reports, and the coordinator reassesses and updates the list before any
    further work (for a task
    in the fourth slot, "Fourth slot" applies before a replacement author
    starts); a stage
    that no longer qualifies goes to a fresh Claude author as an ordinary
    reassignment. Both assignments are recorded in the handoff, and every
    session that wrote any part of the stage is listed as an author, in tier A
    also in the pull request.
  - **Author line (owner decision, 2026-12-20).** On 2026-12-19 three stages
    (#1452, #1187 and #280) started with Claude authors although no exception
    applied, and no record showed it for ten hours. So the choice of the author
    is written down where the stage starts. Before each author assignment the
    coordinator writes one line of its own on the issue:
    `Author: <provider> <model>, <reasoning effort>`, with `not applicable`
    where the provider offers no such setting. For
    a Claude author the same line also names the provision of this item that
    allows it: the advisor's Claude track; a takeover
    after a filter refusal, with a link to the refusal comment; a reassignment
    of a stage that no longer qualifies; or a fix round that "Reviews" below
    assigns to a Claude author, with the provision under which Claude keeps
    the stage. The line names the provision only and quotes no restricted
    material.
    The coordinator then checks that the provider, model and effort of the
    session it is about to start match the line and that the rules of this
    item allow the assignment. A missing, invalid or mismatched line stops the
    assignment until it is corrected; it never by itself moves a stage to
    another provider. Every existing stop and exclusion stays in force, among
    them the protections of "Restricted material", the advisor's Claude track
    and "Refused steps". That holds for the first author of a stage, for every fix round,
    and for a takeover or reassignment, which gets a new line.
    The coordinator gives the author session the line word for word alongside
    the brief. The line is separate from the brief, so a takeover keeps the
    refused brief unchanged.
    The advisor checks the line whenever it rules on a brief, a plan or a
    report of the stage. When the line is missing, invalid or mismatched, the
    advisor says so in that ruling, and no further author session of the stage
    starts until the line is corrected. Work that an author session has already
    committed is kept and reviewed as usual; the next author session of the
    stage follows the corrected line. The advisor names each such case in the
    owner's next digest. This paragraph does not change "Codex side track" or
    "Design exploration", whose authors are fixed by their own sections.
  - **Reviews.** The assignment records the review sequence for the stage's
    tier or class. Every review in it goes to Claude, as "Reviews" above says.
    A takeover or reassignment keeps that sequence. When the tier is
    raised under "Review tiers" in [the workflow](AGENT_WORKFLOW.md),
    the coordinator updates the assignment and obtains the reviews of the
    higher tier. Fixes on a stage that a Codex author started go to a Codex
    author. Only after a Claude
    takeover or reassignment of the stage under this item do its later fixes go
    to a Claude author; the coordinator's suite enrolment does not change who
    fixes. A stage that starts with a Claude author on the advisor's
    Claude track keeps a Claude author for its fix rounds, and so does a stage
    that a
    Claude author started before 2026-12-18 or started under the former
    restricted-material exception before this change merged. "Independence" applies unchanged:
    no session that authored, fixed or helped on the task reviews or verifies
    it.
  - **Helpers.** A Codex session may do read-only helper work: scope checks,
    investigations and measurements; for a qualifying
    stage, the table of places the sweep rule asks for, a re-run of probes or
    mutants that already exist with their recorded commands, and a read-back of
    CI results; and a read-only cleanup plan.
    A helper inspects and reports. It changes no tracked file, deletes nothing,
    merges nothing, pushes nothing and decides nothing. The coordinator alone
    runs an authorized cleanup, as "Temporary files" in
    [the workflow](AGENT_WORKFLOW.md) says, and a refused cleanup
    command stays under the cleanup provision. A helper is recorded in the
    assignment and the handoff. It is not an author and is not listed under
    `authors`.
  - **Claude takeover after a filter-refused Codex author or helper.** This
    applies only when OpenAI's content filter, with its own message, stops a
    Codex author or helper session started under this item, and the session had
    stayed inside the files and behaviour recorded in its assignment. It never
    applies to a usage limit, to a refusal by the Codex approval review, a
    sandbox or a permission check, or to a review. The filter's usual message
    says that the content was flagged for possible cybersecurity risk; that
    message is the case this takeover was approved for, exactly as in "Claude
    review after a filter-refused Codex review", and for a session under this
    item the takeover takes the place of the stop in "Provider flags" above.
    That stop stays in every other case: when the signal cannot be classified
    as OpenAI's content filter, or when the session had gone outside its
    recorded list. In those two cases
    "Refused steps" applies, the work is saved as "Provider flags" says, and
    the step goes to the owner. A refusal by OpenAI's content filter of a
    session that had stayed inside its recorded list leads to the takeover also
    when the stage touches restricted material (owner decision, 2026-12-20);
    the fresh Claude session follows every protection of "Restricted
    material". In the takeover:
    - No session retries the Codex session, and no session rewords its brief.
    - The coordinator stops the assignment and records in a comment on the
      task's issue the time, the session, the stage, the starting commit, the
      session's last local commit and the provider's message word for word,
      and quotes this owner decision. Nothing else from the session goes on
      the issue.
    - The coordinator keeps the session's local commits and saves its staged,
      unstaged and untracked work as one patch against the last local commit
      in ignored storage under `build/evidence/`. That patch is evidence and is
      not published.
    - The coordinator starts exactly one fresh Claude session with the refused
      brief word for word, on the session's last local commit. A task in
      the fourth slot keeps it, as "Fourth slot" says. That session
      has taken no other part in the task. It may read the patch and reuse
      what it judges correct; whatever it commits is its own work and is
      reviewed like any other part of the stage. For a helper, the fresh
      Claude session does the same helper work and is recorded as a helper.
    - Every session that wrote part of the stage is listed as an author, and
      in tier A also in the pull request.
    - The task is not parked as security-blocked because of the refused Codex
      session. If Claude's safeguard refuses the content of the takeover,
      "Refused steps" applies and the step goes to the owner. "Plain second
      attempt" stays what it is, a rule for a refused command of a Claude
      runner; it never covers a refusal of the task's content.
  - **Refusal count (owner decision, 2026-12-18).** This replaces the earlier
    rule "Two refusals close a kind": no refusal closes a kind of work or an
    area for Codex, and a kind closed under that rule is open again. The advisor
    counts each refusal by OpenAI's content filter of a Codex author or helper
    session, by module and by what the stage touched, and gives the counts in
    every digest. Only the owner limits Codex work because of them ("if we get
    too many refusal we can make additional changes later").
  - **Reviews come first.** A waiting Codex review can not be replaced by
    Claude because of a usage limit, as "A Codex review at a usage limit" says.
    So the coordinator starts every ready Codex review before any new Codex
    author or helper. When Codex reports a usage limit, "Provider usage limits"
    in [the advisor part](#advisor) applies with one order: each
    hourly resume attempt goes first to the Codex reviews that are ready to
    run, on their existing allocations. If no Codex review is ready to run, and
    none is still running from a resume attempt, the hourly short resume goes
    to an existing paused Codex author or helper allocation, if there is one;
    that session continues only if the attempt shows that the limit has
    cleared. A new Codex author or helper starts only after the limit has
    cleared and the ready reviews have finished. A review held by a refusal is not waiting on capacity and
    does not block this. Meanwhile no stage is assigned to a Claude author
    because of the limit, as "A Codex author at a usage limit" above says: a
    stage that has not started waits to start, and a stage already started with
    a Codex author waits and is not moved.
  - **Fourth slot (owner decision, 2026-12-06).** The owner approved "a fourth
    slot that only a Codex-authored stage may use, as part of the trial, to be
    judged with it on Wednesday", with the words "codex slot yes", after the
    first stage under this item had waited 4 hours 28 minutes for a free slot
    (#1178, Ready 00:04, started 04:32 on 2026-12-06). The fourth slot
    applies from the merge of #1192. While this item is in
    force, the coordinator may keep one task In progress beside the three that
    [AGENTS.md](../AGENTS.md) allows, under these conditions:
    - **Who may use it.** The task's current stage qualifies under "Which
      stages qualify" and was started with a Codex author under this item, with
      the assignment recorded on the issue before the start; "Record" below
      says what is recorded for the slot. Since 2026-12-18 every stage starts
      with a Codex author, so the fourth slot is open to every task whose
      current stage did, and the coordinator keeps four tasks In progress
      whenever four are eligible (owner decision, 2026-12-18: four work
      places). A stage that starts with a Claude author on the advisor's Claude
      track, or that a Claude author started under the former
      restricted-material exception before this change merged, does
      not use the fourth slot.
      A stage that a Claude author takes over under "Claude takeover after a
      filter-refused Codex author or helper" keeps it.
    - **Counting.** Each In progress task counts in exactly one slot. At most
      three tasks hold ordinary slots and at most one holds the fourth slot.
      The different-module limit applies across the ordinary slots and the
      fourth slot. The limit of one migration applies across all In progress
      tasks. The Parked limit, serialized local test execution
      and "Reviews come first" above are unchanged. The MVP rule, the desktop
      priority and the normal order in [AGENTS.md](../AGENTS.md) decide the
      pick among the Ready tasks eligible for the fourth slot.
    - **Holding it.** The advisor's turn check verifies that the stage is still
      eligible and that one of these accounts for the slot, recorded on the
      issue: running stage work; a required pending workflow gate such as
      intended red, a review, a fix-round approval, CI or the merge; a Codex
      usage pause on the existing allocation; or a hold that the Parked limit
      permits, as "Leaving the slot" says. The standing escalation rules apply
      to an owner question, and local tests stay serialized. When neither
      running work, a required pending workflow gate nor a Codex usage pause
      accounts for the slot, apply "Leaving the slot". The task retains the
      slot only if step 4 applies.
    - **When the slot is released.** The task releases the fourth slot:
      - when the issue is complete;
      - when the current stage closes under
        [the workflow](AGENT_WORKFLOW.md), also when a tier B tests
        stage closes before implementation in the same PR, unless the next
        stage qualifies and starts in that turn with a recorded Codex author
        assignment, as "Reviews come first" allows;
      - when the stage stops qualifying under "Which stages qualify". The
        coordinator checks eligibility again after any recorded refusal, before
        an otherwise authorized replacement starts;
      - before a Claude author to whom the stage is reassigned because it
        stopped qualifying writes any part of it. Since 2026-12-18 (owner
        decision: four work places) nothing else that a Claude session writes
        releases the slot: not a takeover under "Claude takeover after a
        filter-refused Codex author or helper", not the fixes of that
        takeover's Claude author and not a shared-file edit written by the
        coordinator.
        The suite enrolment that "Kinds of work" above assigns to the
        coordinator keeps its procedure (owner decision, 2026-12-12): the
        coordinator records the exact CI job
        and library-list lines in the assignment before writing them. Once
        the Codex author's work for the stage has been committed and checked,
        the coordinator adds only those lines in one separate final commit
        for the stage. The stage's existing review sequence covers that
        commit too;
      - when the task parks;
      - when the owner ends this item or the Claude trial, at that moment.
    - **Leaving the slot.** Apply the following in order whenever the task
      must park or a release condition applies. Stop at the first applicable
      disposition. When a disposition releases the slot, stop work in the
      fourth slot and preserve the existing evidence. Carry forward every
      applicable stop in every disposition.
      1. A completed task goes to Done under the standing close rule.
      2. A task that the standing prerequisite rule places in Blocked goes
         there, with the prerequisite issue recorded.
      3. A task that must park takes a free Parked place.
      4. If Parked is full, a task that must park stays In progress in the
         fourth slot while its current stage remains eligible to use that slot
         and none of the triggers in "When the slot is released" applies.
         Record the reason on the issue. This recorded hold accounts for the
         slot under "Holding it".
      5. If release is required, a task that must park is held In progress in
         an ordinary slot that the standing limits allow, if one is available,
         with the reason recorded.
      6. Otherwise "SL: A" applies (owner decision, 2026-12-06), and only when
         all of this holds: the task can no longer use the fourth slot, it
         awaits the owner's answer to an escalated question, all eight Parked
         places are occupied and all three ordinary slots are occupied. The
         task moves to Ready with `owner-hold`, and keeps `security-blocked`
         where that label applies. The question and the stop stay in force.
         The owner's answer to that question lifts the hold; nobody else
         removes the label.
      7. For any remaining task with a stop or an open question, no standing
         place is lawful and "SL: A" does not apply. The coordinator releases
         the fourth-slot assignment and keeps the work stopped. It records the
         release, why each destination is unavailable, and that the displayed
         board status is awaiting disposition. That status is no authority to
         run the task or to start another task against the unreconciled
         capacity. The coordinator escalates through the advisor under the
         existing digest rules, records the lawful destination when it becomes
         available or when the owner decides, and updates the board then.
      8. An unfinished task with no stop and no open question takes an
         ordinary slot if the standing rules allow it to be held there.
         Otherwise it returns to Ready and is picked under the normal order.

      The coordinator records on the issue whether the task resumes the
      unfinished stage or starts the next one, and the stage keeps its work,
      its recorded review sequence and its review receipts. A replacement
      session starts only when the existing rules authorize that session and
      that step; this paragraph gives no authority to assign a replacement or
      to resume a refused step.
    - **Record.** Before every acquisition or re-acquisition of the fourth
      slot, the coordinator verifies the current stage's eligibility and
      records the issue, stage, slot, time and reason on the issue and on the
      board. This includes entry from Ready or from Parked and a same-turn
      handoff to a new stage. On every release it records the time, the reason
      and the destination, or that the disposition is pending, in both records.
    - **End.** When the owner ends this item or the Claude trial, "Leaving the
      slot" applies at that moment, and a stage started in the fourth slot
      continues only in an ordinary slot. The rule in "Ending the trial" that
      the owner's disposition is recorded before a task with an open refusal
      returns to Ready still applies, except for the move under "SL: A" with
      `owner-hold`; the question, the stop, the labels and the evidence are
      carried forward until the owner decides.
  - **Report and end.** The advisor lists in every digest the stages
    started with a Codex author, each filter refusal and takeover with the
    counts of "Refusal count", and the fix
    rounds of each such stage. Since the owner's decision of 2026-12-20 every
    digest also gives the author count: the number of stages started since the
    previous digest with a Codex author and the number started with a Claude
    author, and for each Claude-authored stage its issue and the provision its
    "Author line" names. Each stage counts once, when its first author session
    starts, under the provider that actually started it. A fix round, a
    takeover, a reassignment or a resumed session does not start another
    stage. The advisor does not count from memory: it checks the author
    sessions that the coordinator recorded as started against the author lines
    on the issues. A start with a missing, invalid or mismatched line counts
    under the provider that actually ran and is listed as a slip, and a
    provider that cannot be established is reported as unknown. When no stage
    started with a provider, the digest says "none" for that provider, and it
    says so too when no stage started at all. The refusal and takeover counts
    above stay separate. In each digest and in that report the advisor
    also gives each use of the fourth slot by issue and stage, with the Ready
    and start times, and states whether the slot let the stage start before it
    could have taken an ordinary slot under the standing limits. Those results
    stand beside the #1178 baseline of 4 hours 28 minutes in Ready, with the
    release times and any delay on a move to an ordinary slot when known. Three working days after the merge of #1166 the
    advisor puts the count to the owner with the options to keep, widen or end
    this item, and asks the owner to judge the fourth slot with it. The report does not end it; only the owner does. When the owner
    ends this item, or the Claude trial as "Ending the trial" below says, the
    coordinator starts no new assignment under this item. Completed work and
    receipts stay valid, and each started stage keeps its recorded review
    sequence. A fix still needed on a started stage goes to a Claude author. A
    takeover that this item had already allowed before the end, after a clear
    filter refusal inside the recorded scope, may finish. Every refusal stop
    that is still open is carried forward as "Ending the trial" says, and the
    refused step resumes only after the owner's disposition. Removing this item also removes its pointers in
    "Roles" and "Refused steps" above, in "Roles" of
    [the workflow](AGENT_WORKFLOW.md), in "Security-blocked tasks" in
    [the advisor part](#advisor) and in point 2 of ADR-0014, the reference to
    "Which stages qualify" in "Restricted material" in the Advisor part, and every
    pointer to "Fourth slot": in the slot rule and the Parked rule of
    [AGENTS.md](../AGENTS.md), in "Task sequence" of the workflow, and in the
    turn check, "Day and night", "Security-blocked tasks" and "Provider usage
    limits" in the Advisor part. It also removes the sentences that point to
    "Reviews come first" in "A Codex review at a usage limit" and in "Parallel
    work" above and in "Provider usage limits" in the Advisor part.
- **Waiting reviews.** When any Codex review has waited more than five hours
  because of a usage limit or a refusal, the coordinator sends the advisor a note
  for the owner's next digest.
- **Ending the trial.** The owner made the Claude trial the normal rule on
  6 December 2026, and the report that stood here is dropped. This item applies
  only if the owner later returns to the earlier default. Ending it removes this paragraph and the three passages
  that point to it: in "Roles" of [the workflow](AGENT_WORKFLOW.md), at the
  head of "Security-blocked tasks" in [the advisor part](#advisor) and in
  point 2 of ADR-0014. It also applies the cleanup in "Report and end" of "Codex
  authors and helpers", including the removal of the fourth-slot rule and every
  pointer to it. It also lists the coordinator the owner then names. The
  three paragraphs above apply again. Before removing the trial
  paragraph, replace the references to "Refused steps" in "Restricted material"
  and in Step 1 and the paragraph before Step 2 of "Security-blocked tasks" with
  the applicable standing rules for parking and escalation. Keep the cleanup
  exception and BH's routing for restricted material. Carry forward the stop in
  each still-open escalation for a step refused during the trial. Keep the exact refused step stopped across sessions,
  providers, Claude tracks and Junie runs. Record the owner's disposition before
  returning a task to Ready, and resume only work that can proceed without
  repeating or working around the refused step. Before removing the trial
  paragraph, also move "Claude review after a filter-refused Codex review" into
  the standing rules and move its advisor cross-reference outside the passage
  being removed, unless the owner explicitly ends the replacement rule. For
  reviews still assigned to Codex, apply the replacement rule first. When its
  conditions are met, it takes precedence over the restored stop and
  no-substitution rules and over the numbered steps in "Security-blocked tasks".
  When carrying the rule forward, replace its sentence about a Claude refusal
  with "If a safeguard also refuses the Claude session, stop without retrying,
  rewording or switching sessions or providers. Preserve the evidence, park or
  hold the task under Step 1, and escalate directly to the owner under Step 3 of
  'Security-blocked tasks'." Put this pointer immediately before Step 1 under
  "Security-blocked tasks" in the Advisor part: "When OpenAI's content filter refuses a Codex review, apply the
  standing rule 'Claude review after a filter-refused Codex review' under
  'Standing owner rules' if its conditions are met. Otherwise apply the standing
  owner rules and any stop carried forward from the trial. Follow the numbered steps
  below where those rules permit."
  Before removing this paragraph, move the cleanup provision into a section
  under "Standing owner rules" titled "Refused cleanups". That section keeps the rule that
  no session retries or takes over a refused cleanup, and its exception for
  "Leftovers of finished reviews". Keep the cleanup exception
  at the head of "Security-blocked tasks" in the advisor part and link it to that
  section. In "Refusal" under "Temporary files" in the workflow, replace
  the references to "Refused steps" and "Plain second attempt" with a link to
  "Refused cleanups", and keep the instruction to stop without retrying.
  Keep the other edits of #936.

### Working rules from the owner (2026-11-15)

- `/tmp` is RAM-backed on this machine. Sessions put build directories on disk, in an
  ignored directory of their worktree (`build/TASK-ID/<session>/`) with `TMPDIR` set
  there, and follow the "Temporary files" section of the workflow. Name that
  directory in every assignment and review packet. The one exception is the
  temporary folder of the test command named in "Console socket tests of the
  host" in that section (owner decision of 20 December 2026).
- Unreviewed test source stays local.
- No proof record is written (owner decision of 6 December 2026), as "Proof
  records" in [the workflow](AGENT_WORKFLOW.md) says.

### Rules kept from the bounded authorizations (2026-11-17)

The task-specific authorizations of that date are in the
[checkpoint archive](https://github.com/Kernol12/subathon-bot-ai/blob/312d48705cc07b8455e72f680d977bc9b8c5bc57/progress/coordinator-checkpoint-archive.md). These parts apply to every
task:

- Since ADR-0014 a run script for one task needs no approval when it
  is routine run mechanics as [the advisor part](#advisor) defines
  them (it changes no test's isolation, needs no sandbox exception and weakens
  no check or assertion), stays in that task's ignored build folder and remains
  uncommitted and unused by CI. Escalate reusable tools, anything under
  `tools/`, committed scripts or tooling, and CI changes to the owner before
  authoring. The one exception is adding a suite to its existing CI job with
  its library-list entry, which is routine task work.
- Batch checkpoint updates into one documentation PR per stage, not per decision.
- Follow "Merge conflicts" in [the workflow](AGENT_WORKFLOW.md). The
  27 November shared-list exception for CI files stands there.

### Settled policy and prerequisites

[Owner decisions249](https://github.com/Kernol12/subathon-bot-ai/issues/249#issuecomment-6879902355): restrictive edits need management USE+GRANT scope;
untouched out-of-scope grants may remain, changed/newly exposed rights and every
shared-role account are checked. Automation needs author USE+GRANT and separate
sender checks; recheck at execution and hold after revocation. Full249 remains open;
identity251, delivery208/232 and UI424/473 retain their scope. Prefix1–10 migration
bytes are frozen; no new migration is assigned.

Do not reverify pre-MIGRATE-004 records.
