# Twitch authorization clarifications, slice 1

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333) slice 1, Tier A, tests stage
([PR #1075](https://github.com/Kernol12/subathon-bot-ai/pull/1075)). Numbered clarifications of contract
r11 (PR #960 §2 and [the state contract](twitch-authorization-state-v1.md)), decided by advisors 333.30 to 333.34.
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

## C333-STATE: the authorization `state` encoding

Decided by advisor 333.32. State §7 fixes "32 random bytes, base64url" without fixing the padding.

`state` is the unpadded base64url encoding (RFC 4648 §5, no `=`) of 32 random bytes: exactly 43 characters from `[A-Za-z0-9_-]`. The callback compares the received `state` byte for byte with the recorded value; any other form, including a padded or standard-Base64 variant of the same bytes, is a mismatch (D2: ignored).

## C333-WB: a failing non-busy BEGIN

Decided by advisor 333.31. Neither the writer matrix nor state §3 maps these completions.

`not_started` with a work error of `sql_failure` or `result_limit` (a failing BEGIN that is not busy) is the "unit never began" row: `not_started` (loads: `load_failed`), recoverable. A writer that is unusable afterwards is reported by the next unit's completion under the existing rows.

## C333-ADM: writer admission refusals

Decided by advisor 333.33. State §3 maps only `shutting_down`; `writer-transactions-v1.md` defines the others.

**C333-ADM.** A writer admission refusal (the unit is never admitted; nothing runs or lands) maps as follows: `queue_full` → `not_started` (loads: `load_failed`), recoverable, never retried inside the same call; `not_open` → `writer_unavailable` (loads: `writer_unavailable`), store-unavailable until restart; `shutting_down`, `wrong_thread` and `invalid_work` → `writer_terminal`.

## C333-V11Q: when a loaded `04`'s V11 rewrite is staged

Decided by advisor 333.34. State §5 says the V11 write is staged, without fixing when.

**C333-V11Q** — A loaded `04`'s V11 write of `03`{refresh_uncertain} at g + 1 is a follow-up flow (§5 l.209): `start()` classifies the role `uncertain` and queues it, and the first `maintain` turn for that role stages it. A queued follow-up that is not yet staged is neither a flow in flight nor a held service unit for §4 single-flow admission (l.151). If a credential change commits first, the later staging fails its guard (`stale`) and reconciles to the stored `03` (l.175–176, §3).
