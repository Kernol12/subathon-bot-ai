# TWITCH-005 (#341) examples

Contract: `server/include/subathon/server/twitch_eventsub_session.hpp`. Rows of draft
contract-draft-1fc676e2 with its errata, advisor decision 341.1 (E27 for D13) and 341.2 (X10). Synthetic
values only; fake transport and fake HTTP. The keepalive deadline is the last frame plus
keepalive_timeout_seconds plus our reserve of 5000 ms (#1796, advisor decision 342.34).

Frames: `W(s,k)` = `{"metadata":{"message_id":"w-1","message_type":"session_welcome"},"payload":{"session":{"id":s,"keepalive_timeout_seconds":k}}}`;
`K` = message_type `session_keepalive`, payload `{}`; `N(m)` = the #335 E6 cheer notification
frame with message_id m and broadcaster "1001"; `R(u)` = `session_reconnect` with
`payload.session.reconnect_url` u; R(ok) = R("wss://eventsub.wss.twitch.tv/ws?id=x");
`V` = `revocation` for channel.cheer with status `authorization_revoked`.
Every input at elapsed e has utc U + e with U = 1800000000000, unless the row says "utc
unknown". All four = [subscribe, subscription_gift, subscription_message, cheer]. Live =
Start{"1001",7,false} e0, Opened{1} e10, W("s-1",10) on 1 at e20, four enabled CreateReply on 1
at e30. A gap {reason, start} has all four types, no close_code unless named, open true and no
end unless named. "retry at t" = next_deadline_ms() is t and Tick t gives [Open{next,default_url}].

| Row | Test | Given → input | Expected effects and state |
| --- | --- | --- | --- |
| E1 | `e1-start` | new → Start{"1001",7,false} e0 | [Open{1,default_url}]; report connecting, gap unknown |
| E2 | `e2-report-before-start` | new Session, grant report {validated, granted} | report: connection unknown, gap unknown, installation validated, consent granted, features exactly {gap_replay unsupported} (history unknown), no events |
| E3 | `e3-welcome-creates` | E1, Opened{1} e10 → W("s-1",10) on 1 e20 | [Create{1,T,"s-1"} for all four in order]; connecting |
| E4 | `e4-all-four-enabled` | E3 → enabled for three types | [] each; connecting, gap unknown; after the fourth: [], connected, gap none, gaps() empty |
| E5 | `e5-notification-delivers` | Live → N("m-1") on 1 e40 | [Deliver{1, exact N("m-1") bytes}] |
| E6 | `e6-keepalive-expiry` | Live → Tick e15019, then Tick e15020 | [] then [Close{1}]; one gap {keepalive_expired, start U+20, open}; disconnected, unrecoverable |
| E7 | `e7-keepalive-moves` | Live → K on 1 e5000, Tick e15020, Tick e20000 | [], [], [Close{1}]; gap start U+5000 |
| E8 | `e8-backoff-doubles` | E6 → Tick e16019, e16020; Opened{2} e16030; Tick e26030; Tick e28030 | [], [Open{2,default_url}], [], [Close{2}], [Open{3,default_url}]; still one gap |
| E9 | `e9-recovery-closes-gap` | E6 → Tick e16020, Opened{2} e16030, W("s-2",10) on 2 e16040, four enabled on 2 e16050 | gap {open false, end U+16050}; connected, unrecoverable; next loss e16060, retry at e17060 |
| E10 | `e10-reconnect-handoff` | Live → R("wss://eventsub.wss.twitch.tv/ws?id=x") on 1 e100; Opened{2} e110; N("m-2") on 1 e120; W("s-1",10) on 2 e130 | [Open{2,that url}], [], [Deliver{1,..}], [Close{1}]; connected throughout; no gap |
| E11 | `e11-failed-handoff-keeps-old` | Live → R(ok) on 1 e100; Opened{2} e110; K on 1 e10050; Tick e10110 | [Open{2,ok}], [], [], [Close{2}]; connection 1 stays, connected, no gap |
| E12 | `e12-reconnect-url-prefix` | Live → R("wss://example.invalid/ws") on 1 e100; separately R("ws://eventsub.wss.twitch.tv/ws") | [Close{1}]; gap protocol_error, start U+100 |
| E13 | `e13-revocation` | Live → V on 1 e50 | [Close{1}]; gap revoked, start U+50; retry at e1050 |
| E14 | `e14-token-ended` | Live → TokenEnded{7} e60; Tick e100000; Start{"1001",8,false} e100001 | [Close{1}], [], [Open{2,default_url}]; gap token_ended start U+20 |
| E15 | `e15-other-generation` | Live → TokenEnded{6} | []; connected |
| E16 | `e16-create-unauthorized` | E3 → CreateReply{1,subscribe,unauthorized} e25; Tick e1025 | [ReportRejected{7}, Close{1}], [Open{2,default_url}]; no gap, gap unknown |
| E17 | `e17-create-failed` | E3 → CreateReply{1,cheer,failed} e25 | [Close{1}]; retry at e1025; no gap |
| E18 | `e18-create-no-token` | E3 → CreateReply{1,subscribe,no_token} e25; Tick e100000; Start{"1001",8,false} e100001 | [Close{1}], [], [Open{2,default_url}] |
| E19 | `e19-restart-gap` | Live with Start resumed=true | after the fourth enable: gaps() = [{all four, restart, start absent, open false, end U+30}]; unrecoverable |
| E20 | `e20-utc-unknown` | E6 and E9 with utc unknown on every input | gap start absent; after recovery open false, end absent |
| E21 | `e21-stop` | Live → Stop e70; Tick e100000 | [Close{1}], []; disconnected, gaps() empty |
| E22 | `e22-unknown-type-contact` | Live → `{"metadata":{"message_id":"u-1","message_type":"session_future"},"payload":{}}` on 1 e5000; Tick e15020 | [], []; deadline now e20000 |
| E23 | `e23-other-connection` | Live → N on 9, CreateReply{9,..}, Closed{9} | [] each; connected |
| E24 | `e24-closed-code` | Live → Closed{1,4003} e80 | []; gap closed, close_code 4003, start U+20; retry at e1080 |
| E25 | `e25-start-when-active` | Live → Start{"1001",7,false} | [] |
| E26 | `e26-gap-cap` | 257 outages with recovery between them | gaps().size() 256, first record is the second outage, dropped_gaps() 1 |
| E27 | `e27-near-miss-type-no-deliver` | Live → N("m-9") with message_type `Notification`, separately `notification ` and `session_notification`, on 1 e5000; Tick e15020 | [], []; no Deliver; deadline now e20000; connected, gaps() empty |
| E28 | `e28-late-keepalive` | Live → Tick e10020, K on 1 e10420; Tick e20420, K e20820; Tick e30820, K e31220; Tick e41220, K e41620; Tick e51620, K e52020. Separately E1, Opened{1} e10, W("s-1",30) on 1 e20, four enabled e30 → Tick e35019, Tick e35020 | [] each; connected, gaps() empty, deadline now e67020. Separately [], [Close{1}] |
| X1 | `x1-oversized-frame` | Live → a 262145-byte frame on 1 | [Close{1}]; gap protocol_error, start U+20 |
| X2 | `x2-not-strict-object` | Live → `[]`; separately a duplicate `metadata` key | [Close{1}]; gap protocol_error, start U+20 |
| X3 | `x3-missing-message-type` | Live → `{"metadata":{"message_id":"x"},"payload":{}}` | [Close{1}]; gap protocol_error, start U+20 |
| X4 | `x4-keepalive-out-of-range` | E1, Opened{1} → W("s-1",9); separately k 601 and k "10" | [Close{1}]; no gap; retry at +1000 |
| X5 | `x5-empty-session-id` | E1, Opened{1} → W("",10) | [Close{1}]; no gap |
| X6 | `x6-notification-before-welcome` | E1, Opened{1} → N("m-1") on 1 | [Close{1}]; no gap |
| X7 | `x7-second-welcome` | Live → W("s-1",10) on 1 again e100 | [Close{1}]; gap protocol_error, start U+100 |
| X8 | `x8-second-reconnect` | Live → R(ok) on 1 e100; Opened{2} e110; R(ok) on 1 e120 | [Open{2,..}], [], [Close{1}, Close{2}]; gap protocol_error, start U+120 |
| X9 | `x9-reconnect-before-welcome` | E1, Opened{1} → R(ok) on 1 | [Close{1}]; no gap |
| X10 | `x10-reconnect-before-enabled` | E3, enabled for three types on 1 e30 → R(ok) on 1 e100 | [Close{1}], no Open{2}; no gap (no baseline); retry at e1100 |
| H1 | `h1-create-request` | create_request(cheer,"1001","s-1") | {POST, https://api.twitch.tv/helix/eventsub/subscriptions, [("Content-Type","application/json")], `{"type":"channel.cheer","version":"1","condition":{"broadcaster_user_id":"1001"},"transport":{"method":"websocket","session_id":"s-1"}}`, 10000 ms, 65536, 16384}; no Authorization or Client-Id |
| H2 | `h2-classify-enabled` | 202, data [{"id":"sub-1","status":"enabled","type":"channel.cheer","version":"1","transport":{"method":"websocket","session_id":"s-1"}}], cheer, "s-1" | enabled |
| H3 | `h3-classify-failed-shapes` | 202 with status "authorization_revoked"; other type; session "s-2"; two data objects; body `{}` | failed each |
| H4 | `h4-classify-unauthorized` | 401 | unauthorized |
| H5 | `h5-classify-other-failures` | 403, 409, 429, 500; not_sent; outcome_unknown | failed each |
