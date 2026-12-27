# StreamElements live tips v1 (#1587)

Revision 1. It says how a tip from the live StreamElements connection reaches the ledger and is
credited by the rules of the server file. The wire of `streamelements_astro.hpp`, the storage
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

1. One transaction writes the receipt, the entry and the rule custody with the pause and the author
   of that moment. Only its acknowledged commit gives the verdict `admitted`. It names no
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

## 5. What the rules see

A ready tip is exactly one `payment_received` with `payment_kind` "tip", the stored payment evidence,
the exact `source_amount`, and the common facts: provider, source account, connection, arrival, pause,
and the name and creation time when they were sent. The stored receipt, item, proof, evidence and
money must agree. If not, the step fails closed. No shipped source sends `payment_confirmed` today,
so a rule with that trigger never matches.

A ready tip whose payment is not registered for its own receipt, or that was paused at its receipt,
contradicts itself. It is held without a credit, and other support is not affected. The review list
of the rule host shows it with the reason `no_root_capture`. There is no way to release it yet.

A tip in the reporting currency has the identity rate 1. Another currency has no rate yet (#1576).
Amounts are compared exactly. Only the final milliseconds and micro-points are rounded, half to even.

## 6. Why a tip is held

Every reason that applies is stored. #1847 shows them in the program. Until then the review list
shows Twitch only, and there is no way to accept or reject a held tip.

| Stored reason | Cause |
|---|---|
| `evidence_review_required` | The status is absent or not `success`. |
| `settlement_review_required` | The settlement is open and not accepted automatically: another `settlement_policy`, or the payment is not confirmed. |
| `settlement_record_only` | `settlement_policy` is `record_only`. |
| `missing_rate` | The tip is not in the reporting currency. |
| `review_pending` | The timer was paused by hand at the receipt, or the transaction is a repeated one. |
| hold `repeated_payment_reference` | An earlier tip of the same channel has this transaction. |
| hold `numeric_overflow` | The amount exceeds the decimal limits. There is no receipt. |

With `accept_provider_settlement` a confirmed tip passes the settlement check automatically. It stays
labelled as provider-reported completion with unverified refund coverage. Nothing here calls it
settled, and no settlement decision is made. Phase 3 is never released automatically.

A first pass that was interrupted after its attempt is credited only after an audited Resume, because
nobody can know whether it was written (`rule-chain-state-v1`, C24 and C28). No shipped route offers
that Resume yet. The test of it calls the rule host directly and is no route for a tip.

## 7. For the operator

- Confirm the channel before Start or keep a working file ID and stored token. Set `settlement_policy` in
  the server file first, because the saved channel also fixes the policy in force. Choose
  `accept_provider_settlement` only if completed tips may count although refunds are not covered.
- Use a rule with the trigger `payment_received` and the payment kind "tip".
- Do not send test tips on the live channel during a subathon. They can count.
- After a gap, compare the tips in StreamElements with the program. Missed tips are not fetched.
- A tip in another currency, with an unknown status or received during a manual pause waits.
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
| T08 | `record_only`, no status, USD, paused at the receipt, pause ended | Five reasons stored together |
| T09 | USD | Held for the missing rate only, original money kept |
| T10 | Two tips with one transaction, repeat, restart | The first is credited, the second held, also after the repeat |
| T11 | Two tips of the same person, time and amount | Two credits, 82,000 ms, 5 points, each goal once |
| T12 | No transaction, a currency in small letters, then a tip | Two item gaps, T01 |
| T13–T15 | The server stops after the receipt, the evidence or the plan | T01 before the first connection, same contribution and plan |
| T16 | It stops after the attempt of the pass | Held, no credit before the Resume, T01 once after it |
| T17 | The commit of the credit is not acknowledged | The host stops, the next start finds T01, no second pass |
| T18 | A repeated payment stopped after its receipt loses its stored hold, then a tip with its own payment | The first tip is credited once, the damaged one held with `no_root_capture`, the new one credited: 82,000 ms, 5 points |
| T19 | A tip paused at its receipt, its stored review changed to not required, pause ended | Held with `no_root_capture`, no credit |
| K01 | A held Cheer and a held tip | The review list shows the Cheer only, both stay held |

## 9. What is not verified

#375 showed the sign-in, the channel, a cut and the reconnect with a visible gap, with no tip at all.
These points stay open until #1752: the status and field values of real tips, whether `_id` is stable
and distinct, real or emulated origin, order, repeats and the time around a reconnect. There is no
refund feed and no replay guarantee.
