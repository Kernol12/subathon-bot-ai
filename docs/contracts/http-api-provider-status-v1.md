# HTTP API — provider status v1, revision 6

[#978](https://github.com/Kernol12/subathon-bot-ai/issues/978), specification
v0.45 §§10 and 14, AUTH-15. Identity `subathon.http-api.provider-status.v1`.

## 1. Route and observation

GET `/api/v1/providers/status` imports [setup status](http-api-setup-status-v1.md)
§§1, 3 and 4 for representation, limits, listener limitations, access order and
failures. No body, query or key. Advertise `api.provider-status.v1` last in
registry order only with the verified edge and this family enabled.

Require the current enrolled owner, without fresh authentication. After access
and the policy pin, resolve the session again and check the combined graph owner
in one forwarded writer unit. No writes, application head read or `timer.start`
check. On Qt require committed success, recheck policy, access and capability,
then take one snapshot in running or `not_started`. Other states or unavailable
output give 503 without status. An uncertain outcome sends no reply and closes the
connection at once. Missing or invalid
sessions get 401 with the Bearer challenge. Another account gets 403.

A read never waits for the worker, loads, decrypts or leases credentials, calls
a provider or changes a driver. Only the following fields can be returned.
Credentials, login, identifiers, URLs, provider text, close codes, messages and
donations stay out of replies and request logs. The only exception is
`reported_channel_id` (§2), in the reply alone. Provider status never returns the configured
Account ID. A separate owner check may show the ID returned by StreamElements and the safe current ID.

## 2. ProviderStatus

Return 200 with a closed object containing only `providers`, an array of two
closed objects in order. All members except `refusal` and `reported_channel_id` are
required. `reported_channel_id` can stand only beside `refusal` `channel_mismatch`. Only the
StreamElements object may include `refusal`. Include it exactly when the current
driver reports a refusal, `configured` is true, `linked` is true, and `health` is
`disconnected`. Otherwise omit it. [Examples without a reader](../../schemas/http/api-v1/examples/provider-status-unknown.json)
and [with both configured](../../schemas/http/api-v1/examples/provider-status-known.json)
use the [api.v1 schema](../../schemas/http/api-v1/api.json). The first example stays valid
when its second object gets `configured` and `linked` true, `health` `disconnected` and
`refusal` `internal`, or `refusal` `channel_mismatch` with or without
`reported_channel_id` `other-room`.

- `provider` is `twitch` then `streamelements`. The boolean `configured` means
  a callback address is in use, from the file or made by a checked deployment
  (#1844), or that the effective configuration has an
  Account ID respectively.
  Without a reader or configuration, all other facts for that provider are
  unknown (null for nullable fields, `unknown` for codes, empty interval list, no `refusal`
  or `reported_channel_id`).
- `linked` for Twitch maps broadcaster consent granted, missing or unknown to
  true, false or null. For StreamElements true means a stored token loaded on
  commit. Only a committed missing result gives false. No key, pending or failed
  load and unreadable records give null. A stored token does not prove acceptance.
- `health` uses connector lifecycle health. Missing installation (including
  a known absent StreamElements token) gives `setup_required`. Otherwise use
  the connection code `unknown`, `disconnected`, `connecting` or `connected`,
  even for unknown installation. An absent or superseded driver has unknown connection,
  except after a word that ends the attempts (`refusal`).
- `refusal` is a fixed word for the error with which StreamElements refused the
  subscription: `unauthorized` (`err_unauthorized`), `bad_request` (`err_bad_request`),
  `message_type` (`invalid_message_type`), `internal` (`err_internal_error`), `deadline`
  (`err_deadline_exceeded`), `rate_limit` (`rate_limit_exceeded`) or `other` (any other
  accepted error). It stays while the driver waits to retry or has stopped trying, until
  the next connection attempt, a replaced token or a stop. A read can miss a short wait.
  Its absence does not mean success. The provider's own text is never kept or returned.
  `channel_mismatch` is no error of StreamElements: it accepted the subscription but named
  another channel than the configured Account ID. The server closes the connection, counts no
  tips and does not try again by itself. After this word, `unauthorized`, `bad_request`,
  `message_type` or `other`, only a committed saved token or a server restart starts another
  attempt. A rebuild of intake keeps the last driver's word, ID and `disconnected`.
- `reported_channel_id` is that other channel ID, for exactly as long as `channel_mismatch`.
  It is present when it has 1 to 64 characters from `A`–`Z`, `a`–`z`, `0`–`9`, `_` and `-`,
  otherwise the word stands alone. This rule limits only what is shown, never which ID is
  accepted. The shown ID is what StreamElements names as its channel; it is never read from
  the storage.
- `missing_grants` lists missing registered Twitch scopes in order, `bits:read`
  then `channel:read:subscriptions`. Missing consent lacks both. Unknown consent
  gives null even with retained scopes. Only known completeness gives [].
  StreamElements has no scope inventory and always gives null.
- `capabilities` is closed. In feature order it contains `history`, `gap_replay`,
  `refunds`, `application_registration`, `api_key_setup`, `webhook_setup`,
  `browser_link`, `public_client_setup` and `send_chat`. Use declared `supported`
  or `unsupported`, otherwise `unknown`. Combine Twitch grant and session
  declarations. Neither provider declares event or field support, so omit both.

## 3. Coverage

- `gap` preserves the driver summary (`unknown`, `none`, `open`, `unrecoverable`
  or `recovered`). Reconnection ends an interval without restoring coverage.
- `gap_count` is null for unknown, otherwise an unsigned decimal string without
  leading zeros. Zero corresponds exactly to `none`. Count retained and dropped
  intervals plus StreamElements item gaps. Retired deliveries already count as
  items. Each ordinary lost interval also records a reconnect interruption and
  counts only once. A restart has no such duplicate.
- `recent_gaps` contains up to 16 newest intervals, newest first. Item gaps
  have no interval. Each closed object contains `reason`, `started_at_ms` and
  `ended_at_ms` (UTC [Signed64](wire-primitives-v1.md) strings or null when
  unknown), and boolean `open`.
- Twitch reasons are `closed`, `keepalive_expired`, `welcome_expired`,
  `protocol_error`, `revoked`, `token_ended`, `create_failed`, `restart`.
  StreamElements reasons are `closed`, `deadline`, `reconnect_rejected`,
  `handoff_lost`, `restart`.
- Only the current driver contributes. Restarting the server or rebuilding
  intake after a new Twitch grant discards earlier entries. Each new driver
  starts empty. Once both services take part, a change of the Twitch sign-in replaces only the
  Twitch driver. The StreamElements entries stay.
  The first connection of a resumed source records one `restart` with null start.
  First activation adds none. At the live join, StreamElements reconnects once and Twitch starts
  without a restart gap. On a subsequent server restart both resume. A tip sent during the gap
  can be missed.

## 4. Examples

| Row | Given | Expected | Kind |
| --- | --- | --- | --- |
| P01 | No reader; neither, one and both configured | exact flags; all else null or `unknown`, `recent_gaps` empty, no `refusal` | project |
| P02 | Twitch consent granted, missing, unknown | `linked` true, false, null | project |
| P03 | Consent granted with no, the first, the second and both scopes missing; consent missing; consent unknown with a list present | exact arrays in registered order; both scopes; null | project |
| P04 | StreamElements token present, known absent, unknown | `linked` true, false, null; `missing_grants` null each time | project |
| P05 | Each of the four connection values with a validated installation; missing installation with `connected`; unknown installation with `disconnected` | the same value; `setup_required`; `disconnected` | project |
| P06 | The real declarations of both providers | Twitch `application_registration` and `browser_link` supported, `public_client_setup` and `gap_replay` unsupported, the other five unknown; StreamElements all nine unknown | project |
| P07 | Each `ConnectorGap` value; connected with a gap record | the same code; the gap stays | project |
| P08 | 0, 1, 16 and 17 records, 256 records with 3 dropped, unknown times, an open record; for StreamElements only item gaps and no record | count by hand; newest 16, newest first; null times; `open` true; count above 0 with an empty list | project |
| P09 | Every gap reason of both providers | the exact code; no other code is possible in the schema | project |
| P10 | The largest possible reply | below the success limit of 65,536 bytes; the number is in the PR text | project |
| C01 | Twitch: before the first load; an empty store; a full grant; a failed load; the grant ends; a reload | null, false, true, null, then the state after each step; no stale true at any moment | console |
| C02 | Twitch: consent or scopes change while the identity stays | the reader shows the change; after the rebuild and the new connection `gap` is not `none` | console |
| C03 | StreamElements: before the load; none stored; stored; an unreadable record; replacement by a new token | null, false, true, null; during the replacement never the old driver's `connected` | console |
| C04 | No key, or one provider not configured | null and `unknown` for it; the other provider unaffected | console |
| C05 | Connected, connection lost, connected again (both providers) | `connected`, not connected, `connected` with `gap` = `unrecoverable` and one closed record | console |
| C06 | 50 reads in each of the states of C01 and C03 | the fakes count no additional provider request, no additional load and no changed stored byte | console |
| C07 | Drain, then a read | `unknown` and null; no wait, no access to an ended worker | console |
| C08 | StreamElements refuses with an unlisted error; the same token is saved again; the new subscription gets `err_internal_error`; the retry is accepted | `disconnected` with `other`, `gap` `unknown`; no word if the link is unknown; a new attempt at once, without the word; `internal` until 1000 ms; then none while connecting and connected; never the provider's text | console and host |
| C09 | StreamElements names `other-room`, 64 × `a`, 65 × `a`, `a b` or `é` as its channel, each after the same token is saved again; at last the configured one | one close, `disconnected` with `channel_mismatch`, `gap` `unknown`; the ID only for the first two; neither member if the link is unknown, while connecting or connected; the ID in no log line, audit row or setup reply, the configured ID nowhere | console and host |
| C10 | With both providers, StreamElements names `other-room`, or refuses with `err_unauthorized`; the Twitch grant ends by itself and is linked again; then the same token is saved again. Also `err_internal_error` | Through loss and relink keep the same word, ID and `disconnected` and make no new attempt for a terminal refusal. After the save make exactly one attempt without the word. For `internal`, keep the scheduled retry. A Twitch change does not trigger it. | console |
| H01 | No credential; a second enrolled account; the owner, then revoked | 401 with challenge; 403 without status; 200 then 401 | host |
| H02 | Owner without consoles, before Start | 200, exact body (schema example) | host |
| H03 | A reader with known values (test seam at the composition) | the exact second schema example; in the same state the setup status shows the same `linked` values | host |
| H04 | After Start, after a restart, while a review is pending | 200, 200 with fresh values, 503 without status | host |
| H05 | Repeated reads | stored bytes and timer unchanged | host |
| H06 | Marker values in token, login, account id, callback URL, Account ID and in a scope text from the fake provider | none of them in a reply or a log line | host and console |
| H07 | Capability list with and without the edge | the new entry last; none | host |
