# Coordinator checkpoint

Owner: Kernol12. Issues own brief/status/prerequisites; PR comments own reviews.
Complete specification v0.45, all seven integrations and all three FX providers
remain release scope. The standing owner rules below were each decided by the owner
and apply as written; a note of current state here grants no authorization.

## Current work

Use the [Subathon bot ai development board](https://github.com/users/Kernol12/projects/1)
for the queue, status and owner holds. [AGENTS.md](../AGENTS.md) defines task
selection and slot limits. Issue comments retain task-specific
decisions and review chronology. History that left this file on 2026-11-27 is in the
[checkpoint archive](https://github.com/Kernol12/subathon-bot-ai/blob/312d48705cc07b8455e72f680d977bc9b8c5bc57/progress/coordinator-checkpoint-archive.md).

## Current coordinator and advisor threads

Sessions check the sender of a publication request against this list
([AGENTS.md](../AGENTS.md), "Work protocol"). Update it when either thread is
replaced.

- Coordinator: none.
- Advisor: none.

The owner stopped the former threads on 6 December 2026 and starts new ones. Until
a pull request names the new threads here, no thread is the coordinator or the
advisor for any rule that refers to this list. The former threads are no longer
listed and stay stopped: coordinator
`mcp:launch:2fa6f2e22770f2c9b846c77adbf0249298d0204fbf305d3f905ec298dc0f05e0`
("Subathon Bot Coordinator 2026-11-29 (Claude)") and advisor
`mcp:launch:12ffde70f0dff8951bf9974306820d3a8fe79bfb5e86718338325d950115fa03`
("Coordinator Auto-Advisor 2026-11-23").

## Standing authorization — continuous coordination (2026-11-18)

The owner replaced the former “merge, then STOP” instruction. Continue through
both stages, reviews, observed intended red, implementation, checks and
protected merge without routine permission pauses. After the protected merge of a
task's last stage, close the issue, update its board status, and select the next
task under [AGENTS.md](../AGENTS.md).
Apply the workflow tier; report each merge briefly and continue without awaiting
a reply. The original [#278 handover](https://github.com/Kernol12/subathon-bot-ai/issues/278#issuecomment-6930279142)
remains historical technical context, not a continuing stop directive.

Since 2026-11-23, questions go to the advisor under
[docs/ADVISOR.md](../docs/ADVISOR.md), which lists what still reaches the owner.
An explicit owner stop always applies. Ask with options and a recommendation,
while continuing independent work not blocked. Pre-build/test CI infrastructure
allows one recorded rerun; routine in-scope choices, self-caught mistakes and
filing planned issues are not stops.

**Test runs.** Since [ADR-0014](../docs/decisions/0014-plain-test-runs-and-leaner-tasks.md)
a credited pass is required CI on the reviewed head and intended red is one plain
local run recorded in the PR with commit, command and failure summary. A suite that
no CI job runs joins a CI job in its implementation PR. The former standing
test-binary admission, its `readelf` rules and the pinned local runs are retired;
their records keep their recorded meaning. No merge hold or pin is set for a test
run. The #588 merge hold of 2026-11-25 is released.

Before the first review packet for either stage, run each candidate suite once
([AGENT_WORKFLOW](../docs/AGENT_WORKFLOW.md)); these runs earn no test evidence.

Test processes and their children run without a process file-size limit.
The owner’s BUILD-002 diagnostic reproduced SIGXFSZ at a 1,048,576-byte
SQLite WAL under an inherited cap. The original
`example8_twoEvents` observation remains in the ledger as a harness fault.

### Structure review of `199dc02` (owner decision 2026-11-18)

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

## Open tasks with entries in the archive

The [checkpoint archive](https://github.com/Kernol12/subathon-bot-ai/blob/312d48705cc07b8455e72f680d977bc9b8c5bc57/progress/coordinator-checkpoint-archive.md) holds the handover of
2026-11-21, the ADR-0012 decision for APITEST-015, the bounded authorizations of
2026-11-17 and the API-011 capability map. Its text is unchanged and keeps its
recorded meaning. Before starting or resuming one of these open tasks, read its entry
there together with the issue:

- [#288 API-006](https://github.com/Kernol12/subathon-bot-ai/issues/288),
  [#318 STORAGE-003](https://github.com/Kernol12/subathon-bot-ai/issues/318) and
  [#272 SESSION-007](https://github.com/Kernol12/subathon-bot-ai/issues/272):
  frozen contracts, pins and resume conditions in "Handover (2026-11-21)".
- [#509 DEPLOYMENT-001](https://github.com/Kernol12/subathon-bot-ai/issues/509): the
  [deployment gate](https://github.com/Kernol12/subathon-bot-ai/issues/509#issuecomment-7061016580)
  that the #272 row of "Handover (2026-11-21)" links. Under owner decision 110C the
  deployment owner supplies the evidence that the server and the rotation console use
  the same lock and database and exclude concurrent access.
- [#320 STORAGE-004](https://github.com/Kernol12/subathon-bot-ai/issues/320),
  [#221](https://github.com/Kernol12/subathon-bot-ai/issues/221),
  [#774](https://github.com/Kernol12/subathon-bot-ai/issues/774),
  [#776](https://github.com/Kernol12/subathon-bot-ai/issues/776) and
  [#777](https://github.com/Kernol12/subathon-bot-ai/issues/777): order and gates in
  "Historical continuation after ACCT-007 (2026-11-21)".
- [#588 SESSION-010](https://github.com/Kernol12/subathon-bot-ai/issues/588) and its
  slices: the verified Caddy readback in "Historical continuation after ACCT-007
  (2026-11-21)" and the malformed-input stop limit under "Provider safeguards".
- [#689 APITEST-018](https://github.com/Kernol12/subathon-bot-ai/issues/689): the
  historical gate note in "Bounded owner authorizations (2026-11-17)".
- [#560 API-010](https://github.com/Kernol12/subathon-bot-ai/issues/560): the reply
  rule and its criterion in "ADR-0012 decision for APITEST-015 (2026-11-16)".
- [#292 API-008](https://github.com/Kernol12/subathon-bot-ai/issues/292) and #560:
  "API-011 capability map".
- Kept worktrees, backups and local evidence of 2026-11-21: "Local evidence" in
  "Handover (2026-11-21)".

Where the archive names a procedure that was retired later, such as the night order
or the local test-binary admission, the current rules in [AGENTS.md](../AGENTS.md) and
[the workflow](../docs/AGENT_WORKFLOW.md) apply.

## Parallel work and standing CI rerun rule

- The board carries work status and the [root instructions](../AGENTS.md) set
  slot limits. Keep concurrent tasks out of each other's owned files. The
  coordinator is the only writer of shared CMake, CI, the acceptance map and the
  checkpoint. Being the writer is no permission: a CI or `tools/` change other
  than routine suite enrolment, and a change to a rule for agents, need the owner
  first.
- Serialize local test execution. Builds and
  reviews may overlap. At a provider limit, pause and retry the same provider
  on the next active turn.
  Follow "Provider usage limits" in [docs/ADVISOR.md](../docs/ADVISOR.md) for
  the advisor's hourly resume attempts. While "Codex authors and helpers" is in
  force, "Reviews come first" governs those hourly Codex attempts across all
  tasks, including ready reviews in ordinary slots on their existing
  allocations.
- Main CI stops new work on a build or test failure. A failure in
  **Prepare authenticated Ubuntu package acquisition** before build or test
  does not stop new work. The authorized [main rerun](https://github.com/Kernol12/subathon-bot-ai/pull/714#issuecomment-6993941079)
  passed after the original APT timeout on `c8674545`.
- A failed setup step is re-run only as [docs/CI.md](../docs/CI.md) says (owner
  decision 1125.8): only for a 5xx from the snapshot service, at most three
  manual re-runs per head commit, each recorded on the PR, and a third failed
  attempt goes to the advisor. That rule replaces the earlier limits in this
  file.

Keep credentials and supporter data out of source, fixtures, reports and HTML.
Use synthetic or redacted fixtures. Live chat and payment side effects need
separate owner authorization.

## Standing owner rules for this path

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
the sites checked. Since the sweep rule in [the workflow](../docs/AGENT_WORKFLOW.md)
(owner decision, 2026-12-03), a later finding of the same class is no longer a
non-blocking follow-up by default: it is judged under the normal blocker rules, and a
blocking one stays open. It is recorded as a sweep miss when it meets the workflow's
definition of the same kind and the sweep table left out its place. Put the class audit and the sweep rule into every
review packet and fix assignment.

**Failed CI runs and re-runs** ([rule](https://github.com/Kernol12/subathon-bot-ai/issues/616#issuecomment-6921048499)). An author's handback lists every failed
CI run on its branch with the cause. No author re-runs a failed required check
without the coordinator's say. The review packets name those runs. Never merge on a
green re-run of a failed check; find the cause first. The one re-run that is
allowed is the setup re-run in [docs/CI.md](../docs/CI.md). A change to a frozen
test follows "Test-first and review gates" in [AGENTS.md](../AGENTS.md): the
advisor may approve the correction of a genuine test defect, with an independent
test review and fresh intended red, and a change that makes a test easier to pass
is the owner's decision.

**Fix rounds (owner clarification, 2026-11-18).** Each separately reviewed revision,
including a coordinator integration revision, has its own two fix rounds. After a
fix round, verify the changed commit and the dispositions of the findings. New
defects found after a fix round on that same revision go into its next fix round.
Findings from the first review of a new revision use
the new revision's fix rounds. A fix commit sent for re-check is not a new revision
and starts no new count. Who approves a round beyond the second is set by "Fix
rounds" in [the workflow](../docs/AGENT_WORKFLOW.md): the advisor for rounds three
to five and for small rounds six to ten, the owner for every other round. That rule
replaces the instruction of 2026-11-18 to ask the owner before a third round. The
other stop rules continue to apply.

**Desktop target (owner decisions, 2026-12-03).** The desktop target for the pick
order in [AGENTS.md](../AGENTS.md) is
[#412](https://github.com/Kernol12/subathon-bot-ai/issues/412). Its first slice,
the desktop shell without login,
[#1154](https://github.com/Kernol12/subathon-bot-ai/issues/1154), is one of its
prerequisites; finishing #1154 does not end the priority for the other tasks that
#412 depends on. Only the owner changes the target.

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

**Roles and providers — Claude trial (owner decision, 2026-11-29).** The owner
approved this trial with the words "plan yes, switch when ready". While this
paragraph stands, it replaces the three paragraphs above ("Provider flags", "Roles
and providers — default restored" and "Codex model") wherever they differ from it.
By the owner's decision of 6 December 2026 this paragraph is the normal rule and
no longer a trial, and the three paragraphs above stay replaced. Its item "Codex
authors and helpers", with the fourth slot, remains a trial with its own report.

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
- **Roles.** The coordinator is a Claude thread. Claude sessions author, fix,
  investigate and measure. Codex sessions only review, except as "Codex authors
  and helpers" below allows.
- **Reviews.** Tier A keeps its order: a Claude initial review, a Codex
  verification and a Claude closing review, with the fixes written by a Claude
  author. Tier B is one Codex review.
- **Independence.** Each new review assignment and each investigation goes to a
  fresh session that is neither the coordinator thread nor a session that authored
  or fixed the work under review. In tier B the same reviewer session re-checks
  the fixes. In tier A the closing review goes to a separate fresh session. In
  tier A, the pull request lists as authors every session that wrote any part of
  the stage, including the coordinator thread when it wrote part of it.
- **Models.** Starting with the owner's decision of 2026-11-30 ("Sol for all
  reviews", after the review-cost test of five review pairs), every new Codex
  review assignment uses `gpt-6.2-sol`, as "Codex model" above says. This covers
  tier B reviews and tier A verifications. A review that started on
  `gpt-6.2-astra` before that decision stays valid and needs no rerun because of
  the model change alone. When such a review still owes a re-check, the same
  reviewer session does it on its original model. The owner has named no Claude
  model.
  The coordinator thread was created on `claude-opus-5-5`, and the coordinator
  records the actual provider and model of every author and reviewer session, as
  before.
- **A Codex review at a usage limit.** The review waits and other authorized work
  continues. "Provider usage limits" in [docs/ADVISOR.md](../docs/ADVISOR.md)
  applies unchanged. While "Codex authors and helpers" below is in force,
  "Reviews come first" there governs the hourly Codex attempts across all
  tasks: ready Codex reviews go first on their existing allocations, including
  reviews of tasks in ordinary slots. The Codex gate stays pending, and this paragraph gives no
  permission to replace it with a Claude review. If the owner decides otherwise
  for one tier A review, the pull request links that decision.
- **Refused steps.** One rule covers both providers and every role. When a
  provider's safeguard, approval review or permission check refuses an otherwise
  authorized step, no session retries it, rewords it, works around it or moves it
  to another provider or session. The only exceptions are these items after this
  one: "Plain second attempt", "Claude review after a filter-refused Codex
  review" and the takeover in "Codex authors and helpers". When this rule requires a stop, the coordinator records the
  exact step,
  preserves the evidence and parks the task, as step 1 of "Security-blocked tasks"
  in [docs/ADVISOR.md](../docs/ADVISOR.md) says, and the advisor escalates the step
  to the owner under its digest rules. For cleanups, the cleanup provision
  applies in place of parking: if the refused step is any build
  clean, a worktree removal or a branch deletion under "Temporary files" in
  [the workflow](../docs/AGENT_WORKFLOW.md), the coordinator stops that cleanup,
  leaves the tree, worktree or branch in place, records the exact step and
  preserves the evidence. The advisor escalates the refusal to the owner under
  the digest rules. The task is not parked for it and may continue if it is
  otherwise authorized to proceed. A refused
  step is not a usage limit and is
  never resumed by the hourly attempt. A refused Codex review leaves its gate
  pending like one at a usage limit, unless "Claude review after a filter-refused
  Codex review" applies to it. While the trial stands, for a refused step
  this rule takes the place of steps 2 to 4 of "Security-blocked tasks" and of the
  sentence in point 2 of
  [ADR-0014](../docs/decisions/0014-plain-test-runs-and-leaner-tasks.md) by which
  the advisor starts a Claude track: no Claude track and no Junie run is assigned
  a refused step, apart from the one Claude review that item allows and the one
  Claude takeover that "Codex authors and helpers" allows. For
  restricted material that no provider has refused, follow
  the pre-refusal procedure in "Security-blocked tasks" in the advisor page,
  including the evidence limits in step 2 and escalation to the owner if the
  Claude track's safeguards prevent the step from proceeding.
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
  permission check, or to any step that is not a review. One Claude review then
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
  #685, #765, #776, #834, #837, #893). This item opens Codex authoring only where
  no such refusal is on record.
  - **Kinds of work.** The trial knows five kinds: (1) calculations in `core/`
    and their tests; (2) exchange rates and valuations; (3) the desktop shell and
    its screens; (4) documentation and contract wording; (5) cleanup planning.
    Build and CI files are not a kind: process, CI and `tools/` changes keep the
    owner rule in [AGENTS.md](../AGENTS.md), and the coordinator keeps the shared
    CMake, CI, acceptance map and checkpoint, as "Parallel work" above says. One
    narrow exception to the kinds check exists: adding the stage's suite to its
    existing CI job with its library-list entry. The assignment records those
    paths, and the coordinator makes or integrates that edit in the shared
    files, as for any author. Every other CI or `tools/` change in a stage means
    the stage does not qualify.
  - **Which stages qualify.** Before assigning a stage, the coordinator lists in
    the assignment on the issue the files the stage changes, the files and
    behaviour the author must understand to do it (tests, fixtures and build
    files included), every kind above that applies, the tier and the reviewers.
    The stage qualifies only when all of that, apart from the recorded CI
    enrolment paths named above, lies in kinds 1 to 4 and none of it touches: authentication, sessions, credentials, tokens or permissions;
    the HTTP host, its sockets, parsing or lifecycle; ingress or the proxy; SQL
    migrations, recovery or the single writer; the persisted rule chain; a
    provider connector; restricted material; a task or file with a recorded
    refusal. When in doubt the stage does not qualify. When the author finds
    that it needs a file or behaviour outside the recorded list, it stops and
    reports, and the coordinator reassesses before any further work (for a task
    in the fourth slot, "Fourth slot" applies before a replacement author
    starts); a stage
    that no longer qualifies goes to a fresh Claude author as an ordinary
    reassignment. Both assignments are recorded in the handoff, and every
    session that wrote any part of the stage is listed as an author, in tier A
    also in the pull request.
  - **Reviews.** The assignment records the review sequence for the stage's
    tier. A takeover or reassignment keeps that sequence. When the tier is
    raised under "Review tiers" in [the workflow](../docs/AGENT_WORKFLOW.md),
    the coordinator updates the assignment and obtains the reviews of the
    higher tier. A stage started with a Codex author follows the default split
    under "Roles and providers — default restored": tier A is a Claude initial
    review, a Codex verification and a Claude closing review; tier B is one
    Claude review; tier C keeps its checks-only rule. It keeps that sequence
    after a Claude takeover or reassignment, and later fixes on a stage with
    both a Codex and a Claude author go to a Claude author. A stage started
    with a Claude author follows the Claude trial unchanged, also when it would
    have qualified, and its fix rounds stay with a Claude author.
    "Independence" applies unchanged: a tier A verification goes to a fresh
    Codex session that did no authoring, fixing or helper work on the task, and
    no session that authored, fixed or helped on the task reviews or verifies
    it. "Claude review after a filter-refused Codex review" applies unchanged
    to a refused Codex verification.
  - **Helpers.** A Codex session may do read-only helper work: for a qualifying
    stage, the table of places the sweep rule asks for, a re-run of probes or
    mutants that already exist with their recorded commands, and a read-back of
    CI results; and under the kind "cleanup planning", a read-only cleanup plan.
    A helper inspects and reports. It changes no tracked file, deletes nothing,
    merges nothing, pushes nothing and decides nothing. The coordinator alone
    runs an authorized cleanup, as "Temporary files" in
    [the workflow](../docs/AGENT_WORKFLOW.md) says, and a refused cleanup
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
    as OpenAI's content filter, when the session had gone outside its recorded
    list, or when the refusal shows that the stage holds excluded work. Then
    "Refused steps" applies, the work is saved as "Provider flags" says, and
    the step goes to the owner. Otherwise:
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
      brief word for word, on the session's last local commit. For a task in
      the fourth slot, "Fourth slot" applies before that session starts. That session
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
  - **Two refusals close a kind.** Each refusal by OpenAI's content filter of a
    Codex author or helper session under this item counts once for every kind
    recorded in that session's assignment; a cleanup-only helper is recorded
    under cleanup planning. A refused Codex review or verification and a
    refusal of a Claude session do not count here. When a kind has two, the
    coordinator starts no further Codex author or helper in an assignment that
    records that kind, and the advisor says so in the owner's next digest. Only
    the owner reopens a kind.
  - **Reviews come first.** A waiting Codex review can not be replaced by
    Claude because of a usage limit, as "A Codex review at a usage limit" says.
    So the coordinator starts every ready Codex review before any new Codex
    author or helper. When Codex reports a usage limit, "Provider usage limits"
    in [docs/ADVISOR.md](../docs/ADVISOR.md) applies with one order: each
    hourly resume attempt goes first to the Codex reviews that are ready to
    run, on their existing allocations. If no Codex review is ready to run, and
    none is still running from a resume attempt, the hourly short resume goes
    to an existing paused Codex author or helper allocation, if there is one;
    that session continues only if the attempt shows that the limit has
    cleared. A new Codex author or helper starts only after the limit has
    cleared and the ready reviews have finished. A review held by a refusal is not waiting on capacity and
    does not block this. Meanwhile a stage that has not started may be assigned
    to a Claude author, recorded before it starts; a stage already started with
    a Codex author waits and is not moved.
  - **Fourth slot (owner decision, 2026-12-06).** The owner approved "a fourth
    slot that only a Codex-authored stage may use, as part of the trial, to be
    judged with it on Wednesday", with the words "codex slot yes", after the
    first stage under this item had waited 4 hours 28 minutes for a free slot
    (#1178, Ready 00:04, started 04:32 on 2026-12-06). It applies from the
    merge of the pull request that added this paragraph. While this item is in
    force, the coordinator may keep one task In progress beside the three that
    [AGENTS.md](../AGENTS.md) allows, under these conditions:
    - **Who may use it.** The task's current stage qualifies under "Which
      stages qualify" and was started with a Codex author under this item, with
      the assignment recorded on the issue before the start; "Record" below
      says what is recorded for the slot. A stage with a Claude
      author never uses the fourth slot.
    - **Counting.** Each In progress task counts in exactly one slot. At most
      three tasks hold ordinary slots and at most one holds the fourth slot.
      The different-module limit and the limit of one migration apply across
      all In progress tasks. The Parked limit, serialized local test execution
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
        [the workflow](../docs/AGENT_WORKFLOW.md), also when a tier B tests
        stage closes before implementation in the same PR, unless the next
        stage qualifies and starts in that turn with a recorded Codex author
        assignment, as "Reviews come first" allows;
      - when the stage stops qualifying under "Which stages qualify". The
        coordinator checks eligibility again after any recorded refusal, before
        an otherwise authorized replacement starts;
      - before any Claude session writes any part of the stage, including a
        fix, a takeover under "Claude takeover after a filter-refused Codex
        author or helper" and a shared-file edit written by the coordinator.
        Integrating an existing edit, reviewing and read-only help follow
        their existing role rules and do not by themselves release the slot;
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
  - **Report and end.** The advisor lists in every digest, by kind, the stages
    started with a Codex author, each filter refusal and takeover, and the fix
    rounds of each such stage. In each digest and in that report the advisor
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
    [the workflow](../docs/AGENT_WORKFLOW.md), in "Security-blocked tasks" in
    [docs/ADVISOR.md](../docs/ADVISOR.md) and in point 2 of ADR-0014, and every
    pointer to "Fourth slot": in the slot rule and the Parked rule of
    [AGENTS.md](../AGENTS.md), in "Task sequence" of the workflow, and in the
    turn check, "Day and night", "Security-blocked tasks" and "Provider usage
    limits" of docs/ADVISOR.md. It also removes the sentences that point to
    "Reviews come first" in "A Codex review at a usage limit" and in "Parallel
    work" above and in "Provider usage limits" of docs/ADVISOR.md.
- **Waiting reviews.** When any Codex review has waited more than five hours
  because of a usage limit or a refusal, the coordinator sends the advisor a note
  for the owner's next digest.
- **Ending the trial.** The owner made the Claude trial the normal rule on
  6 December 2026, and the report that stood here is dropped. This item applies
  only if the owner later returns to the earlier default. Ending it removes this paragraph and the three passages
  that point to it: in "Roles" of [the workflow](../docs/AGENT_WORKFLOW.md), at the
  head of "Security-blocked tasks" in [docs/ADVISOR.md](../docs/ADVISOR.md) and in
  point 2 of ADR-0014. It also applies the cleanup in "Report and end" of "Codex
  authors and helpers", including the removal of the fourth-slot rule and every
  pointer to it. It also lists the coordinator the owner then names. The
  three paragraphs above apply again. Before removing the trial
  paragraph, carry forward the stop in each still-open escalation for a step
  refused during the trial. Keep the exact refused step stopped across sessions,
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
  'Security-blocked tasks'." Put this pointer immediately before Step 1 in the
  advisor page: "When OpenAI's content filter refuses a Codex review, apply the
  standing rule 'Claude review after a filter-refused Codex review' in the
  checkpoint if its conditions are met. Otherwise apply the checkpoint's standing
  rules and any stop carried forward from the trial. Follow the numbered steps
  below where those rules permit."
  Before removing this paragraph, move the cleanup provision into a standing
  checkpoint section titled "Refused cleanups". That section keeps the rule that
  no session retries or takes over a refused cleanup. Keep the cleanup exception
  at the head of "Security-blocked tasks" in the advisor page and link it to that
  section. In both cleanup items under "Temporary files" in the workflow, replace
  the references to "Refused steps" and "Plain second attempt" with a link to
  "Refused cleanups", and keep the instruction to stop without retrying.
  Keep the other edits of #936.

## Working rules from the owner (2026-11-15)

- `/tmp` is RAM-backed on this machine. Sessions put build directories on disk, in an
  ignored directory of their worktree (`build/TASK-ID/<session>/`) with `TMPDIR` set
  there, and follow the "Temporary files" section of the workflow. Name that
  directory in every assignment and review packet.
- Unreviewed test source stays local.
- The cache folder of "Temporary files" in the workflow is
  `/mnt/data/cache/subathon-bot-ai` on this machine: `ccache/` holds the compiler
  cache and `downloads/` holds downloaded libraries and tools. It is never cleaned
  per task, and sessions put nothing else there.
- No proof record is written (owner decision of 6 December 2026), as "Proof
  records" in [the workflow](../docs/AGENT_WORKFLOW.md) says.

## Rules kept from the bounded authorizations (2026-11-17)

The task-specific authorizations of that date are in the
[checkpoint archive](https://github.com/Kernol12/subathon-bot-ai/blob/312d48705cc07b8455e72f680d977bc9b8c5bc57/progress/coordinator-checkpoint-archive.md). These parts apply to every
task:

- Since ADR-0014 a run script for one task needs no approval when it
  is routine run mechanics as [the advisor page](../docs/ADVISOR.md) defines
  them (it changes no test's isolation, needs no sandbox exception and weakens
  no check or assertion), stays in that task's ignored build folder and remains
  uncommitted and unused by CI. Escalate reusable tools, anything under
  `tools/`, committed scripts or tooling, and CI changes to the owner before
  authoring. The one exception is adding a suite to its existing CI job with
  its library-list entry, which is routine task work.
- Batch checkpoint updates into one documentation PR per stage, not per decision.
- Merge conflicts follow "Roles" in [the workflow](../docs/AGENT_WORKFLOW.md)
  (owner decision of 6 December 2026): the coordinator resolves them, except a
  conflict in a frozen test and a conflict in a CI file, which go to the owner.
  The exception of 2026-11-27 for entries that both sides added to the same list
  stands there. That rule replaces "Other shared-file conflicts still stop for
  owner" from the first item of that section.

## Settled policy and prerequisites

[Owner decisions249](https://github.com/Kernol12/subathon-bot-ai/issues/249#issuecomment-6879902355): restrictive edits need management USE+GRANT scope;
untouched out-of-scope grants may remain, changed/newly exposed rights and every
shared-role account are checked. Automation needs author USE+GRANT and separate
sender checks; recheck at execution and hold after revocation. Full249 remains open;
identity251, delivery208/232 and UI424/473 retain their scope. Prefix1–10 migration
bytes are frozen; no new migration is assigned.

Do not reverify pre-MIGRATE-004 records.
