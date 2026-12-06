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

Owner decisions of 2026-12-03. The desktop target for the pick
order in [AGENTS.md](../AGENTS.md) is
[#412](https://github.com/Kernol12/subathon-bot-ai/issues/412). Its first slice,
the desktop shell without login,
[#1154](https://github.com/Kernol12/subathon-bot-ai/issues/1154), is one of its
prerequisites; finishing #1154 does not end the priority for the other tasks that
#412 depends on. Only the owner changes the target.

## Cache folder

The cache folder of "Temporary files" in the workflow is
`/mnt/data/cache/subathon-bot-ai` on this machine: `ccache/` holds the compiler
cache and `downloads/` holds downloaded libraries and tools. It is never cleaned
per task, and sessions put nothing else there.

## Running trials

"Codex authors and helpers" with its fourth slot, in
[the coordination page](../docs/COORDINATION.md): the advisor's report with the
options to keep, widen or end it was due three working days after the merge of
#1166, on 9 December 2026. Only the owner ends it.
