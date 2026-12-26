# STREAMELEMENTS-004 (#374) examples

Contract: `server/include/subathon/server/streamelements_astro_session.hpp` and
`server/include/subathon/server/streamelements_history_refusal.hpp`. Rows of contract-draft 1
(scope-40149f77) with its errata and advisor decisions 374.2, 374.3, 374.4 and 375.12. Synthetic values only;
fake port, fake clock.

Frames: `W` = `{"id":"w-1","ts":"2026-03-19T12:00:00Z","type":"welcome","data":{"message":"synthetic","client_id":"c-1"}}`;
`A(n,r)` = `{"id":"a-1","ts":"2026-03-19T12:00:01Z","type":"response","nonce":n,"data":{"message":"successfully subscribed to topic","topic":"channel.tips","room":r}}`;
`E(n,e)` = `{"id":"e-1","ts":"2026-03-19T12:00:01Z","type":"response","nonce":n,"error":e,"data":{"message":"synthetic"}}`,
and `E(-,e)` the same without `nonce`; `R(t)` = `{"type":"reconnect","data":{"message":"synthetic","reconnect_token":t}}`;
`T(id)` = the streamelements_001 base tip frame (room and channel `synthetic-room`) with outer id `id`.
Room `synthetic-room`. Every input at elapsed e has utc U + e with U = 1800000000000, unless the
row says "utc unknown". Live = Start{"synthetic-room",false} e0, Opened{1} e10, W on 1 e20
(→ [Subscribe{1,"1","synthetic-room"}]), A("1","synthetic-room") on 1 e30. A gap {reason, start}
has no close_code, open true and no end unless the row names them. "retry at t" =
next_deadline_ms() is t and Tick t gives [Open{next, no token}]. Health is
`read_connector_status` of the report.

Refusal table (375.10, 1799.1). An error is accepted while the subscription of its connection is
pending and, except for `rate_limit_exceeded`, with its nonce. The decoded top-level `error` is
compared exactly. The word is the spelling of `refusal()`. Idle means no automatic retry.
"exact retry at t" = retry at t, and Tick t−1 gives [].

| Accepted error | Word | After Close |
| --- | --- | --- |
| `err_unauthorized` | `unauthorized` | idle |
| `err_bad_request` | `bad_request` | idle |
| `invalid_message_type` | `message_type` | idle |
| `err_internal_error` | `internal` | retry |
| `err_deadline_exceeded` | `deadline` | retry |
| `rate_limit_exceeded` | `rate_limit` | retry |
| any other present value, also `""` or not a string | `other` | idle |

A success for the pending subscription that names another channel than the configured ID gets
the word `channel_mismatch` and goes idle after Close (375.12). It is no error of StreamElements.
The whole decoded IDs are compared exactly.

