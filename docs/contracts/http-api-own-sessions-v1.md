# HTTP API — own sign-ins v1, revision 1

CONTRACT-006d ([#976](https://github.com/Kernol12/subathon-bot-ai/issues/976), part U1). Every
signed-in account sees its active sign-ins and ends one of them (specification v0.45 §10). Apply
[HTTP API v1](http-api-v1.md) §§1–6 and [session lifecycle](session-lifecycle-v1.md) (LC) §§4–7.

## 1. Routes and access

| Method and path | Body | 200 |
| --- | --- | --- |
| POST `/api/v1/sessions/list` | `{"after_session_ref":null}` first, later a reference instead of null | OwnSessionPage |
| POST `/api/v1/sessions/end` | `{"session_ref":"…"}` | LogoutResult, exactly `{}` |

Offer `api.own-sessions.v1` only in ordinary service with the verified edge, together with
`api.login.v1`. Both routes are missing without the edge and during the review after a restore.

Both are protected POST routes without a query, an account, an `operation_id` or a revision. They
need no role, no permission, no catalogue and no fresh sign-in (LC §4 stage 3), so a helper without
any grant may use them. The server takes the account and the installation from the sign-in that asks,
inside the same transaction. Nobody can name another account.

A reference is the nonsecret `session_ref` of LC, 1 to 256 bytes in even lowercase hex. It is never
the token or its hash. The server makes references of 32 random bytes.

## 2. The list

`observed_utc_ms`, `sessions` and `next_after_session_ref` are the only members of the answer, in
this order. Each row has exactly `session_ref`, `lifetime_started_utc_ms`, `authenticated_utc_ms`,
`expires_utc_ms` and `is_requesting_session`. Times are canonical signed 64-bit decimal strings. The
last member is true only for the sign-in that asks. No device, address, last use, total, account,
revision or state is given, and never a token or its hash.

Each request reads afresh, in the order of the unsigned reference bytes, a shorter prefix first,
strictly after `after_session_ref`. That value is only a boundary: it needs not exist and may belong
to another account. One request reads at most **64 stored** sign-ins and checks one more. It shows
the active ones among them. A sign-in is active if it is not revoked, its account has access, both
epochs are current and the time of the request is before its expiry. A wrong time order, or an active
row from the future, refuses the whole page.

If more stored sign-ins follow, `next_after_session_ref` is the last one that was read, also when it
is not shown. Otherwise it is null. So an answer can be empty and still name a next one: read on until
null. The list is **not complete for old sign-ins**. What has ended or expired is left out and belongs
to the history of sensitive changes (#976).

The compact answer stays below 65,536 bytes. A row has at most 512 characters of reference, three
times of 20, `false` with 5, and with its keys and punctuation 695 bytes. The rest with one time and a
full next reference has 596 bytes. 596 + 64 × 695 + 63 commas = 45,139. Should an answer not fit, or a
reference to show be longer than 256 bytes, the whole is refused with 503.

## 3. The end

Answer 200 `{}` only after the commit. Ending a sign-in that had ended already changes nothing and is
200 `{}` too. One that has expired can be ended. Ending the sign-in that asks works like a logout: it
is invalid at once, and a repeat with it gets 401. Other sign-ins and the running timer are unchanged.

Only a real change writes, in the same transaction, one row `own_session_revoked` into the security
audit ([identity storage](identity-storage-v1.md) D5): the next number, a new random operation
reference, the account as `actor_ref` and as `target_ref`, no `subject_ref`, and the time of the
request. If the row cannot be written, the sign-in does not end.

When the commit of an end is done or unknown, a check of a StreamElements token that the **ended**
sign-in began is forgotten, whichever sign-in asked and also if nobody receives the answer. A check of
another sign-in goes on.

## 4. Refusals

Apply [Reference HTTP](reference-http-v1.md) §4 phases 1 to 4 first, with its bounds: 4,096 bytes for
the request and the body, 512 decoded bytes per string. The body is checked **before** the sign-in.

| Observation | Status and code |
| --- | --- |
| Encoding, then JSON with double names, then members, types or hex | 400 `invalid_encoding`, `invalid_json`, `invalid_primitive` |
| Body or scan above a bound; header above a bound | 413; 431 `resource_limit` |
| Credential missing, malformed, mixed, ended or expired | 401 `not_authorized` with the Bearer challenge |
| Origin or marker refused | 403 `not_authorized` |
| `session_ref` of another account, or one that does not exist | 403 `not_authorized`, the same bytes for both |
| Browser cookie form, changed policy, damaged facts, no clock, no writer, no fitting answer | 503 `unavailable` |
| Commit of an end with an unknown outcome | no reply, the connection closes |

No refusal asks for a fresh sign-in. The server never repeats an end. After a lost answer read the
list again.
