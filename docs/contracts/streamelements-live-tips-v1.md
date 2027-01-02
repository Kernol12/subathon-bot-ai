# StreamElements live tips v1 (#1587, #1577)

Revision 12 binds a new live tip to the rules in force when stored (#1944).
Revision 11: #1967 lets the owner accept such a tip at a rate entered by hand for it alone.
Revision 10: #1576 lets the owner accept a tip that waits for a rate, at the recorded rate in force.
Revision 9: #1847 lets the owner resume an interrupted first credit.
Revision 8: #1977 compares the value of a receipt with its own evidence policy at the first credit.
Revision 7: #1847 lets the owner accept a held tip.
Revision 6: #1957 compares a tip in the server file currency with a rule amount in another currency
through the rates saved at its receipt.
Revision 5: #1971 also compares the columns of the plan of a reopened converted chain, and refuses
a payment with rates from a source without pages.
Revision 4: #1962 compares a reopened converted chain with its plan, and #1847 lets the owner list
and reject held tips. It says how a tip from the live StreamElements connection reaches the ledger and is
credited by the rules recorded at its receipt. Both its rule comparisons and its configuration use
the rules in force on the writer when that receipt is stored. The wire of `streamelements_astro.hpp`, the storage
schema, the configuration version and the stored activation stay as they are. No console command and
no provider call is added. The mapping without credit (#1078) and `deliver` (#1392) stay for calls
that name no cut.

## 1. What counts

A tip counts when its first receipt is written on the acknowledged `channel.tips` subscription of
the configured channel, after the switch to this version. That is the only test of newness.

- The first durable receipt decides. Nothing is imported, replayed or credited later from history.
- StreamElements documents no field that marks a repeated, recovered or emulated tip. The creation
  time cannot show it either. The program never guesses that a tip is a test.
- **Limit:** a test tip that StreamElements sends exactly like a real one counts like a real one.
  Simulations use their own path (specification section 15).
- Only status `success` confirms a payment. `approved`, the event type and the moderation topic
  confirm nothing. An absent creation time, name or actor stays absent.
- A tip without `_id`, `transactionId`, a positive amount or a usable currency stays an item gap,
  without a receipt. An amount above the decimal limits stays a hold of the holds contract.

## 2. The accepted item

The live path adds two values to the item of #1078 and changes nothing else in it:

| Field | Value |
|---|---|
| normalized | `streamelements.astro.tip.v2` |
| disjointness proof | `streamelements.astro:channel.tips.v1` |

The proof says that the item is individual support from this one topic, which is its own award class
beside every Twitch class. A raw ID proves nothing. Each registered lane has its own validator, and
the scope of the selection chooses it, in any order of the lanes. Without a lane the answer is
unproved. The StreamElements validator accepts only the registered scope, generation and profile,
the key `streamelements.tip:<_id>`, role `support`, kind support, class `individual`, event type
`streamelements.tip.completed` version 1, a payment reference in `streamelements.transaction`,
money, and both values above. A position, activity, membership proof or aggregate metric refuses it.
An item that is not proved is recorded without credit, as before.

## 3. Tips recorded before this version (EP = A)

An entry with tag `streamelements.astro.tip.v1`, the audit disposition, an empty proof and no rule
custody was recorded before. It is never credited: not by a repeat, a reconnect, a restart, an
update of the store or a stop between its receipt and its settlement. Nothing is filled in later.

For a delivery on such a key, and only then, the program compares the incoming tip in the old form:
the same item with the v1 tag and no proof. Every field is still compared. An equal tip is a retry,
any difference is a conflict. No stored value is copied into the incoming item. A damaged entry is
no old entry and fails closed. Old entries hold no payment key, so a new tip with another `_id` and
the same transaction is not a repeated payment.

## 4. From the receipt to the credit

1. One transaction writes the receipt, the entry and the rule custody with the valuation, the pause
   and the author of that moment. Only its acknowledged commit gives the verdict `admitted`. It names no
   contribution yet. `held` with `repeated_payment_reference` has custody too. `recorded` means a
   receipt without custody. Without an acknowledgement there is no verdict.
2. The next steps write one contribution, its evidence and one initial plan. The tip is then ready
   (phase 2) or held (phase 3).
3. The rules run once for a ready tip. Claim, pass, effects, milestones and phase 4 commit together,
   also when no rule matches.

An acknowledged custody wakes these steps, and every start runs them before the first connection. A
repeat of the same tip changes nothing. Another `_id` with a transaction that this version has
already registered gets its own receipt, contribution and plan and stays held. Equal names, amounts
or times never join two tips.

The valuation reads the verified rates in force once, inside that transaction. It is final: a later
sync, a manual rate, a restart or a repeat never changes it. A refused rate lookup holds a tip that
needs conversion to the file currency. For a tip already in that currency, only the foreign
comparison becomes unknown. A failure that leaves as an exception undoes the whole receipt.

Only explicit acceptance can add a valuation to a held tip later. At the recorded rate it freezes the
confirmed table in a new audited intake plan revision and the first credit together. The receipt, its
observation and revision 1 never change. Rate sync, reporting changes and restart alone never release
it. An explicit Accept may instead record one rate entered by hand for this tip. Only the original
amount and its conversion to the server file currency are known from that choice. A comparison in a
third currency is unknown. No table is read or changed for the choice. The receipt, observation and
intake revision 1 stay unchanged. The audited revision 2 and first credit commit together. A refund
uses the original actual effects.

## 5. What the rules see

A ready tip is exactly one `payment_received` with `payment_kind` "tip", the stored payment evidence,
the exact `source_amount`, and the common facts: provider, source account, connection, arrival, pause,
and the name and creation time when they were sent. The stored receipt, item, proof, evidence and
money must agree. If not, the step fails closed. No shipped source sends `payment_confirmed` today,
so a rule with that trigger never matches.

A ready tip whose payment is not registered for its own receipt, or that was paused at its receipt,
contradicts itself. It is held without a credit, and other support is not affected. The review list
of the rule host shows it with the reason `no_root_capture`. There is no way to release it yet.

A tip in the server file currency has the identity rate 1. A tip in another currency keeps its own
amount, the exact rate to the file currency and, unless the owner entered its rate by hand (§4), the
whole snapshot of the rates in force: every source, manual rate, original spelling and time, also
the absent ones. Inverse and crossed pairs count, and a pinned rate goes before a fetched one. The
reference of the snapshot is then the reference of the resolution.
The same snapshot compares the root with an amount in any currency, at the credit and
at every reopen. A pair that it does not have is unknown, and that condition does not match.
Amounts are compared exactly. Only the final milliseconds and micro-points are rounded, half to even.

A new tip in the file currency keeps its original amount and rate 1. When an enabled
`payment_received` rule compares `source_amount` in another currency, the receipt freezes the
verified nonempty effective table separately for comparison if it fits the writer limits. Valid old
rates count without an age limit. The runner owns the warnings. An absent or unusable pair gives an
unknown comparison. Earlier receipts keep their original result.

For tips converted with a snapshot, and for tips in the file currency with frozen comparison rates,
the next statements replace line 39 and section 3.2 of `rule-chain-state-v1`:

- A newly converted StreamElements root supplies the effective snapshot frozen at receipt as
  arrival_rates, including on reopen. A root without frozen rates keeps its existing behaviour. A
  child takes none. Use the confirmed snapshot for root comparisons on credit and reopen.
  On reopening a converted root, require its original money, resolution and complete snapshot to
  agree with the retained plan of its first credit. The plan columns `monetary`, `missing_rate`,
  `original_decimal`, `currency` and `resolution_ref` and the key of the snapshot row agree with
  that evidence as well. Missing or inconsistent evidence makes that history unavailable. A first
  payment with rates from a source without pages is a conflict of that receipt, and nothing is
  written for it.
- A converted root and a file-currency root with frozen comparison rates both supply `arrival_rates`
  and keep one framed RSV1 in RCC2. On reopen the latter must agree with the first credit's original
  money, identity resolution, rate 1 and complete snapshot saved under its comparison key. Missing or
  inconsistent evidence makes that history unavailable. Evidence that breaks between the receipt and
  the credit stops only this tip. A receipt is without rates only if its snapshot reference is its
  evidence policy. Any other reference needs its valid table. The first credit of every tip compares
  its plan with its receipt, after an explicit acceptance at the recorded rate with revision 1.
- `_captures` keeps the original facts, authors and modifier context. RCC2 adds one framed RSV1 to
  such a root and restores its snapshot reference from that document. RCC1 is unchanged. Children
  carry no snapshot. Only `payment_received` may write RCC2. RCC1 stays byte-identical and children
  take no rates.

Only a reviewed payment root with this choice uses RCC3. It has exactly the fields of RCC1 and says
that the first credit was valued by hand. The value itself stays in that credit’s plan and is not
copied into the root. At reopen the plan must hold a manual valuation of the root’s original money,
its repeated columns must agree, and it must equal the valuation of the audited intake revision 2.
Otherwise the history is unavailable. A child receives neither rates nor manual evidence. RCC1 and
RCC2 remain unchanged.

## 6. Why a tip is held

Every reason that applies is stored. The review list shows a held tip with all of them, and the
owner can accept or reject it. The owner may accept a held tip with each choice in the
[contribution review contract](http-api-contribution-review-v1.md). The payment remains
provider-reported completion, refund coverage unverified. Unknown status, record-only and repeated
payment stay blocked. No other hold is lifted without its own consent.

| Stored reason | Cause |
|---|---|
| `evidence_review_required` | The status is absent or not `success`. |
| `settlement_review_required` | The settlement is open and not accepted automatically: another `settlement_policy`, or the payment is not confirmed. |
| `settlement_record_only` | `settlement_policy` is `record_only`. |
| `missing_rate` | The rates in force have no pair for conversion to the file currency. |
| `valuation_unresolved` | For conversion to the file currency, the rates in force are damaged, unsupported, too large or cannot be read. |
| `review_pending` | The timer was paused by hand at the receipt, or the transaction is a repeated one. |
| hold `repeated_payment_reference` | An earlier tip of the same channel has this transaction. |
| hold `numeric_overflow` | The amount exceeds the decimal limits. There is no receipt. |

With `accept_provider_settlement` a confirmed tip passes the settlement check automatically. It stays
labelled as provider-reported completion with unverified refund coverage. Nothing here calls it
settled, and without the owner no settlement decision is made. Phase 3 is never released
automatically.

A first pass that was interrupted after its attempt is credited only after an audited Resume, because
nobody can know whether it was written (`rule-chain-state-v1`, C24 and C28). Only explicit audited
Resume permits another automatic attempt. A committed pass stays credited once even if its reply was
lost. The route is the Resume of the [contribution review](http-api-contribution-review-v1.md) §5,
which also closes an Accept that was cut off. Closing a
reviewed attempt awards nothing.

Old rates hold no tip. The server log warns with one line when a threshold of the settings is
reached, and again only after that warning has ended or the server has started again:

| Line | Cause |
|---|---|
| `rates.fetch_old` | The last successful fetch is 24 hours old (default). |
| `rates.basis_old` | Rates in use were published 72 hours ago (default). For Frankfurter, which names only a day, more than 72 hours after the end of that day (UTC). |

## 7. For the operator

- Confirm the channel before Start or keep a working file ID and stored token. Set `settlement_policy` in
  the server file first, because the saved channel also fixes the policy in force. Choose
  `accept_provider_settlement` only if completed tips may count although refunds are not covered.
- Use a rule with the trigger `payment_received` and the payment kind "tip".
- Do not send test tips on the live channel during a subathon. They can count.
- After a gap, compare the tips in StreamElements with the program. Missed tips are not fetched.
- A tip in another currency counts with the rates in force at its receipt. Choose the source of the
  rates before the first such tip: one without a rate waits, also after the rate arrives. Then the
  owner can accept it in the review at the recorded rate that the preview shows, or at a rate entered
  there by hand.
- A foreign threshold for a file-currency tip uses the rates saved at receipt. A later update cannot
  make it match.
- A tip with an unknown status or received during a manual pause waits. The review list names every
  reason. The owner accepts the paused tip there with its choice or rejects either one. A tip with an
  unknown status cannot be accepted, and one with a repeated transaction stays held.
- Old rates stay in use. Watch the server log for the two lines of section 6.
- A refund after the credit changes nothing here (#372, #1050).

## 8. Examples

File M: 80,000 ms, cap 82,000 ms, goals m1, m2 and m3 at 1, 2 and 4 points, currency EUR, and
`accept_provider_settlement`. One rule on a confirmed tip of at least 4.20 EUR adds 5,000 ms and
2.5 points. A tip is 4.20 EUR with status `success` and its own transaction unless the row says more.

| ID | Given | Expected |
|---|---|---|
| T01 | A tip without name and creation time, `approved` rejected | Credited without a further call: 2,000 ms applied, 3,000 limited, 82,000 left, 2.5 points, m1 and m2, 1.5 points to m3 |
| T02 | 4.199999999999999999 EUR | One pass without an effect |
| T03 | The moderation topic before and after the tip, a repeat with another envelope ID, one after a reconnect | Topic ignored, two retries, T01 once |
| T04 | Restart, a repeat, then another spelling of the amount, payment and evidence | One retry, three conflicts, no stored row changes |
| T05 | A tip recorded before, restart, equal and changed repeats, then a new `_id` | Old entry unchanged and without credit, T01 for the new one only |
| T06 | Unknown status, then `success` on the same `_id` | Held for evidence and settlement, conflict |
| T07 | `require_settlement_review` | Held for settlement only, confirmed, refund coverage unverified |
| T08 | `record_only`, no status, USD without a USD/EUR rate, paused at the receipt, pause ended | Five reasons stored together |
| T09 | USD without a USD/EUR rate | Held for the missing rate only, original money kept |
| T10 | Two tips with one transaction, repeat, restart | The first is credited, the second held, also after the repeat |
| T11 | Two tips of the same person, time and amount | Two credits, 82,000 ms, 5 points, each goal once |
| T12 | No transaction, a currency in small letters, then a tip | Two item gaps, T01 |
| T13–T15 | The server stops after the receipt, the evidence or the plan | T01 before the first connection, same contribution and plan |
| T16 | It stops after the attempt of the pass | Held and listed, no credit before the audited Resume, T01 once after it |
| T17 | The commit of the credit is not acknowledged | The host stops, the next start finds T01, no second pass |
| T18 | A repeated payment stopped after its receipt loses its stored hold, then a tip with its own payment | The first tip is credited once, the damaged one held with `no_root_capture`, the new one credited: 82,000 ms, 5 points |
| T19 | A tip paused at its receipt, its stored review changed to not required, pause ended | Held with `no_root_capture`, no credit |
| K01 | A held Cheer and a held tip | The review list shows both, both stay held. K02 to K15 and B01 to B41 are in the contribution review contract |

Rates F: 1 EUR = 1.20 USD = 0.80 GBP, for 1 December 2026, fetched at 08:00 UTC. G is a later sync with
1.40 USD. P pins 1 EUR = 1.50 USD. "Counts" means the totals of T01. The rule asks for at least 4.20 in
the file currency unless the row says more.

| ID | Tip, file currency and rates | Expected |
|---|---|---|
| T20 | EUR 3.50 to USD, F | Counts: 3.50 × 6/5 = 4.20 |
| T21 | USD 5.04 to EUR, F | Counts: 5.04 × 5/6 = 4.20 |
| T22 | USD 6.30 to GBP, F | Counts: 6.30 × 2/3 = 4.20 |
| T23 | EUR 2.80 to USD, F then P | Counts with the pin: 2.80 × 3/2 = 4.20 |
| T24 | USD 6.30 to EUR, F then P | Counts with the pin: 6.30 × 2/3 = 4.20 |
| T25 | USD 7.875 to GBP, P then F | Counts with the pin: 7.875 × 8/15 = 4.20 |
| T26 | USD 5.04 to EUR, F, at least 3.36 GBP | Counts: 5.04 × 2/3 = 3.36. The tip keeps 5/6 |
| T27 | USD 5.039999999999999999 to EUR, F | One pass without an effect |
| T28 | T21 on 5 December, 1 ms after midnight | Counts at 5/6 |
| T29 | CAD 5.04 to EUR, F, then G and a repeat | Held for the missing rate only, a retry, money kept |
| T30 | T21, G before the credit. Another store: T21 after G | Counts at 5/6. The other: 5.04 × 5/7 = 3.60, no effect |
| T31 | T21, P before the credit | Counts at 5/6 |
| T32 | T21 stopped after its plan, G, restart | Counts once at 5/6 before the first connection |
| T33 | T21, G, then the same tip again | A retry, counted once at 5/6 |
| T34 | T21, G, then its full refund worked out | −2,000 ms and −2.5 points, on F. The limited 3,000 ms stay out |
| T35 | EUR 4.20 to EUR, F | Counts with the identity rate, no snapshot |
| T36 | EUR 4.20 to EUR, F, at least 4.20 USD | Counts: 4.20 × 6/5 = 5.04 USD. The tip keeps the identity rate |
| T37 | T21 with all 29 quotes of the ECB | Counts at 5/6 |
| T38 | T21 while the stored decision of F is damaged | Held for `valuation_unresolved` only, money kept |
| T39 | T21 with 32 actions of 1 ms, at the production writer limits | 80,032 ms, 32 effects, no points |
| T40 | T21 stopped after its plan, whose stored value is then 2/3 in GBP | A conflict after the restart, no effect |
| T41 | T21 after its credit, then another name of the snapshot in the stored root, same rates | The history is unavailable. T21 stays credited once and nothing is written |
| T42 | A cheer without facts, written without rates, then with F | 17 bytes: `RCC1`, the tag 2 and three empty lists. With F it is refused |
| T43 | T21 after its credit, then one of the five columns of its plan or the key of its snapshot row changed, the documents stay | The history is unavailable. T21 stays credited once and nothing is written. Without a change it opens |
| T44 | A source without pages supplies a payment with F, then an arrival without rates | A conflict of the first receipt without any row, the second is served |
| T45 | T36 with EUR 3.499999999999999999 | One pass without an effect: 4.1999999999999999988 USD, not rounded |
| T46 | T36, at least 4.20 CAD | Unknown, one pass without an effect. F stays with the tip |
| T47 | T36 before the first rates | Unknown, one pass without an effect |
| T48 | T36 on 5 December, 1 ms after midnight | Counts: 5.04 USD |
| T49 | T36 while the stored decision of F is damaged | Unknown, one pass without an effect. The tip is not held |
| T50 | T49, at least 4.20 USD or at least 4.20 EUR | Counts once for the EUR amount |
| T51 | T36, at least 5.50 USD, G before the credit | One pass without an effect: 5.04 USD. G would give 5.88 |
| T52 | T36 stopped after its plan, G, restart | Counts once on F before the first connection, and its history opens |
| T53 | T36, G, then the same tip again | A retry, counted once on F |
| T54 | T36 stopped after its receipt before the first rates, F, restart, repeat | Still unknown, one pass without an effect, and its history opens |
| T55 | T36 after its credit, then another name of the snapshot in the stored root, same rates | The history is unavailable. T36 stays credited once and nothing is written |
| T56 | T36 stopped after its plan, whose stored value then names no comparison rates | A conflict after the restart, no effect, and the connection stays |
| T57 | T36 paused at the receipt, pause ended, G | Held for the pause only. F stays with the tip, and the review list shows it |
| T58 | T36 at least 6.30 USD, F then P, at the production writer limits | Counts once with the pin: 4.20 × 3/2 = 6.30 |
| T59 | T36 stopped after its plan, its stored rates deleted, restart, then a tip of USD 5.04 | A conflict of the first tip, no effect of it. The second counts, the connection stays |
| T60 | As T59, but the stored rates get another name of the snapshot, same rates | As T59 |
| T61 | T36 after its credit, then one of the five columns of its plan or the name of its rates changed | The history is unavailable. T36 stays credited once and nothing is written |
| T62 | T36 stopped after its receipt, waiting or paused, the first byte of the name of its rates changed there, restart | The plan gets the same name. Waiting: as T59. Paused: the review list, a preview and a Reject answer 503, and nothing is written |
| T63 | T36 stopped after its plan, which then names no rates, its stored rates deleted, restart | Only the receipt still names the rates. As T59 |
| T64a | T50 stopped after its plan, F readable again, one byte of the evidence policy changed in the receipt alone, restart | As T59 |
| T64b | T36 stopped after its plan. Plan and receipt then name no rates, and one byte of the evidence policy changed in the receipt, restart | As T59 |

## 9. What is not verified

#375 showed the sign-in, the channel, a cut and the reconnect with a visible gap, with no tip at all.
These points stay open until #1752: the status and field values of real tips, whether `_id` is stable
and distinct, real or emulated origin, order, repeats and the time around a reconnect. There is no
refund feed and no replay guarantee.