| Row | Test | Given → input | Expected effects and state |
| --- | --- | --- | --- |
| E1 | `e1-report-no-credential` | new → report({false}) | installation missing, health setup_required; connection unknown; gap unknown; no feature or event declared |
| E2 | `e2-report-before-start` | new → report({true}) | installation unknown, consent unknown, connection unknown, gap unknown, health unknown, no feature or event declared |
| E3 | `e3-empty-room-ignored` | new → Start{"",false} e0; Tick e100000 | [], []; no deadline; report({true}): installation missing, connection unknown |
| E4 | `e4-start-opens` | new → Start{"synthetic-room",false} e0 | [Open{1, no token}]; connecting; no deadline before Opened |
| E5 | `e5-welcome-subscribes` | E4 → Opened{1} e10; W on 1 e20 | [], [Subscribe{1,"1","synthetic-room"}]; connecting; gaps() empty. subscribe_frame of it with "synthetic-jwt" is exactly the frame of E33 |
| E6 | `e6-ack-connects` | E5 → A("1","synthetic-room") on 1 e30. The same with the configured and named ID `a`, and 256 times `a` | []; connected; installation validated; gap none; gaps() empty; no word |
| E7 | `e7-wrong-nonce` | E5 → A("x","synthetic-room") on 1; separately a success without nonce | [] each; connecting |
| E8 | `e8-tip-delivers` | Live → T("d-1") on 1 e40 | [Deliver{1, exact T("d-1") bytes}]; connected |
| E9 | `e9-tip-before-ack` | E5 → T("d-1") on 1 e25 | []; no gap; every item_gaps count 0 |
| E10 | `e10-ack-loss-gap` | Live → T("d-1") on 1 e4000; Closed{1,1006} e5000 | [Deliver], []; gaps() = [{closed, 1006, start U+4000}]; disconnected, unrecoverable; retry at 6000 (Open{2}) |
| E11 | `e11-recovery-closes-gap` | E10 → Opened{2} e6010; W on 2 e6020; A("2","synthetic-room") on 2 e6030; Closed{2} e7000 | [], [Subscribe{2,"2","synthetic-room"}], [], []; after A: gaps() = [{closed,1006,U+4000,open false,end U+6030}], connected, unrecoverable; after Closed{2}: second gap {closed, start U+6030}, retry at 8000 (backoff reset) |
| E12 | `e12-backoff-doubles` | E10 → each retry: Opened{n} at t+10, Closed{n} at t+20 (before W), seven times | retry delays 2000, 4000, 8000, 16000, 32000, 60000, 60000; gaps() still the one open E10 gap |
| E13 | `e13-draining-502` | E4 → Failed{1, status 502} e5 | []; retry at 1005; no gap; gap unknown; disconnected |
| E14 | `e14-retry-after-longer` | E4 → Failed{1, status 429, Retry-After "30"} e5 | []; retry at 30005; no gap |
| E15 | `e15-welcome-deadline` | E4 → Opened{1} e10; Tick e10009; Tick e10010 | [], [], [Close{1}]; retry at 11010; no gap |
| E16 | `e16-ack-deadline` | E5 → Tick e10019; Tick e10020 | [], [Close{1}]; retry at 11020; no gap |
| E17 | `e17-rate-limit-retries` | E5 → E(-,"rate_limit_exceeded") on 1 e40 | [Close{1}]; retry at 1040; no gap |
| E18 | `e18-auth-deadline-retries` | E5 → E("1","err_deadline_exceeded") on 1 e40 | [Close{1}]; retry at 1040; no gap |
| E19 | `e19-unauthorized-idle` | E5 → E("1","err_unauthorized") on 1 e40; Tick e100000; Start{"synthetic-room",false} e100001 | [Close{1}]; no deadline; Tick []; disconnected, installation unknown, consent unknown, no gap; Start → [Open{2, no token}] |
| E20 | `e20-binding-failure-idle` | E10 → Opened{2} e6010; W on 2 e6020; A("2","other-room") on 2 e6030; Tick e100000 | [], [Subscribe{2,"2","synthetic-room"}], [Close{2}], []; no deadline; gaps() still the open E10 gap; disconnected, unrecoverable, one interruption; `channel_mismatch` |
| E21 | `e21-reconnect-opens` | Live → R("reconnect-token-1") on 1 e100 | [Open{2,"reconnect-token-1"}]; connected; gaps() empty |
| E22 | `e22-handoff` | E21 → Opened{2} e110; T("d-2") on 1 e120; W on 2 e130 | [], [Deliver{1, T("d-2")}], [Close{1}]; connected throughout; gap none; gaps() empty |
| E23 | `e23-retired-delivery` | E22 → T("d-3") on 1 e140 | []; item_gaps(retired_delivery) 1, every other count 0; connected, unrecoverable (374.4) |
| E24 | `e24-handoff-rejected` | E21 → Opened{2} e110; Closed{2} e120; Tick e1120. Separately E21 → Opened{2} e110; Tick e10109; Tick e10110 | [], [Close{1}], [Open{3, no token}]; gaps() = [{reconnect_rejected, start U+100}]. Second: [], [], [Close{1}, Close{2}], same gap, retry at 11110 |
| E25 | `e25-handoff-lost` | E21 → Opened{2} e110; Closed{1,1001} e150; Tick e1150 | [], [Close{2}], [Open{3, no token}]; gaps() = [{handoff_lost, no code, start U+100}]; disconnected before the Tick |
| E26 | `e26-unreadable-text` | Live → text `{` on 1 e40, then ingest(`{`, 1, route, …, journal()) | [Deliver{1,"{"}]; ingest coverage_gap; item_gaps(unclassifiable_text) 1; connected, unrecoverable (374.4) |
| E27 | `e27-binary-ignored` | Live → Binary{1} e40 | []; connected |
| E28 | `e28-stop` | Live → Stop e70; Tick e100000; Start{"synthetic-room",false} e100001 | [Close{1}], [], [Open{2, no token}]; after Stop: no deadline, disconnected, gaps() empty, gap none |
| E29 | `e29-restart-gap` | Live with Start resumed true | at A: []; gaps() = [{restart, no code, no start, open false, end U+30}]; connected, unrecoverable |
| E30 | `e30-utc-unknown` | E10 and E11's first three inputs with utc unknown on every input | gaps() = [{closed, 1006, no start, open false, no end}] |
| E31 | `e31-gap-cap` | Live, then 257 times: Closed{c} (no code), Tick at the retry, Opened, W, A | gaps() holds the newest 256 closed gaps, each open false; dropped_gaps() 1 |
| E32 | `history-refusal` (qt suite `streamelements-004-history`) | HistoryRefusal: observe_cut for each CutPurpose; fetch_page for catch-up and import requests, empty and filled | each result is exactly HistoryFailure::temporarily_unavailable (intake shows `unavailable`, connector_intake_start.cpp:342-352) |
| E33 | `e33-subscribe-frame` | subscribe_frame(Subscribe{1,"1","synthetic-room"}, "synthetic-jwt"); and room `a"b\c`; and token `a"b\c` | `{"type":"subscribe","nonce":"1","data":{"topic":"channel.tips","token":"synthetic-jwt","token_type":"jwt"}}` for both rooms (375.11); the token written `a\"b\\c` |
| E34 | `e34-control-not-delivered` | Live → on 1: `{"type":"synthetic-kind"}`, W, A("1","synthetic-room"), E("1","err_unauthorized"), E(-,"rate_limit_exceeded"), R(""), `{"type":"reconnect","data":{}}` | [Deliver{1,that frame}], then [] for each control frame; connected; gaps() empty |
| E35 | `e35-unmapped-error-idle` | E5 → E("1",v) on 1 e40 for v each of err_internal_error, err_bad_request, invalid_message_type, err_synthetic_future, "", and `"error":5` | All close 1, disconnected, consent unknown, no gap. For err_internal_error only, deadline 1040, Tick 1039 [], Tick 1040 [Open{2, no token}]. For the other five, no deadline and Tick 100000 []. |
| E36 | `e36-connect-url` | connect_url of Open{1, no token}, Open{2,"rt-1"}, Open{3,"a.b_c-d~e"}, Open{4,"a&b=c+d e/f%"} | `wss://astro.streamelements.com/`, `…/?reconnect_token=rt-1`, `…/?reconnect_token=a.b_c-d~e`, `…/?reconnect_token=a%26b%3Dc%2Bd%20e%2Ff%25` |
| E37 | `e37-retry-after-forms` | E4 → Failed{1, 429, Retry-After v} e5 for each v; and Live → Closed{1,1001, Retry-After "5"} e5000 | "2" → retry at 2005; "0" → 1005; "", "-1", "2.5", "abc", " 2", "+2", "Wed, 21 Oct 2015 07:28:00 GMT" → 1005; "300" → 300005; "301" and "99999999999999999999" → 300005; Closed after Live → retry at 10000 |
| E38 | `e38-pong-duty` | Live → PingFrame{1,"p-1"} e40; PingFrame{1,""} e41; PingFrame{9,"x"}; E4 → Opened{1}, PingFrame{1,"p-0"} e15; E21 → Opened{2} e110, PingFrame{2,"p-2"} e115 | [Pong{1,"p-1"}], [Pong{1,""}], [], [Pong{1,"p-0"}], [Pong{2,"p-2"}] |
| E39 | `e39-our-ping` | Live → next deadline; Tick e30009; Tick e30010; PongFrame{1} e30500; Tick e60010; Tick e70009; Tick e70010 | 30010, [], [Ping{1}] (next deadline 40010), [] (next deadline 60010), [Ping{1}], [], [Close{1}]; gaps() = [{deadline, start U+30}]; retry at 71010 |
| E40 | `e40-no-secret-in-state` | runtime-built JWT and token; Live, subscribe_frame, R(token), Opened{2}, W on 2, Closed{2}, Tick at retry | the frame holds the JWT once; only Open{2}.reconnect_token and its connect_url hold the token; no other effect, no report and no gap holds the JWT, token or that URL; the retry Open has no token |
| E41 | `e41-missing-tip-identity-gap` | Live → T("d-1") with `"_id":""` on 1 e40, then ingest(that frame, 1, route, …, journal()) | [Deliver]; ingest coverage_gap; item_gaps(missing_tip_identity) 1, every other count 0; gaps() empty; connected, unrecoverable (#369 contract l.107, 374.4) |
| E42 | `e42-missing-transaction-gap` | as E41 with `transactionId` absent | as E41 with item_gaps(missing_transaction) 1 (#369 l.108) |
| E43 | `e43-invalid-amount-gap` | as E41 with `"amount":"4.2"` (a JSON string) | as E41 with item_gaps(invalid_amount) 1 (#369 l.109) |
| E44 | `e44-invalid-currency-gap` | as E41 with `"currency":"usd"` | as E41 with item_gaps(invalid_currency) 1 (#369 l.110) |
| E45 | `e45-interruption-count-gap` | Live → journal().record(reconnect_interruption) | item_gaps(reconnect_interruption) 1, every other count 0; gaps() empty, dropped_gaps() 0; connected, unrecoverable (374.4) |
| E46 | `e46-internal-backoff` | Start e0; eight times, each connection n opened at t: Opened{n} t+10, W t+20, E(n,"err_internal_error") t+40. Then Opened{9} e183330, W e183340, A("9","synthetic-room") e183350, Closed{9} without code e183360 | each: [], [Subscribe{n,n,"synthetic-room"}], [Close{n}], no gap; exact retries at 1040, 3080, 7120, 15160, 31200, 63240, 123280, 183320. Then [], [Subscribe{9,"9","synthetic-room"}], [] and connected, []; disconnected, gaps() = [{closed, no code, start U+183350}], exact retry at 184360 (Open{10}) |
| E47 | `e47-refusal-words` | E5 → on 1 e40 each error of the refusal table with nonce "1" (for "any other": err_synthetic_future, "" and `"error":5`), and E(-,"rate_limit_exceeded") | [Close{1}]; the word of the table; disconnected, no gap; exact retry at 1040 for internal, deadline and rate_limit; no deadline and Tick e100000 [] for the others |
| E48 | `e48-ignored-errors` | E5 → on 1 e40, each separately: every E47 error except rate_limit_exceeded without nonce and with nonce "x"; a success with nonce "1" and topic but no room, or with room "" or 5. Separately E("1","err_internal_error"): Live, on 1 e40; E21 → Opened{2} e110, on 2 e120, W on 2 e130, on 1 e140. Separately E20 | []; connecting; deadline 10020, Tick 10019 [], Tick 10020 [Close{1}], exact retry at 11020; no word, also after the timeout. The next three: [], connected, no word; W on 2 gives [Close{1}]. E20: as E20, `channel_mismatch` |
| E49 | `e49-refusal-lifetime` | E5 → E("1","err_unauthorized") on 1 e40; E("1","err_internal_error") on 1 e41; Tick e100000; Start{"synthetic-room",false} e100001. Separately after that refusal Stop e41. Separately E5 → E("1","err_deadline_exceeded") on 1 e40; Start e41; Tick e1039; Tick e1040; Opened{2} e1050; W e1060; A("2","synthetic-room") e1070 | [Close{1}], [], [] each with unauthorized; [Open{2, no token}] with no word. Stop: [], no deadline, no word. Deadline: [Close{1}], [], [] each with deadline, retry at 1040 with no word; [], [Subscribe{2,"2","synthetic-room"}], [], connected, no word |
| E50 | `e50-channel-mismatch` | E5, also with resumed true → T("d-1") on 1 e25; A("1",r) on 1 e30 for r `other-room` and `Synthetic-room`; T("d-1") on 1 e40; Tick e100000 | [], [Close{1}], [], []; no deadline; disconnected, installation, consent and gap unknown; gaps() empty, every item_gaps count 0; `channel_mismatch` |
| E51 | `e51-mismatch-lifetime` | E5 → A("1","other-room") on 1 e30 and e40; A("1","synthetic-room") on 1 e41. Then Start{"synthetic-room",false} e50; Opened{2} e60; W on 2 e70; A("1","synthetic-room") on 1 e75; A("2","synthetic-room") on 2 e80. Separately Stop e50 | [Close{1}], [], [] each with `channel_mismatch`; no deadline, no gap. [Open{2, no token}], [], [Subscribe{2,"2","synthetic-room"}], [], [] each with no word; connected, gap none. Stop: [], no deadline, disconnected, no word |
| E52 | `e52-mismatch-ignored` | E5 → each separately on 1 e30 a success with room `other-room` and nonce "x", without nonce, with topic `channel.other`, or with the member `nonce` twice; Tick e10019 and e10020; A("1","synthetic-room") on 1 e10030; the retry; Opened{2}, W on 2; A("2","other-room") on 1; A("2","synthetic-room") on 2. Separately Live → A("1","other-room"), then A("1","synthetic-room") twice, on 1 | []; connecting, gap unknown; [], [Close{1}]; [], disconnected; exact retry at 11020; [], [Subscribe{2,"2","synthetic-room"}], [], []; connected, gap none. Live: [] each, connected, gap none. No word anywhere |
