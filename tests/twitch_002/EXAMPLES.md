# TWITCH-002 (#335) examples

Synthetic values: route broadcaster `1001`, users `2001`/`2002`/`2003`, display names
`SyntheticViewer`/`SyntheticGifter`/`SyntheticRecipient`, message ids `msg-0001`…, arrival `A`
built in the test. "Facts" lists event_type, schema, source time, actor, display, money,
payment, activity. Every Event is compared field by field except `normalized`, which is
checked only through `rule_input`, equal/different relations and its 32768-byte bound.

| Row | Test | Input | Expected |
| --- | --- | --- | --- |
| E1 new sub | `e1-new-subscription` | `channel.subscribe` v1, `msg-0001`, user 2001, tier `1000`, is_gift false | Event{subscribe, new_subscription, identity (twitch, 1001, twitch.eventsub.message, msg-0001), facts (twitch.channel.subscribe, 1, ∅, 2001, SyntheticViewer, ∅, ∅, ∅), arrival A, key `twitch.eventsub.message:msg-0001`, not_applicable, `individual`, `twitch.eventsub:channel.subscribe.v1`}; rule_input = {subscription, [tier `1000`, classification `new`]} |
| E2 gift recipient | `e2-gift-recipient` | as E1 with is_gift true (`msg-0002`) | classification gift_recipient, award_class `gift_recipient`; rule_input = not_credited |
| E3 gift bundle | `e3-gift-bundle` | `channel.subscription.gift` v1, user 2002, total 5, tier `2000`, is_anonymous false | Event{subscription_gift, gift_bundle, actor 2002, SyntheticGifter, `individual`, `twitch.eventsub:channel.subscription.gift.v1`}; rule_input = {gift_bundle, [tier `2000`, gift_count 5]} |
| E4 anonymous gift | `e4-anonymous-gift` | as E3, is_anonymous true, user_* null, total 3 | actor and display absent; rule_input = {gift_bundle, [tier `2000`, gift_count 3]} |
| E5 resub | `e5-resub` | `channel.subscription.message` v1, tier `3000`, cumulative 15, streak 4, duration 6 | Event{subscription_message, reported_resub, `twitch.eventsub:channel.subscription.message.v1`}; facts carry no month count; rule_input = {subscription, [tier `3000`, classification `resub`]} |
| E6 cheer | `e6-cheer` | `channel.cheer` v1, bits 250, is_anonymous false | Event{cheer, cheer, `twitch.eventsub:channel.cheer.v1`}; rule_input = {cheer, [bits 250]} |
| E7 anonymous cheer | `e7-anonymous-cheer` | as E6, is_anonymous true, user_* null | actor and display absent; rule_input = {cheer, [bits 250]} |
| E8 no gift double count, any order | `e8-no-gift-double-count` | bundle B (total 2, tier `1000`) and recipients R1 (2001), R2 (2003), fed as B,R1,R2 and as R1,R2,B | each message's Event equal in both orders; exactly one rule input in each order: B's {gift_bundle, [tier `1000`, gift_count 2]}; R1, R2 not_credited |
| E9 duplicate delivery | `e9-duplicate-delivery` | the E6 frame twice | two equal Events (identity, facts, normalized) → receipt `retry` |
| E10 same id, other content | `e10-same-id-other-content` | `msg-0006` with bits 250, then with bits 300 | identities equal, normalized differ → live intake `conflict`; rule inputs bits 250 and 300 |
| E11 no correlation by equal fields | `e11-no-correlation` | E1 under `msg-0011` and `msg-0012` | distinct identities and keys; all other fields equal |
| E12 configured value is not cash | `e12-no-cash` | E1–E7 | facts.money absent in every Event; no RuleMoney fact in any rule input |
| E13 unknown tier kept | `e13-unknown-tier-kept` | E1 with tier `4000` (`msg-0013`) | Event produced as E1; rule_input = {subscription, [classification `new`]}; no tier fact |
| E14 documented limits | `e14-documented-limits` | `documented(...)` | renewal_payments → incomplete; prime_status → unknown; gap_replay → none |
| E15 same id, other months | `e15-same-id-other-months` | E5 under `msg-0015`, then with only cumulative 16; only streak 5; only duration 7; and duration 1 against duration absent | identities and facts equal, normalized differ → live intake `conflict`; rule_input = {subscription, [tier `3000`, classification `resub`]} |
| X1 malformed | `x1-malformed` | not JSON; a duplicate key in `event`; 256 KiB + 1 byte; `event` is an array | malformed |
| X2 not a notification | `x2-not-notification` | message_type `session_keepalive`, `session_welcome`, `revocation` | not_notification |
| X3 unsupported type | `x3-unsupported-type` | `channel.follow` v2; `channel.bits.use` v1 | unsupported_type |
| X4 unsupported version | `x4-unsupported-version` | `channel.cheer` v2; `channel.subscribe` v2 | unsupported_version |
| X5 envelope mismatch | `x5-envelope-mismatch` | metadata type `channel.cheer`, payload type `channel.subscribe` | envelope_mismatch |
| X6 identity | `x6-missing-identity` | message_id missing; message_id empty | missing_identity |
| X7 wrong broadcaster | `x7-wrong-broadcaster` | event broadcaster 1999; condition broadcaster 1999 (route 1001) | source_binding_failure |
| X8 missing field | `x8-missing-field` | cheer without bits; gift without total; subscribe without tier; subscribe without is_gift; non-anonymous cheer with null user_id | missing_field |
| X9 invalid count | `x9-invalid-count` | bits 0; -5; 2.5; `"250"` (string); 18446744073709551616; total 0 | invalid_count |
| X10 bad normalized bytes | `x10-bad-normalized` | rule_input of empty bytes; of E6's bytes truncated by one byte | invalid_normalized |
