# Review after restore — v1, revision 1

Apply [HTTP API v1](http-api-v1.md) §§1–6, the protected POST envelope,
[http-api-login-v1](http-api-login-v1.md) and [storage-007-restore-v1](storage-007-restore-v1.md)
§§5–8. Only a verified waiting copy with a verified edge opens this listener. Refuse an unproved
state. No restart, timeout or error ends the wait. Without a restricted activation a wait refuses
ordinary startup.

The only external routes are `POST /api/v1/negotiate`, `POST /api/v1/login`, `POST /api/v1/logout`,
`GET /api/v1/restore/review` and `POST /api/v1/restore/continue`. Advertise exactly `api.login.v1`
then `api.restore-review.v1`. Version failure gives 409 `incompatible_version` before 422
`unsupported_capability` for a missing requirement, both with the usual upgrade header.

Serve no setup, timer operations, backup, overlay, page or stream. Keep providers, event clock,
wakes and rates off. Until [#1339](https://github.com/Kernol12/subathon-bot-ai/issues/1339) an
unmatched public path or method gets the fixed 400 and close, subject to earlier transport failures.
The contract otherwise gives 404 or 405 with Allow. Keep the browser, Accept and correlation
limitations of [setup status](http-api-setup-status-v1.md) §1
([#1455](https://github.com/Kernol12/subathon-bot-ai/issues/1455)).

Use `DesktopAccountSession` or `BrowserAccountSession` under §4.1, with desktop login as shipped.
Ordinary owner provisioning stays at sign-in. For each review request, including a repeat, verify
the pinned policy, installation, current session, account and enrolled owner inside the same writer
transaction as the read or decision. No fresh sign-in or separate timer permission is required.

Every object is closed and all listed members are required. GET has no body or Content-Type. Its 200
`RestoreReview` contains state (waiting or continued), `restored_utc_ms`, revision and timer. Times
and durations are decimal Signed64 strings in milliseconds. A revision is exactly 64 lowercase
hexadecimal digits encoding the 32 bytes of storage §8.

Before Start, timer is null. Otherwise it contains lifecycle (active or finished), phase (main or
grace), nonnegative `main_ms` and `grace_ms`, Boolean `awaiting_confirmation`, `pause_reasons`,
`saved_utc_ms`, `hard_end_utc_ms` and Boolean `hard_end_reached`. Use zero to six unique reasons in
this order, as saved, from manual, schedule, `stream_offline`, `designated_client_disconnected`,
`recovery_review` and `stream_status_unknown`.

Read without writing. Include the saved heartbeat once and none of the wait. Use the heartbeat UTC
if present, otherwise the head observation UTC. An absent fixed end is null and has false for
reached. Otherwise reached means current UTC is at or past the end. The revision covers R, the head
or its absence and the displayed facts, excluding the revision itself and the moving UTC.

POST takes one JSON `RestoreContinue` with only `expected_revision` in that same format. Its 200
`RestoreContinued` is `{"state":"continued"}`. While waiting, compare in the deciding transaction. A
changed revision, including a newly reached end, requires another read. Record the decision and
clear every open marker atomically. An authorized repeat on an already continued copy answers
continued without comparing or writing.

Neither review reply nor any diagnostic discloses R, a head, a decision record, a key, a path, a
folder, an account, a session, a credential, an access code or a supporter. Keep ordinary login
delivery unchanged. Use JSON, no-store, nosniff and the usual correlation and CommonFailure rules.
Bound success and failure bodies at 65536 and 1024 bytes respectively.

Apply [reference-http-v1](reference-http-v1.md) §4 in order. Head, body and total each have a
4096-byte limit, giving 431, 413 and 431 `resource_limit` respectively. Syntax, query, Range,
conditionals or a GET body or Content-Type give 400 `invalid_primitive`. Wrong POST media type or
encoding gives 415, unacceptable Accept gives 406 and bad correlation gives 400, all
`invalid_primitive`.

Scan POST before credentials. Keep depth 4, 128 values, 10 members per object, 16 items per array,
1024 raw bytes per quoted token, 512 decoded bytes per string and 64 per name. First excess gives
413 `resource_limit`. Bad encoding gives 400 `invalid_encoding`, bad JSON including duplicate names
gives 400 `invalid_json` and wrong shape, extra members including `operation_id` or a bad revision
give 400 `invalid_primitive`.

Missing, invalid, expired or revoked sessions give 401 `not_authorized` with
`WWW-Authenticate: Bearer realm="subathon"`. Origin or CSRF refusal or another account gives 403
`not_authorized`. Unavailable authority, a changed pin, damaged facts, unavailable time or a busy
writer give 503 `unavailable`. A stale waiting revision gives 409 `conflict` without detail. Known
write failure gives 503 `unavailable`. Admission failure gives 503 immediately, including a 65th
simultaneous request on one route.

A 503 never proves rollback. After a confirmed decision hand off the answer if still allowed. After
an unknown commit close at once without a reply. In either case drain and start once more with the
same arguments unless the operator stops the server. A new start proves the decision or wait from
the store. An ordinary server offers neither restore route.

After a conflict read again. After loss or 503 reconnect to the same deployment and negotiate again
without requiring restore review. If it is offered, read again with the current session, or sign in
first when the server refuses that session. A normal offer from the compatible restarted server
means ordinary service. A missing connection proves nothing. Never submit Continue automatically.
