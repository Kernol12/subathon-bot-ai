# Twitch authorization clarifications, slice 1

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333) slice 1, Tier A, tests stage
([PR #1075](https://github.com/Kernol12/subathon-bot-ai/pull/1075)). Numbered clarifications of contract
r11 (PR #960 §2 and [the state contract](twitch-authorization-state-v1.md)), decided by advisor 333.30.
They add no behaviour beyond r11; each one makes an implied header entry explicit.

## C333-STAGE: the stage result carries the in-unit decision

`GrantStore::stage` returns `StageOutcome{StageResult result; std::optional<ManagementDecision> decision;}`
instead of a bare `StageResult`, so the audit fact's `decision_ref` comes from the in-unit check (reading
R333-P3, advisor 333.29; state §3: the pre-check "only avoids needless I/O").

`decision` is present exactly when a management unit with an authority check returns `committed`; it is absent for loads, for units without authority, and for every non-`committed` result. A `committed` management unit without a decision is a protocol-error completion and maps to `writer_terminal` (§3 matrix), because the service could not emit a correct audit fact.

## C333-CB: `submit_application` takes the setup context

`submit_application` takes `const ConnectorSetupContext &`, like `guidance` and `begin_authorization`.
It reads the configured `installation_callback_url` from that context on each call, never a URL retained
from an earlier `guidance` call. Basis: state §4 "Callback URL" ("Without one, `submit_application` and
`begin_authorization` refuse `callback_unconfigured`").
