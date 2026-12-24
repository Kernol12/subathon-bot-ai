# HTTP API — overlay links v1, revision 1

[#1649](https://github.com/Kernol12/subathon-bot-ai/issues/1649), specification
v0.45 §§10, 11 and 13, VIEW-04, owner decision HG = A, decisions board.303 and 1649.1.
Identity `subathon.http-api.overlay-links.v1` in the [api.v1 package](../../schemas/http/api-v1/manifest.json).

## 1. Routes and access

| Route | Result |
| --- | --- |
| GET `/api/v1/overlay-links` | State of both links |
| POST `/api/v1/overlay-links/issue` | Makes the link of one overlay or replaces it |
| POST `/api/v1/overlay-links/revoke` | Ends the link of one overlay |

Import [HTTP API v1](http-api-v1.md) §§1–6 and the protected POST envelope.
Append `api.overlay-links.v1` last in registry order and advertise it only with
the verified edge. As for [setup status](http-api-setup-status-v1.md), the
shipped listener has limits on browser access, correlation echo, Accept and
routing (#1455, #1339).

Use DesktopAccountSession or BrowserAccountSession. Only the current enrolled
owner may use the three routes. There is no permission key and no fresh
authentication. Each request is one writer unit. It checks the pinned policy,
the current session and the owner first, in the same transaction as its read or
write. The GET unit writes nothing. No second check stands before the unit.

Absent, invalid or revoked sessions give 401 `not_authorized` with the Bearer
challenge. Another account gives 403 `not_authorized`, also when its generation
is wrong. A changed pin, an unreadable permission graph or any unknown fact
gives 503 `unavailable`.

## 2. Command body

Both POSTs take the same closed [OverlayLinkCommand](../../schemas/http/api-v1/examples/overlay-link-command.json).

| Member | Value |
| --- | --- |
| `overlay` | `timer` or `progress` |
| `operation_id` | The command id, 1 to 256 bytes as lowercase hex, as in [timer lifecycle](http-api-timer-lifecycle-v1.md) §3 |
| `expected_revision` | The generation that the client saw, a decimal string without leading zeros from "0" (never made) to "9223372036854775807" |

A wrong body gives 400 `invalid_primitive` before the credentials are looked at.
The scan bounds of [HTTP API v1](http-api-v1.md) §4 come first, so an
`operation_id` over 512 characters gives 413.

## 3. Commands

After the checks of §1 the unit reads the store under
[overlay grants](overlay-grants-v1.md) §4. A damaged store gives 503. A
generation other than `expected_revision` gives 409 `conflict` without typed
detail. Refusals change nothing. Every action that changes something raises the
generation by one and appends one account row (overlay grants §5). At
9223372036854775807, without the time or without room for the row it gives 503
and changes nothing. The other overlay stays untouched.

- **Issue** stores the digest of 32 new random bytes. The old link ends at
  commit. The 200 [OverlayLinkIssued](../../schemas/http/api-v1/examples/overlay-link-issued.json)
  has `overlay`, the new `generation` and `link`. Without the verified origin
  issue gives 503 before anything is written.
- **Revoke** ends the link. The 200 [OverlayLinkRevoked](../../schemas/http/api-v1/examples/overlay-link-revoked.json)
  has `overlay`, the new `generation` and `disposition` `revoked`. A link that
  is already revoked, with the present generation, and an overlay whose link was
  never made, with "0", give `disposition` `unchanged` with that generation.
  Nothing is written then.

## 4. The link

`link` is the verified origin, `/overlay/timer` or `/overlay/progress`,
`#credential=` and the token of overlay grants §2, the same text that the console
prints. It appears once, in the 200 body of the issue that committed it, and
never in a URL of this API, a log, an audit row, an error, a later read or a
stored value. The reply is the ordinary protected reply with `no-store`. The
server wipes its own copies of the raw bytes, the token and the link after it has
handed the reply on.

A lost answer cannot be repeated. The same command then has the old generation
and gives 409. The client reads the state and makes a new link. An unknown commit
never releases a link. It gives 503 `outcome_unknown` when a reply is possible,
otherwise the connection closes without one. The server makes no second attempt.

## 5. State

The 200 [OverlayLinks](../../schemas/http/api-v1/examples/overlay-links.json) has
only `overlays`, always `timer` then `progress`. Links from the console are shown
in the same way. Damage in one overlay makes the whole answer 503.

| Member | Value |
| --- | --- |
| `overlay` | `timer` or `progress` |
| `state` | `none`, `active` or `revoked` |
| `generation` | "0" for `none`, otherwise the present generation |
| `changed_utc_ms` | Null for `none`, otherwise the time of the newest row of the overlay in UTC milliseconds, a decimal string |
