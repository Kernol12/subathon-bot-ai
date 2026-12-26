# HTTP API — StreamElements setup v1, revision 3

[#1652](https://github.com/Kernol12/subathon-bot-ai/issues/1652), specification v0.45
§§10 and 14, AUTH-15 and INTEGRATION-01, decisions 961.1 and 1652.1. Identity
`subathon.http-api.streamelements-setup.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). The console command
`streamelements-jwt` (`server/src/streamelements_console.hpp`) still works.

## 1. Routes and access

| Route | Request | 200 body | Fresh sign-in |
| --- | --- | --- | --- |
| POST `/api/v1/providers/streamelements/token` | [StreamElementsTokenRequest](../../schemas/http/api-v1/examples/streamelements-token-request.json) | [StreamElementsTokenStored](../../schemas/http/api-v1/examples/streamelements-token-stored.json) | yes |
| GET `/api/v1/providers/streamelements/setup` | none | [StreamElementsSetup](../../schemas/http/api-v1/examples/streamelements-setup-stored.json) | no |

Access, headers and listener limits are those of [Twitch setup](http-api-twitch-setup-v1.md)
§1. Append `api.streamelements-setup.v1` last in registry order and advertise it only with
the verified edge and the family enabled. Only the current enrolled owner is permitted.

StreamElements is not asked. A POST is one writer unit that checks and writes. The GET is one
read-only unit with the same session and owner check. It never loads or decrypts the token.

| Condition | Reply |
| --- | --- |
| Body is no valid JSON text | 400 `invalid_encoding` or `invalid_json` |
| Missing, additional or wrong member, an empty token or a byte outside 0x21–0x7E | 400 `invalid_primitive` |
| `token` above 2,048 bytes | 413 `resource_limit` |
| Whole request above 4,096 bytes | 431 `resource_limit` |
| Session absent, invalid, expired or revoked | 401 `not_authorized` with the Bearer challenge |
| Origin or CSRF refused, or another account | 403 `not_authorized` |
| POST with a sign-in of the owner that is too old, at the transport or in the unit | 403 `not_authorized` with `X-Subathon-Reauthenticate: 1` |
| Another revision, or a stored record that this key cannot open | 409 `conflict` |
| Changed pin, unreadable session or graph, disabled capability | 503 `unavailable` |
| POST without a configured Account ID | 503 `unavailable` |
| With an Account ID: server stopping, no current time, or without credential key or ready provider setup | 503 `unavailable` |
| The write, its audit row or its commit failed | 503 `unavailable` |
| The server could not take the write, for example because its queue is full | 503 `unavailable` at once; nothing is stored |
| The outcome of the commit is unknown | No reply; the connection closes at once |

After no answer the client reads the state (§3). This family has no 503 `outcome_unknown`.

## 2. Enter or replace the token

The closed body has two required string members: `expected_revision`, from "1" through
"9223372036854775807", and `token`, 1 to 2,048 bytes 0x21–0x7E. A longer token, up to 65,536
bytes, can be entered in the server console. The real length, form, expiry and channel of a
token are not known, so nothing else is checked.

Inside the unit the server checks in this order: pinned policy, session, current owner,
sign-in younger than 300,000 ms, a current time, provider setup ready, revision, stored
record. The first that fails decides, and nothing is stored.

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

This family is an exception to [HTTP API v1](http-api-v1.md) §5: a request carries
`expected_revision` but no `operation_id`, and no receipt is kept. A 503 carries only
`unavailable` and does not prove that nothing was stored, because the pin can change after
the commit. After a 503 or no answer the client reads the state. It shows what is true now,
not whose command it was. This read can answer 503 too, for example after an unknown commit.
Then the outcome stays open, and the client reads again when the server is available. It never
sends the token again by itself with a newly read revision.

While the server is available and the caller is still permitted, repeating a command that was
staged gives 409, so it never writes a second time or over a newer token. If the command never
ran, the repeat runs.

## 4. State read

All members of the closed [StreamElementsSetup](../../schemas/http/api-v1/api.json) object
are required.

| Member | Value |
| --- | --- |
| `configured` | Whether the server file has an Account ID |
| `revision` | Current revision |
| `token` | `none`, `stored`, `unreadable` or `unknown` |

`stored` says nothing about acceptance. Connection and health are in the
[provider status](http-api-provider-status-v1.md). `unknown` means that the record is not
loaded yet or that the load failed. From the acknowledged commit of a client on, the state is
`stored`, also before the next load. After a console entry it may be `unknown` until then.

Without an Account ID the answer comes from the server file alone: `configured` false,
revision "1" and token `unknown`.
[Before the first entry](../../schemas/http/api-v1/examples/streamelements-setup-none.json)
the token is `none`.

## 5. Secrets and audit

The token is in no answer, URL, log line, audit row, error or exception text. The routes wipe
their own copies of the body and the token on every path, also on 401, 403, 409, 413 and 503.
Not wiped are the copies of the request body in the shared transport and the Host's command
queue (`server/src/api_host_drogon.cpp`);
[#1672](https://github.com/Kernol12/subathon-bot-ai/issues/1672) covers them.

Every entry by a client or in the console appends one row to `subathon_identity_security_audit`
([identity storage](identity-storage-v1.md)) in the transaction that stores the token: first
the token, then the row, then the commit. Without its row no token is stored.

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
