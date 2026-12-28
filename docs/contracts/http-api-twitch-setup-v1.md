# HTTP API — Twitch setup v1, revision 3

[#1573](https://github.com/Kernol12/subathon-bot-ai/issues/1573) and
[#1657](https://github.com/Kernol12/subathon-bot-ai/issues/1657),
specification v0.45 §§10 and 14, AUTH-15 and INTEGRATION-01, decisions 961.1,
1573.1 to 1573.5, 1657.1 and 1657.2. Identity `subathon.http-api.twitch-setup.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). Revision 2 (#1657) adds the start
and the completion of the broadcaster link and the callback address. The server console can
still make the link too.

## 1. Routes and access

| Route | Request | 200 body | Fresh sign-in |
| --- | --- | --- | --- |
| POST `/api/v1/providers/twitch/application` | [TwitchApplicationRequest](../../schemas/http/api-v1/examples/twitch-application-request.json) | [TwitchSetupAccepted](../../schemas/http/api-v1/examples/twitch-setup-accepted.json) | yes |
| POST `/api/v1/providers/twitch/link/start` | [TwitchLinkStartRequest](../../schemas/http/api-v1/examples/twitch-link-start-request.json) | TwitchSetupAccepted | no |
| POST `/api/v1/providers/twitch/link/complete` | [TwitchLinkCompleteRequest](../../schemas/http/api-v1/examples/twitch-link-complete-request.json) | TwitchSetupAccepted | no |
| GET `/api/v1/providers/twitch/setup` | none | [TwitchSetup](../../schemas/http/api-v1/examples/twitch-setup-linked.json) | no |

Access and replies are those of [setup trial](http-api-setup-trial-v1.md) §1, with
the shipped listener limits named there. The GET follows
[setup status](http-api-setup-status-v1.md) §1. Append `api.twitch-setup.v1` last in
registry order and advertise it only with the verified edge and the family enabled.
Only the current enrolled owner is permitted.

All four routes check transport, session and pinned policy. One forwarded read-only
writer unit then resolves the session again and compares its account with the owner
of the combined permission graph. The transport refuses the application command with a
sign-in of five minutes or older before that unit. Refusals before acceptance:

| Condition | Reply |
| --- | --- |
| Body is no valid JSON text | 400 `invalid_encoding` or `invalid_json` |
| Missing, additional or wrong member | 400 `invalid_primitive` |
| `address` above 2,048 bytes | 413 `resource_limit` |
| Whole request above 4,096 bytes | 431 `resource_limit` |
| Session absent, invalid, expired or revoked | 401 `not_authorized` with the Bearer challenge |
| Origin or CSRF refused, or another account | 403 `not_authorized` |
| Application command with a valid session whose sign-in is too old | 403 `not_authorized` with `X-Subathon-Reauthenticate: 1` |
| Changed pin, unreadable session or graph, disabled capability | 503 `unavailable` |
| POST without a configured callback address | 503 `unavailable` |
| With a callback address: server stopping, or without credential key or ready Twitch service | 503 `unavailable` |

A stopped timer clock blocks none of the routes.

If the outcome of the unit is unknown, the command is not handed over. No reply is sent and
the connection closes at once. If the server cannot take the unit, it answers 503
`unavailable` at once.

## 2. Accepted commands

Twitch can take half a minute, so no command waits for it. On Qt, after the unit
and the checks above, a POST is decided in this order:

1. Twitch setup not ready: 503 `unavailable`.
2. A command runs, or `expected_revision` differs from the current revision: 409
   `conflict`. Nothing changes.
3. Otherwise the revision goes up by one, the command is marked as running and handed
   to the authorization thread. The reply is 200 with the closed body
   `{"revision":"<new>"}`. It says only that the command was accepted.
   A healthy broadcaster can join an event already running with StreamElements when the server
   made the callback URL. A linked account can still be waiting for a live connection.

The result arrives in memory together with the facts read after it. The
[state read](#4-state-read) shows it. Every way out of a command has a result, so
none stays running. If only the facts cannot be read or handed over, the result still
arrives and the former facts stay until the next refresh, about a second later. One end
cannot be reported: the server, and with it the authorization thread, stops while a command
runs. Then the routes answer 503, and the next server start reads what is stored.

The owner check runs again before the first request to Twitch and inside the writing unit
([Twitch authorization](twitch-authorization-state-v1.md) §3). A session that ends in
between stores nothing, and the result is `denied` on every path that would write. A check
that ends before a write keeps its own result, such as the same pair again or a refusal by
Twitch.

`revision` is a decimal string without leading zeroes, held in memory only. At every
server start it begins at a random whole number from 1 to 2^62. Each accepted command
adds one. A console command does not count. Clients take the first value from the state
read and expect no fixed one.

This family is an exception to [HTTP API v1](http-api-v1.md) §5: a request carries
`expected_revision` but no `operation_id`, and no receipt is kept. A 503 carries only
`unavailable` and does not prove that the command was not accepted. After a 503 or a lost
reply the client reads the state. It shows what is true now, not whose command it was.
Repeating the request gives 409 if it was accepted.

## 3. Commands

### 3.1 Enter the application

The closed body has the three required string members `expected_revision`, from "1"
through "9223372036854775807", and `client_id` and `client_secret`, each 1 to 256 bytes
of UTF-8. Twitch checks the pair before it is stored. The same pair again is checked,
but neither stored nor audited. Another client ID or secret replaces the stored pair
and makes an existing link `link_again` with `application_changed`.

### 3.2 Start the link

The closed body has `expected_revision` and the required `replace_account`, true or false.
The command begins the link of the broadcaster, with the intent `replace_account` for true
and `link` for false. After a start that succeeded, the state read gives Twitch's address,
which the owner opens in a browser. With false, another Twitch account than the linked one is
refused at the completion as `account_changed`. A new start ends the earlier attempt. A start
that is refused leaves it as it was.

### 3.3 Complete the link

The closed body has `expected_revision` and `address`: the whole address to which Twitch
sent the browser, 1 to 2,048 bytes of UTF-8 with a `?`. The server uses the text between the
first `?` and the first `#` after it, in the order of
[Twitch authorization](twitch-authorization-state-v1.md) §7.

An attempt belongs to the session that started it. For an attempt of another session or of
the console the result is `unknown_state`, and the attempt is not used up. The console
completes any attempt, as before. If the configured callback address is so long that no
query fits into the 2,048 bytes, only the console can complete the link.

## 4. State read

The GET contacts no provider and never waits for the authorization thread. It is
composed on Qt from the facts which that thread has reported. All members of the closed
[TwitchSetup](../../schemas/http/api-v1/api.json) object are required.

Without a configured callback address the answer comes from the server file alone: revision
"1", application `unknown`, link `uncertain`, attempt `none` and every other value null.
`unknown` and `uncertain` mean here "not read", not a state of the link.

| Member | Value |
| --- | --- |
| `revision` | Current revision |
| `application` | `checking` while an application command runs, otherwise `none`, `ready`, `unreadable`, or `unknown` before the stored record has been loaded |
| `link.state` | `none`, `linked`, `link_again`, `unverified` or `uncertain` for the broadcaster |
| `link.reason` | `rejected`, `application_changed`, `refresh_uncertain` or null |
| `link.login` | The login stored with the link, in every state in which the server has it, so also for `link_again`; otherwise null |
| `attempt` | `state` `none`, `waiting` or `expired`, and `address`, text or null, as below |
| `callback_address` | The exact configured callback address, or null when none is configured |
| `last_command` | null before the first command of this server run, otherwise the three members below |
| `last_command.kind` | `application`, `start` or `complete` |
| `last_command.state` | `running` or `done` |
| `last_command.refusal` | null while running and after success, otherwise the name of the `Refusal` in `twitch_authorization.hpp`. `sign_in_unavailable` and `binding_mismatch` do not occur |

`attempt.address` is Twitch's address of a
[waiting attempt](../../schemas/http/api-v1/examples/twitch-setup-waiting.json), only for the
session that started it. Another session of the owner sees `waiting` and null. An attempt
expires 600,000 ms after its start, and also when the elapsed time is unknown. The state
read shows that after at most about one second. An attempt of the console reads as `none`
and null. A completion that used the attempt up leaves `none`, whatever its result.

`callback_address` is no secret. Only the owner reads it, before the application is entered.
It is another value than `attempt.address` and says nothing about an attempt of the console.

`store_failed` also stands for a write whose outcome is unknown. After it the state read can
be unavailable until the next server start, which reads what is stored.

[Before the setup](../../schemas/http/api-v1/examples/twitch-setup-empty.json) nothing
is stored and no command has run.

## 5. Secrets

HTTP API v1 §4.1 names what this family may carry. `client_secret` is never sent back.
No secret, address, `state` value, digest, session or account reference appears in a log
line, error or exception text. An audit row names the account only as its principal
([management audit](twitch-management-audit-v1.md)) and holds none of the others. The one
exception is `attempt.address` in the state read of its own session. `callback_address` is
not one of these values. The routes wipe their own copies of the body, the secret and the
pasted address on every path, also on 401, 403, 409 and 503. The server's copies of
`attempt.address` on Qt and on the authorization thread are wiped once the attempt is used
up, expired or replaced.

Not wiped are the copies of the request body in the shared transport and the Host's command
queue (`server/src/api_host_drogon.cpp`), and the JSON text and reply buffers of a state
read with `attempt.address`. [#1672](https://github.com/Kernol12/subathon-bot-ai/issues/1672)
covers them.
