# HTTP API — StreamElements setup v1, revision 5

[#1652](https://github.com/Kernol12/subathon-bot-ai/issues/1652), specification v0.45
§§10 and 14, AUTH-15 and INTEGRATION-01, decisions 961.1 and 1652.1. Identity
`subathon.http-api.streamelements-setup.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). The console command
`streamelements-jwt` (`server/src/streamelements_console.hpp`) works until a channel is saved (§2).

## 1. Routes and access

| Route | Request | 200 body | Fresh sign-in |
| --- | --- | --- | --- |
| POST `/api/v1/providers/streamelements/token` | [StreamElementsTokenRequest](../../schemas/http/api-v1/examples/streamelements-token-request.json) | [StreamElementsTokenStored](../../schemas/http/api-v1/examples/streamelements-token-stored.json) | yes |
| POST `/api/v1/providers/streamelements/token/check` (§6) | [StreamElementsCheckRequest](../../schemas/http/api-v1/examples/streamelements-check-request.json) | [StreamElementsCheckResult](../../schemas/http/api-v1/examples/streamelements-check-result.json) | yes |
| GET `/api/v1/providers/streamelements/setup` | none | [StreamElementsSetup](../../schemas/http/api-v1/examples/streamelements-setup-stored.json) | no |

Access, headers and listener limits are those of [Twitch setup](http-api-twitch-setup-v1.md)
§1. Append `api.streamelements-setup.v1` last in registry order and advertise it only with
the verified edge and the family enabled. Only the current enrolled owner is permitted.

Only the token check in §6 asks StreamElements. POST /token is one writer unit that checks and
writes, and so is the read that stores a confirmed channel (§6). The GET is one read-only unit with the same session and owner check. It
never loads or decrypts the token.

| Condition | Reply |
| --- | --- |
| Body is no valid JSON text | 400 `invalid_encoding` or `invalid_json` |
| Missing, additional or wrong member, an empty token or a byte outside 0x21–0x7E | 400 `invalid_primitive` |
| `token` above 2,048 bytes | 413 `resource_limit` |
| Whole request above 4,096 bytes | 431 `resource_limit` |
| Session absent, invalid, expired or revoked | 401 `not_authorized` with the Bearer challenge |
| Origin or CSRF refused, or another account | 403 `not_authorized` |
| POST with a sign-in of the owner that is too old, at the transport or in the unit | 403 `not_authorized` with `X-Subathon-Reauthenticate: 1` |
| Another revision, a stored record that this key cannot open, or POST /token with a saved channel | 409 `conflict` |
| Changed pin, unreadable session or graph, disabled capability | 503 `unavailable` |
| POST /token without a configured Account ID | 503 `unavailable` |
| For the check, or with an Account ID: server stopping, no current time, or without credential key or ready provider setup | 503 `unavailable` |
| The write, its audit row or its commit failed | 503 `unavailable` |
| The server could not take the write, for example because its queue is full | 503 `unavailable` at once; nothing is stored |
| The outcome of the commit is unknown | No reply; the connection closes at once |

After no answer to a save the client reads the state (§3). This family has no 503 `outcome_unknown`.

## 2. Enter or replace the token

The closed body has two required string members: `expected_revision`, from "1" through
"9223372036854775807", and `token`, 1 to 2,048 bytes 0x21–0x7E. A longer token, up to 65,536
bytes, can be entered in the server console. The real length, form, expiry and channel of a
token are not known, so nothing else is checked.

Inside the unit the server checks in this order: pinned policy, session, current owner,
sign-in younger than 300,000 ms, a current time, provider setup ready, revision, stored
record. The first that fails decides, and nothing is stored.

As soon as a channel is saved (§6), POST /token gets 409 `conflict` and the console command
`unavailable`. Each reads the [saved section](sqlite-setup-sections-v1.md) in its own unit, so this
also holds for an entry that was already queued. Neither asks StreamElements.

The 200 body is `{"revision":"<new>"}`. It comes only after the acknowledged commit and means
that the token is **stored**. It does not say that StreamElements accepts it. The server then
ends the connection with the old token. It connects with the new one only when the new record
has loaded and intake is running. The same token with the current revision is stored again and
does the same.

A stored record that cannot be opened is not written over and not removed
([credential storage](server-credential-storage-v1.md)). A record of another key also counts
as unreadable. The state read tells this 409 from the one for a revision.
[#1572](https://github.com/Kernol12/subathon-bot-ai/issues/1572) owns removal and reset.

## 3. Revision and lost answers

`revision` is a decimal string without leading zeroes, held in memory only and separate from
the one of Twitch setup. At every server start it begins at a random whole number from 1 to
2^62. It goes up by one as soon as a write is staged. A console command does not count: the
console and the clients share the stored record, and the last write wins.

If the commit then fails, the 503 leaves the old token in place and the revision one higher,
so the client must read the state before it tries again.

This family is an exception to [HTTP API v1](http-api-v1.md) §5: a save carries
`expected_revision` but no `operation_id`, and no receipt is kept. A 503 carries only
`unavailable` and does not prove that nothing was stored, because the pin can change after
the commit. After a 503 or no answer the client reads the state. It shows what is true now,
not whose command it was. This read can answer 503 too, for example after an unknown commit.
Then the outcome stays open, and the client reads again when the server is available. It never
sends the token again by itself with a newly read revision.

While the server is available and the caller is still permitted, repeating a command that was
staged gives 409, so it never writes a second time or over a newer token. That includes a save (§6)
begun again with the old revision. Reading a stored save again instead shows its kept `stored` and
writes nothing. If the command never ran, the repeat runs.

## 4. State read

All members of the closed [StreamElementsSetup](../../schemas/http/api-v1/api.json) object
are required.

| Member | Value |
| --- | --- |
| `configured` | Whether the effective configuration has an Account ID |
| `revision` | Current revision |
| `token` | `none`, `stored`, `unreadable` or `unknown` |

`stored` says nothing about acceptance. Connection and health are in the
[provider status](http-api-provider-status-v1.md). `unknown` means that the record is not
loaded yet or that the load failed. From the acknowledged commit of a client on, the state is
`stored`, also before the next load. After a console entry it may be `unknown` until then.

Without an Account ID the answer comes from the effective configuration alone: `configured` false,
revision "1" and token `unknown`.
[Before the first entry](../../schemas/http/api-v1/examples/streamelements-setup-none.json)
the token is `none`.

## 5. Secrets and audit

The token is in no answer, URL, log line, audit row, error or exception text. The routes wipe
their own copies of the body and the token on every path, also on 401, 403, 409, 413 and 503.
Not wiped are the copies of the request body in the shared transport and the Host's command
queue (`server/src/api_host_drogon.cpp`);
[#1672](https://github.com/Kernol12/subathon-bot-ai/issues/1672) covers them.

Every save by a client or in the console appends one row to `subathon_identity_security_audit`
([identity storage](identity-storage-v1.md)). Commit the encrypted token, any new section and the
unchanged audit row together. Without its row no token is stored.

| Column | Value |
| --- | --- |
| `ordinal` | The next one. No room is `unavailable` |
| `category` | `streamelements_token_entered` if no record was stored before, otherwise `streamelements_token_replaced`, also for the same token |
| `operation_ref` | 32 fresh random bytes as 64 lowercase hex characters |
| `actor_ref` | The account of the client's session; NULL for the console |
| `target_ref` | `streamelements` |
| `subject_ref` | NULL |
| `utc_ms` | The current time of the entry |

A row without an actor comes from the server's console. The row never holds the token, a part
of it, its length or a hash of it. Rows are only appended.

A refused or failed entry leaves no row. After an unknown commit the row is there exactly if
that entry was stored. Without a synchronized clock there is no current time: the client gets
503, the console answers `unavailable`, and nothing is stored. The console has no revision, so
repeating its command stores the token again and appends a second row, `replaced`.

A stored token without a row was stored before this record existed. The server does not know
by whom or when.

## 6. Check a token or save a confirmed channel

POST `/api/v1/providers/streamelements/token/check` asks StreamElements which channel a token
belongs to ([#1817](https://github.com/Kernol12/subathon-bot-ai/issues/1817)). It needs no
Account ID and no Start. A check of a token alone stores and selects nothing, writes no audit row
and changes no revision. Nothing that any check receives counts.

Transport, sizes, order of refusals and headers are those of §1 for every check request, and all
forms need a fresh sign-in. Only a read of a matching, confirmed save can write. The closed body has
exactly one of these forms with string members. It has no `operation_id`, and no receipt is kept.

| Members | Value | Meaning |
| --- | --- | --- |
| `token` | As in §2 | Begin a check |
| `token`, `channel_id`, `expected_revision` | As in §2, and the confirmed ID with 1 to 256 characters as below | Begin a save |
| `check_id` | 32 lowercase hex digits | Read its state |
| `cancel` | 32 lowercase hex digits | End it |

The server runs one check at a time, for the session that began it. 409 `conflict` answers a new
check while one is busy, a save with another revision, and an ID that is unknown, replaced, expired
or of another session. A new check replaces a finished one. A match that waits for its storing is
not busy: a new begin, also a begin by another session, replaces it and wipes its token. Cancel
discards a save awaiting storage and returns `cancelled`. Finished results stay readable. A check is
forgotten 60,000 ms after it began, and at once when its session signs out, its first reply cannot
be handed to the transport or the server stops. A later loss of that reply is invisible to the
server. After no answer the client never sends the token again by itself.

Every result is 200 with a closed body: `state`, with `check_id` exactly for `pending`. Only
`accepted` carries `channel_id` and `current_channel_id`. Both `accepted` and `stored` carry
`revision`.

| `state` | Meaning |
| --- | --- |
| `pending` | The check runs. `check_id` is fresh and random |
| `accepted` | StreamElements accepted the token for the channel `channel_id`. Nothing is stored |
| `stored` | The confirmed channel and its token are stored. `revision` is the new one |
| `refused` | Token rejected or permission missing (`err_unauthorized`) |
| `timeout` | The answer timed out |
| `lost` | The connection ended before an answer |
| `invalid_reply` | The answer could not be verified. This includes every other error |
| `missing_channel` | The answer named no channel |
| `first_after_start` | After Start only the current channel can continue, and no token is stored |
| `different_after_start` | After Start only the current channel can continue, and this is another |
| `cancelled` | The client ended the check |

`channel_id` is exactly the ID that StreamElements names: 1 to 256 characters from `A`–`Z`,
`a`–`z`, `0`–`9`, `_` and `-`. Any other ID, and one that contains the token, is `invalid_reply`.
It is never shortened, and no name is looked up. `current_channel_id` is the ID of the effective
configuration when the check began. It is null without one, or if that ID breaks the same rule.
`revision` of `accepted` is the true one of that moment (§3), also when the state read shows "1".

The server opens one connection of its own and subscribes once to `channel.tips` without naming a
channel. The connection, the welcome and the answer have 10,000 ms each and 30,000 ms in total. It
tries nothing twice
and closes the connection at every end. Messages, unknown frames and answers to another request
are ignored. A control frame that cannot be read ends the check as `invalid_reply`. So does, after
the subscription, every text frame that contains the token byte for byte (8 bytes or more). The ID
is also compared after decoding.

A plain check reads Start once. A save also reads the durable head in the storing unit. A plain check
begun before Start finishes normally even if Start occurs before the reply. After Start only a
replacement token for the same channel may pass a new check. A check result alone grants nothing. Send
the token again with the ID the owner confirmed and the revision shown.
Without an Account ID in the effective configuration or without a stored token a new check then ends
at once as `first_after_start`, and an unreadable or unknown record is 503 `unavailable`.

A save asks StreamElements afresh. If the answer names another ID, it is `accepted` with that ID, and
the client asks the owner again. After Start another ID than the one in force is
`different_after_start` instead. If the answer names exactly the confirmed ID, the server closes the
connection and keeps `pending`. The next read of that `check_id` by its session then stores in its own
unit. It checks again in the order of §2: policy, session, owner, sign-in, time, provider setup and
revision, then the saved sections, Start and the stored record. It uses up the token in every case,
and a client that gets no `stored` begins again.

| In the storing unit | Reply |
| --- | --- |
| Before Start | `stored`. A new row of the [section](sqlite-setup-sections-v1.md) `streamelements`, unless the newest one already has this ID |
| After Start, the same channel in force and a readable stored token | `stored`. Only the token changes |
| After Start without a stored token or a channel in force | `first_after_start` |
| After Start with another channel in force | `different_after_start` |
| Another revision or an unreadable stored record | 409 `conflict` |
| A damaged section, or the write or its commit failed | 503 `unavailable` |
| The outcome of the commit is unknown | No reply; the connection closes at once |

From the acknowledged commit on, the saved channel is in force without a restart, before any later
work and also if the reply is lost. After a loss the client reads the state (§4), which never says
whose save was stored.

Asking StreamElements does not touch the connection that receives tips. A stored save ends it and
connects again as in §2. Whether StreamElements disturbs the first connection when a second one
opens is unknown. A check promises no continuity.

Only a matching save keeps its token past verification, until storage or abandonment. The server
wipes it at every end, and at the latest when the check is forgotten. Not wiped are the copies in the shared WebSocket client and in Qt. Neither token nor ID is
in a URL or log line. The limits of §5
([#1672](https://github.com/Kernol12/subathon-bot-ai/issues/1672)) apply.
