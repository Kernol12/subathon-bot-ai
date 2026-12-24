# HTTP API — Twitch setup v1, revision 1

[#1573](https://github.com/Kernol12/subathon-bot-ai/issues/1573),
specification v0.45 §§10 and 14, AUTH-15 and INTEGRATION-01, decisions 961.1
and 1573.1 to 1573.5. Identity `subathon.http-api.twitch-setup.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). Starting and completing
the link over HTTP is [#1657](https://github.com/Kernol12/subathon-bot-ai/issues/1657).
Until then the server console makes the link.

## 1. Routes and access

| Route | Request | 200 body | Fresh sign-in |
| --- | --- | --- | --- |
| POST `/api/v1/providers/twitch/application` | [TwitchApplicationRequest](../../schemas/http/api-v1/examples/twitch-application-request.json) | [TwitchSetupAccepted](../../schemas/http/api-v1/examples/twitch-setup-accepted.json) | yes |
| GET `/api/v1/providers/twitch/setup` | none | [TwitchSetup](../../schemas/http/api-v1/examples/twitch-setup-linked.json) | no |

Access and replies are those of [setup trial](http-api-setup-trial-v1.md) §1, with
the shipped listener limits named there. The GET follows
[setup status](http-api-setup-status-v1.md) §1. Append `api.twitch-setup.v1` last in
registry order and advertise it only with the verified edge and the family enabled.
Only the current enrolled owner is permitted.

Both routes check transport, session and pinned policy. One forwarded read-only
writer unit then resolves the session again and compares its account with the owner
of the combined permission graph. The transport refuses a POST with a sign-in of
five minutes or older before that unit. Refusals before acceptance:

| Condition | Reply |
| --- | --- |
| Invalid body | 400 `invalid_primitive` |
| Session absent, invalid, expired or revoked | 401 `not_authorized` with the Bearer challenge |
| Origin or CSRF refused, or another account | 403 `not_authorized` |
| POST with a valid session whose sign-in is too old | 403 `not_authorized` with `X-Subathon-Reauthenticate: 1` |
| Changed pin, unreadable session or graph, disabled capability | 503 `unavailable` |
| Server stopping, or without credential key, callback address or ready Twitch service | 503 `unavailable` |

A stopped timer clock blocks neither route.

If the outcome of the unit is unknown, the command is not handed over.

## 2. Accepted commands

Twitch can take half a minute, so no command waits for it. On Qt, after the unit
and the checks above, a POST is decided in this order:

1. Twitch setup not ready: 503 `unavailable`.
2. A command runs, or `expected_revision` differs from the current revision: 409
   `conflict`. Nothing changes.
3. Otherwise the revision goes up by one, the command is marked as running and handed
   to the authorization thread. The reply is 200 with the closed body
   `{"revision":"<new>"}`. It says only that the command was accepted.

The result arrives in memory together with the facts read after it. The
[state read](#4-state-read) shows it. Every way out of a command has a result, so
none stays running. The owner check runs again before the first request to Twitch and
inside the writing unit ([Twitch authorization](twitch-authorization-state-v1.md) §3).
A session that ends in between stores nothing and the result is `denied`.

`revision` is a decimal string without leading zeroes, held in memory only. At every
server start it begins at a random whole number from 1 to 2^62. Each accepted command
adds one. A console command does not count. Clients take the first value from the state
read and expect no fixed one.

This family is an exception to [HTTP API v1](http-api-v1.md) §5: a request carries
`expected_revision` but no `operation_id`, and no receipt is kept. After a lost reply
the client reads the state. Repeating the request gives 409 if it was accepted.

## 3. Enter the application

The closed body has the three required string members `expected_revision`, from "1"
through "9223372036854775807", and `client_id` and `client_secret`, each 1 to 256 bytes
of UTF-8. Twitch checks the pair before it is stored. The same pair again is checked,
but neither stored nor audited. Another client ID or secret replaces the stored pair
and makes an existing link `link_again` with `application_changed`.

## 4. State read

The GET contacts no provider and never waits for the authorization thread. It is
composed on Qt from the facts which that thread has reported. All members of the closed
[TwitchSetup](../../schemas/http/api-v1/api.json) object are required.

| Member | Value |
| --- | --- |
| `revision` | Current revision |
| `application` | `checking` while an application command runs, otherwise `none`, `ready`, `unreadable`, or `unknown` before the stored record has been loaded |
| `link.state` | `none`, `linked`, `link_again`, `unverified` or `uncertain` for the broadcaster |
| `link.reason` | `rejected`, `application_changed`, `refresh_uncertain` or null |
| `link.login` | The login stored with the link, in every state in which the server has it, so also for `link_again`; otherwise null |
| `attempt` | `state` `none`, `waiting` or `expired`, and `address`, text or null. Until #1657 always `none` and null, also while an attempt of the console waits |
| `last_command` | null before the first command of this server run, otherwise the three members below |
| `last_command.kind` | `application`, `start` or `complete` |
| `last_command.state` | `running` or `done` |
| `last_command.refusal` | null while running and after success, otherwise the name of the `Refusal` in `twitch_authorization.hpp`. `sign_in_unavailable` and `binding_mismatch` do not occur |

`store_failed` also stands for a write whose outcome is unknown. The next server start
reads what is stored.

[Before the setup](../../schemas/http/api-v1/examples/twitch-setup-empty.json) nothing
is stored and no command has run.

## 5. Secrets

HTTP API v1 §4.1 names what this family may carry. `client_secret` is never sent back.
No secret, address, `state` value, digest, session or account reference appears in a log
line, error or exception text. An audit row names the account only as its principal
([management audit](twitch-management-audit-v1.md)) and holds none of the others. The route wipes its own copies on every path,
also on 401, 403, 409 and 503. The copies of the request body in the shared transport and
the Host's command queue (`server/src/api_host_drogon.cpp`) are not wiped. A follow-up
issue covers them.
