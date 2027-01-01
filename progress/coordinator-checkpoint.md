# Coordinator checkpoint

Owner: Kernol12. Issues own brief/status/prerequisites; PR comments own reviews.
Complete specification v0.45, all seven integrations and all three FX providers
remain release scope. This file holds current state only. The rules are in
[AGENTS.md](../AGENTS.md), [the workflow](../docs/AGENT_WORKFLOW.md) and
[the coordination page](../docs/COORDINATION.md); a note of current state here
grants no authorization.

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

- Coordinator: `mcp:launch:27cf334ed2b04032276fdcf6fb9b896c3f690dee198a73069d437f89136777ca`
  ("Subathon Bot Coordinator 2027-01-01").
- Advisor: `mcp:launch:69e09518c96513793584b272949fb77c33e448262eadcee75da4ebde61bd2c2e`
  ("Coordinator Auto-Advisor 2027-01-01").

The owner approved both threads on 1 January 2027. The former threads are no longer
listed and stay stopped: coordinator `89e19235-adf5-4aed-b6d0-875a60ad19fc`
("Subathon Bot Coordinator 2026-12-06") and advisor
`b65a0541-55f4-4c3e-8aaa-6943c8f1f548` ("Coordinator Auto-Advisor 2026-12-06"),
and before them coordinator
`mcp:launch:2fa6f2e22770f2c9b846c77adbf0249298d0204fbf305d3f905ec298dc0f05e0`
("Subathon Bot Coordinator 2026-11-29 (Claude)") and advisor
`mcp:launch:12ffde70f0dff8951bf9974306820d3a8fe79bfb5e86718338325d950115fa03`
("Coordinator Auto-Advisor 2026-11-23").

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

## Desktop target

Owner decision of 2026-12-19, 18:23 CET (owner item EJ, process thread, quoted
verbatim): "EJ: A, #430." The desktop target for the pick order in
[AGENTS.md](../AGENTS.md) is now
[#430 DESKTOP-010](https://github.com/Kernol12/subathon-bot-ai/issues/430)
(advisor board.182, #430 comment 7871434937). It replaces #412, which is closed.

## Cache folder

The cache folder of "Temporary files" in the workflow is
`/mnt/data/cache/subathon-bot-ai` on this machine: `ccache/` holds the compiler
cache and `downloads/` holds downloaded libraries and tools.

## Running trials

"Codex authors and helpers" with its fourth slot, in
[the coordination page](../docs/COORDINATION.md): the advisor's report with the
options to keep, widen or end it is due three working days after the merge of
#1166, on 9 December 2026.
