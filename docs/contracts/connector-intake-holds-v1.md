# Connector intake review holds — revision 1

Task: API-882 ([#882](https://github.com/Kernol12/subathon-bot-ai/issues/882)). Tier A (writer and storage).
Authority: [specification v0.45](../specification.md) §§3.2–3.5, 14, 18; advisor rulings 369.3, 369.6,
369.25 (on #369) and 882.1 (on #882); [receipt intake revision 1](receipt-intake-v1.md).
Status: contract stage. Planned; nothing here is authored as tests, implemented or verified.

## 1. Boundary

Connector intake owns one typed, retained hold for two reasons (369.6). Neither reason credits,
merges or truncates anything.

- `repeated_payment_reference`: a later, distinct support receipt repeats an exact payment
  reference within the same `ReceiptOrigin` (369.3).
- `numeric_overflow`: an identified input's exact amount exceeds the supported numeric
  representation (spec l.150: "Numerical overflow holds the affected input for review without
  applying its effects"; l.639: "hold overflowing input for review without effects").

Out of scope:

- Resolving a hold (accept, reject or manual valuation) is follow-up
  [#1132](https://github.com/Kernol12/subathon-bot-ai/issues/1132). This task only *retains* the
  hold, which meets the holding part of l.150 (882.1 Q3). A `repeated_payment_reference` hold is
  still reviewable now, through its pending contribution (§3).
- Overflow of a final credited effect (`core::round_effect_units`) belongs to the application-hold
  owner ([application holds](sqlite-application-holds-v1.md)).
- The production StreamElements `HoldOwner` wiring (`streamelements_astro.hpp:71–76`) belongs to
  [#371](https://github.com/Kernol12/subathon-bot-ai/issues/371) (882.1 Q5). #371 is the first
  consumer: it maps `HoldOwner::submit` to the owner's `Item` command, maps `retain_overflow` to
  `AmountOverflow`, and maps a `held` result to `Status::held`.
- The migration step number, prefix, digest and manifest budget are left out under 240.11. #882
  joins the owner-confirmed migration order after #240 (882.1 Q0). A numbered rebind assigns
  them before the tests stage, and that stage authors no tests or tracked SQL until then.

## 2. Public header changes (`server/include/subathon/server/connector_intake.hpp`)

```cpp
enum class HoldReason { repeated_payment_reference, numeric_overflow };

struct IntakeResult {            // existing fields unchanged
    ...
    std::optional<HoldReason> hold{};  // present exactly when a hold row governs the result
};

// An identified input whose amount overflowed before facts could be built (369.25: Astro
// passes the raw token, bounded only by its 256 KiB body limit). The owner bounds it.
struct AmountOverflow {
    QByteArray key;                                     // intake_ref, 1..4096 bytes
    core::ReceiptIdentity identity;                     // must lie in the selection's scope
    std::optional<core::ReceiptLinkReference> payment;  // exact transaction reference
    QByteArray amount;                                  // raw token, 1..262144 bytes
    QByteArray currency;                                // 1..4096 bytes, as received
    core::ReceiptArrival arrival;                       // retained refs must resolve
};

using Command = std::variant<Baseline, OpenGap, BeginHistory, Item, Page, Inspect, AmountOverflow>;
```

- Both reasons return the existing `IntakeStatus::held`. Every other status keeps its meaning.
- A live or history `Item` follows the same overflow path when its `facts.money->original_decimal`
  passes syntax but makes `core::parse_decimal` throw `std::length_error`. The limits are 512
  bytes, 256 digits and an exponent of 256 (`exact_decimal.hpp:15–17`).
- `std::invalid_argument` is invalid input, never overflow.

## 3. Writer rules

**H1 — repeated-reference key.** The key is `(origin.provider, origin.source_account,
payment.identifier_namespace, payment.opaque_id)`, compared byte for byte with no case folding
(receipt-intake-v1 "Identity, facts and attempts"). It uses only the receipt's *original* facts.
The reported payment-provider label never enters the key (369.3; the StreamElements label is
`Attempt.reported_provider`).

**H2 — scope: support only.** The check applies only when the receipt writer *creates* a receipt
(disposition `created`) for a support observation. Confirmation observations are never held
(882.1 Q1); in code these are `ContributionObservationKind::confirmation` or the admission
`confirmation_only`. Reasons:

- spec l.129: "Payment confirmation links to the original contribution and must not create a
  second credit";
- [receipt-intake-v1](receipt-intake-v1.md) l.50: "A received event and a confirmation event may
  share payment evidence but have distinct receipt IDs" (its example `SharedPayment…`, l.136).

Retry and conflict attempts on an existing identity keep the receipt-intake-v1 decisions
unchanged, which the issue requires ("Existing same-receipt retry/conflict behavior applies").

**H3 — atomic hold.** H3 applies when the receipt's key matches an earlier receipt or an earlier
`numeric_overflow` hold (882.1 Q2).

- The lookup, the hold row and the receipt commit in one writer transaction. The captured
  conditions get `review = pending` before the capture is retained.
- The receipt keeps its own receipt ID. A creation-eligible receipt becomes its own contribution
  with review pending, whatever the catch-up mode. Under the existing linking rule
  (`contribution_evidence.hpp:12`) it is never linked to the earlier contribution, which keeps
  its credit and state unchanged.
- An audit-only support receipt keeps today's behaviour of creating no contribution, and still
  gets the hold row.
- The evidence unit returns `held` with `hold = repeated_payment_reference`. The automatic credit
  is 0 (spec l.508: "Automatic application still requires sufficient payment evidence, valuation,
  and duplicate checks").

**H4 — overflow hold.** An overflow input commits one row and nothing else: no receipt,
contribution, plan, effect or job (l.150). The row retains:

- the identity, payment reference, currency and arrival;
- `amount_length`, the exact byte count;
- `amount_sha256`, over all bytes;
- `amount_head`, the first `min(amount_length, 512)` bytes. `amount_length > 512` marks it
  explicitly as a prefix, so nothing is truncated silently (l.150 "Never silently truncate
  values").

The writer checks the scope, the source fence and the retained references the same way the
receipt writer does: `wrong_scope`, `stale` or `conflict`, each with no write.

**H5 — idempotence.**

- A repeated `AmountOverflow` or `Item` with the same key and identical retained values replays
  with `exact_replay` and `hold = numeric_overflow`, writing nothing.
- The same key or the same identity with any differing value is a `conflict`, with no write.
- An ordinary (non-overflowing) delivery of an identity that is held for overflow is a `conflict`
  and creates no receipt.

**H6 — overflow caps (369.25, 882.1 Q6).** Each cap fails closed: the input is refused and stays
unaccepted, with no row, receipt or credit.

| Cap | Bound | Result over the cap |
| --- | --- | --- |
| Overflow holds per stream scope | 256 rows | `quarantine_full` |
| Overflow holds per installation | 1024 rows | `quarantine_full` |
| Raw amount | 262144 bytes | `limit_exceeded` |
| Retained head | 512 bytes | the longer amount is kept as a prefix plus its length and digest (H4) |

`repeated_payment_reference` rows are one per held receipt, so receipt intake already bounds them;
the caps count overflow rows only.

**H7 — missing rate.** A parseable amount without a rate is not an overflow. It stays the
contribution's `missing_rate` valuation outcome (spec l.319: "Missing currency rate: hold
contribution for review or manual valuation") and writes no hold row.

**H8 — no retroactive hold.** Upgrading a populated store builds the index and adds no hold row.
Receipts already stored that repeat a reference stay as they are and are never held after the
upgrade (882.1 Q4; no release data exists yet). Every receipt created after the upgrade is checked
against all earlier receipts, including those from before it.

## 4. Additive SQL design (no version number)

```sql
CREATE INDEX subathon_receipts_payment ON subathon_receipts(
  provider,source_account,payment_namespace,payment_opaque_id)
  WHERE payment_namespace IS NOT NULL;

CREATE TABLE subathon_intake_holds(
 installation BLOB NOT NULL, provider BLOB NOT NULL, account BLOB NOT NULL, stream BLOB NOT NULL,
 intake_ref BLOB NOT NULL CHECK(typeof(intake_ref)='blob' AND length(intake_ref) BETWEEN 1 AND 4096),
 reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)),
 receipt_id BLOB REFERENCES subathon_receipts(receipt_id),
 origin_provider BLOB, origin_account BLOB, identifier_namespace BLOB, opaque_id BLOB,
 payment_namespace BLOB, payment_opaque_id BLOB,
 arrival_ms INTEGER, connection_ref BLOB,
 configuration_ref BLOB REFERENCES subathon_retained_configurations(reference),
 modifier_context_ref BLOB REFERENCES subathon_retained_contexts(reference),
 currency BLOB, amount_length INTEGER, amount_head BLOB, amount_sha256 BLOB,
 PRIMARY KEY(installation,provider,account,stream,intake_ref),
 UNIQUE(receipt_id),
 FOREIGN KEY(installation,provider,account,stream)
   REFERENCES subathon_intake_sources(installation,provider,account,stream),
 CHECK((payment_namespace IS NULL AND payment_opaque_id IS NULL) OR
  (typeof(payment_namespace)='blob' AND length(payment_namespace) BETWEEN 1 AND 4096 AND
   typeof(payment_opaque_id)='blob' AND length(payment_opaque_id) BETWEEN 1 AND 4096)),
 CHECK((reason=0 AND typeof(receipt_id)='blob' AND length(receipt_id)=8
   AND receipt_id<>X'0000000000000000'
   AND origin_provider IS NULL AND origin_account IS NULL AND identifier_namespace IS NULL
   AND opaque_id IS NULL AND payment_namespace IS NULL AND arrival_ms IS NULL
   AND connection_ref IS NULL AND configuration_ref IS NULL AND modifier_context_ref IS NULL
   AND currency IS NULL AND amount_length IS NULL AND amount_head IS NULL
   AND amount_sha256 IS NULL) OR
  (reason=1 AND receipt_id IS NULL
   AND typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096
   AND typeof(origin_account)='blob' AND length(origin_account) BETWEEN 1 AND 4096
   AND typeof(identifier_namespace)='blob' AND length(identifier_namespace) BETWEEN 1 AND 4096
   AND typeof(opaque_id)='blob' AND length(opaque_id) BETWEEN 1 AND 4096
   AND typeof(arrival_ms)='integer' AND typeof(connection_ref)='blob'
   AND typeof(configuration_ref)='blob' AND length(configuration_ref)>0
   AND typeof(modifier_context_ref)='blob' AND length(modifier_context_ref)>0
   AND typeof(currency)='blob' AND length(currency) BETWEEN 1 AND 4096
   AND typeof(amount_length)='integer' AND amount_length BETWEEN 1 AND 262144
   AND typeof(amount_head)='blob' AND length(amount_head)=min(amount_length,512)
   AND typeof(amount_sha256)='blob' AND length(amount_sha256)=32)));

CREATE UNIQUE INDEX subathon_intake_hold_identity ON subathon_intake_holds(
  origin_provider,origin_account,identifier_namespace,opaque_id) WHERE reason=1;
CREATE INDEX subathon_intake_hold_payment ON subathon_intake_holds(
  origin_provider,origin_account,payment_namespace,payment_opaque_id)
  WHERE reason=1 AND payment_namespace IS NOT NULL;
CREATE INDEX subathon_intake_hold_budget ON subathon_intake_holds(
  installation,provider,account,stream) WHERE reason=1;
```

- Reason-0 rows carry no payment columns. Their key is read from the referenced receipt through
  `subathon_receipts_payment`.
- Reads name their index with `INDEXED BY` and use `LIMIT`. A key lookup reads at most one row per
  source (receipts and holds). A budget count reads at most 257 rows per stream and 1025 per
  installation, following `sqlite_connector_intake.cpp:89–103`.
- Row preservation: the step only adds objects. Every existing row, object and shipped statement
  stays byte-identical, and no `INSERT` or `UPDATE` runs (H8).
- Populated-upgrade examples for the rebind:
  - (U1) a store at the predecessor head with receipts sharing a reference upgrades with zero hold
    rows;
  - (U2) after U1, a new receipt repeating a pre-upgrade reference is held;
  - (U3) every reader below passes its upgrade control at the new head.

## 5. Existing readers (first catalog review packet)

Head-gated readers append the new exact head to their witness set in the step's own change, never
as a range (`sqlite_successor_readers.hpp:8–13`):

| Reader | Gate today | Change |
| --- | --- | --- |
| `routed_successor` callers: `contribution_review_journal.hpp:57`, `sqlite_clock_follow.cpp:227`, `sqlite_financial_catalog.hpp:47`, `sqlite_milestone_detail.hpp:188`, `sqlite_milestone_interruption.cpp:126`, `sqlite_modifier_activations.cpp:253`, `sqlite_rate_overrides.cpp:640`, `sqlite_terminal_partition.hpp:25` | v22, v23, v24, RULES-007 | adds the new head |
| `rate_sync_relation` (`sqlite_rate_overrides.cpp:639`) | v24, RULES-007 | adds the new head (the step keeps the relation) |
| Plan, bundle and hold heads (`sqlite_application_plans.cpp`, `sqlite_application_bundle_access.cpp`, `sqlite_application_holds.cpp`) | v22/v23/v24/RULES-007 sets | add the new head |
| Manifest-checked readers: `receipt_repository_manifest` via `sqlite_contributions.cpp:483`, `connector_intake_repository_manifest` via `contribution_review.cpp:135–157` and `contribution_review_journal.hpp:50–51` | expected schema of their base steps | unchanged; the upgrade control proves the extra objects are tolerated |
| Direct SQL readers of `subathon_receipts` and the intake tables: `sqlite_receipts.cpp`, `sqlite_connector_intake*.cpp`, `connector_intake_{live,history,start}.cpp`, `reference_intake.cpp`, `sqlite_reference_capture.cpp`, `sqlite_financial_refunds.cpp`, `arrival_rule_configuration_resolve.cpp` | per their manifests | unchanged SQL; one upgrade control each in the tests stage |

#730's reader table R1–R16 ([credential-removal-repin-v26.md](credential-removal-repin-v26.md)) is
refreshed against `main` at the rebind. Any reader added by then joins this list.

## 6. Examples

All values are synthetic. O is origin `("synthetic", "acct-1")`, O′ is `("synthetic", "acct-2")`,
ns is `synthetic.transaction`, and A–F are distinct receipt identities in O. "Credit 0" means no
plan, effect or job row for that input.

| # | Given | Input | Expected | Source |
| --- | --- | --- | --- | --- |
| R1 | empty | support A, ref (ns,"tx-1") | `created`; ordinary path; no hold row | l.134 |
| R2 | R1 | support B, ref (ns,"tx-1") | `held`, `repeated_payment_reference`; B has its own receipt ID and CID, review pending; credit 0; A's contribution unchanged | 369.3, H3 |
| R3 | R1 | as R2, other reported provider label | same as R2 | 369.3 |
| R4 | R2 | B again, identical facts | `exact_replay`; still one hold row; one more `retry` attempt | receipt-intake-v1 table |
| R5 | R1 | A again, identical facts | `retry`; no hold row | H2 |
| R6 | R1 | A with ref (ns,"tx-2") | `conflict` attempt; no hold row | H2 |
| R7 | R1 | support C in O′, ref (ns,"tx-1") | not held | 369.3, l.117 |
| R8 | R1 | support D, ref (ns′,"tx-1"); support E, ref (ns,"TX-1") | neither held | H1 |
| R9 | R1 | support F, no ref | not held | H1 |
| R10 | R1, catch-up `automatic` | as R2 | as R2; review pending despite automatic | l.508 |
| R11 | R2 | third support receipt, ref (ns,"tx-1") | held, like R2 | H3 |
| R12 | R1 | history-page support item, ref (ns,"tx-1") | held, like R2 | l.510 |
| R13 | R1 | confirmation receipt, ref (ns,"tx-1") | not held; existing confirmation path | 882.1 Q1, l.129 |
| R14 | R1 | R2 with a `before_commit` veto | no receipt and no hold row; a later retry gives R2 | l.131–137 |
| R15 | R2 | an authorized reviewer accepts B through `ContributionReview` | ordinary accept outcome for B | l.216–225 |
| O1 | empty | `AmountOverflow` G, 600-byte token, ref (ns,"tx-9") | `held`, `numeric_overflow`; `amount_length` 600, head = bytes 1–512, SHA-256 of all 600; no receipt; credit 0 | l.150, H4 |
| O2 | empty | `Item` with a 300-digit amount (≤ 512 bytes) | held; head = whole token | `exact_decimal.hpp:16` |
| O3 | empty | `Item` with amount `1e257` | held | `exact_decimal.hpp:17` |
| O4 | O1 | G again, identical | `exact_replay`; still one row | H5 |
| O5 | O1 | G with another overflowing amount | `conflict`; no write | H5 |
| O6 | O1 | `Item` with G's identity, amount `4.2` | `conflict`; no receipt | H5 |
| O7 | O1 | support H (new identity), amount `4.2`, ref (ns,"tx-9") | held, `repeated_payment_reference` | 882.1 Q2 |
| O8 | empty | 262144-byte amount | held; head 512 bytes | H6 |
| O9 | empty | `Item` with amount `1.2.3` | invalid input; no row | §2 |
| O10 | empty | parseable amount, rate missing | no hold row; contribution with `missing_rate` | l.319, H7 |
| O11 | empty | O1 with a `before_commit` veto | no row; a retry gives O1 | H4 |
| O12 | O1 | G's identity in a scope outside the selection | `wrong_scope`; no write | H4 |
| C1 | 256 overflow rows in the stream | one more overflow | `quarantine_full`; no write | H6, 882.1 Q6 |
| C2 | 1024 overflow rows across the installation, < 256 in this stream | one more overflow | `quarantine_full`; no write | H6 |
| C3 | empty | 262145-byte amount | `limit_exceeded`; no write | H6 |
| C4 | empty | 512-byte overflowing token; 513-byte token | head = all 512 bytes, then the first 512 of 513 with `amount_length` 513 | H6 |
| U1–U3 | see §4 | | | H8 |
