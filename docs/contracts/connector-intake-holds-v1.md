# Connector intake review holds — revision 1

Task: API-882 ([#882](https://github.com/Kernol12/subathon-bot-ai/issues/882)). Tier A (writer and storage).
Authority: [specification v0.45](../specification.md) §§3.2–3.5, 14, 18; advisor rulings 369.3, 369.6,
369.25 (on #369) and 882.1 (on #882); [receipt intake revision 1](receipt-intake-v1.md);
[exact decimal](exact-decimal-v1.md). Status: contract stage, fix round 1 (R882C-1 to -9).
Planned; nothing here is authored as tests, implemented or verified.

## 1. Boundary

Connector intake owns one typed, retained hold for two reasons (369.6). Neither reason credits,
merges by payment reference or truncates silently.

- `repeated_payment_reference`: a later, distinct *support* receipt repeats an exact payment reference
  that an earlier support intake in the same `ReceiptOrigin` already registered (369.3, 882.1 Q1–Q2).
- `numeric_overflow`: an identified support input's exact amount exceeds the supported numeric
  representation (spec l.150: "Numerical overflow holds the affected input for review without applying
  its effects"; l.639: "hold overflowing input for review without effects").

Out of scope:

- Resolving a hold (accept, reject, manual valuation) and showing its reason in review are follow-up
  [#1132](https://github.com/Kernol12/subathon-bot-ai/issues/1132). This task *retains* the hold, which
  meets the holding part of l.150 (882.1 Q3). A held creation-eligible receipt can already be decided
  through its pending contribution (H3). Audit-only and overflow holds have none and wait for #1132.
- Overflow of a final credited effect (`core::round_effect_units`) belongs to
  [application holds](sqlite-application-holds-v1.md).
- The production StreamElements `HoldOwner` wiring (`streamelements_astro.hpp:71–76`) belongs to
  [#371](https://github.com/Kernol12/subathon-bot-ai/issues/371), the first consumer (882.1 Q5). It maps
  `submit` to `Item`, `retain_overflow` to `AmountOverflow`, and `held` to `Status::held`.
- The step number, prefix, digest and budget are left out (240.11). #882 joins the owner-confirmed
  migration order after #240 (882.1 Q0). A numbered rebind assigns them before the tests stage, and no
  tests or tracked SQL are authored until then.

## 2. Public header changes

`server/include/subathon/server/connector_intake.hpp`:

```cpp
enum class HoldReason { repeated_payment_reference, numeric_overflow };
struct IntakeResult { ... std::optional<HoldReason> hold{}; };  // existing fields unchanged; H9
// An identified support tip whose amount overflowed before facts could be built (369.25: Astro
// passes the raw token, bounded only by its 256 KiB body limit). The owner bounds it.
struct AmountOverflow {
    QByteArray key;                                     // intake_ref, 1..4096 bytes
    core::ReceiptIdentity identity;                     // must lie in the selection's scope
    std::optional<core::ReceiptLinkReference> payment;  // exact transaction reference
    QByteArray amount;                                  // raw token
    QByteArray currency;                                // 1..4096 bytes, as received
    core::ReceiptArrival arrival;                       // retained refs must resolve
};
using Command = std::variant<Baseline, OpenGap, BeginHistory, Item, Page, Inspect, AmountOverflow>;
```

`sqlite_connector_intake.hpp`: `ManagedInput` gains a last member, `ContributionObservationKind kind`.
Live and history callers set it from `Item::kind`, recovery from the kind retained in the AIC1 capture.
Both reasons return the existing `IntakeStatus::held`. Every other status keeps its meaning.

## 3. Writer rules

**H1 — key.** `(origin.provider, origin.source_account, payment.identifier_namespace, payment.opaque_id)`,
compared byte for byte (receipt-intake-v1 "Identity, facts and attempts"), from the receipt's
*original* facts. The reported payment-provider label never enters it (369.3; for StreamElements it is
`Attempt.reported_provider`).

**H2 — support only.** Only support observations (`kind == support`) are checked, held or registered.
Confirmations never are (882.1 Q1). Spec l.129: "Payment confirmation links to the original
contribution and must not create a second credit". [receipt-intake-v1](receipt-intake-v1.md) l.50:
"A received event and a confirmation event may share payment evidence but have distinct receipt IDs"
(example `SharedPayment…`, l.136). The check runs only when the receipt writer *creates* a receipt
(disposition `created`). Retry and conflict attempts keep the receipt-intake-v1 decisions unchanged
("Existing same-receipt retry/conflict behavior applies").

**H3 — registry and atomic hold.** `subathon_intake_payment_keys` holds one row per key: the first
support intake carrying it after the step, either a created receipt or an overflow hold (882.1 Q2). The
writer tells support from confirmation by `kind` at write time. It never reads `subathon_receipts` for
this, because receipts carry no observation kind.

- A created support receipt with a reference probes the registry by primary key (at most 1 row). With
  no row it inserts the key row naming this receipt. With a row it inserts the reason-0 hold row and
  leaves the registry unchanged. Probe, insert and receipt commit in one writer transaction; on a hold
  the captured conditions get `review = pending` before the capture is retained.
- B, a held receipt, keeps its own receipt ID. If it is creation-eligible and has no verified activity
  that an earlier contribution already anchors, it becomes its own contribution with review pending,
  whatever the catch-up mode. Automatic credit is 0 (spec l.508: "Automatic application still requires
  sufficient payment evidence, valuation, and duplicate checks").
- The hold never links B by payment reference. If B carries an already anchored verified activity, the
  existing activity rule applies unchanged (`contribution_evidence.hpp:12`: link or duplicate, no new
  contribution or credit), and B still gets its hold row. An audit-only support receipt keeps today's
  result of no contribution, and also gets its hold row.

**H4 — overflow classification.** These checks run in order before any write, for `AmountOverflow` and
for an `Item` with `facts.money`:

1. More than 262144 bytes → `limit_exceeded`.
2. The amount fails the exact-decimal-v1 l.46 grammar `-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?`
   over every byte → `invalid_input`. The owner checks this itself, because `parse_decimal` refuses over
   512 bytes before checking syntax (exact-decimal-v1 l.82).
3. Within the exact-decimal-v1 l.59–64 limits (512 bytes, 256 digits, exponent 256) it is no overflow.
   An `Item` continues on the ordinary path; an `AmountOverflow` is `invalid_input`.
4. An overflowing amount on a confirmation `Item` or an aggregate `Item` (`award_class != "individual"`)
   → `invalid_input`, no write (H2). Only individual support takes the hold.
5. A receipt already exists for the identity (receipts' unique identity index, at most 1 row) →
   `conflict`, no write. The amount cannot be kept within the receipt writer's bounds, so no conflict
   attempt is recorded.

An `Item`'s arrival is the Item path's normal arrival, `inputs.capture(item).arrival`, as
`quarantine_live` uses it (`connector_intake_live.cpp:884–886`). The capture producer returns it
without valuing an overflowing amount. Scope, source fence and retained references are checked as for
receipts: `wrong_scope`, `stale` or `conflict`, each with no write.

**H5 — overflow row.** One row and nothing else: no receipt, contribution, plan, effect or job (l.150).
It retains:

- the identity, payment reference, currency and first arrival;
- `amount_length` (the byte count) and `amount_sha256` (over all bytes);
- `amount_head`, the first `min(amount_length, 512)` bytes, a *storage bound*. `amount_length > 512`
  marks it as a prefix, and the length and digest keep the whole value identifiable (l.150 "Never
  silently truncate values"). An unregistered payment key is registered by the overflow (H3).

**H6 — idempotence.** Replay equality compares the identity, payment reference, currency,
`amount_length` and `amount_sha256`. Arrival is not compared, as in receipt-intake-v1's Reconnect row
(l.125–140) and l.40–60.

- Same intake key and equal values → `exact_replay`, whatever the arrival. The row keeps its first
  arrival; holds have no attempt rows, so the replay's arrival is not retained.
- Same intake key with another identity or any differing compared value → `conflict`, no write.
- The same identity under another intake key → `conflict`, no write (unique identity index).
- An ordinary delivery of an identity held for overflow → `conflict`; no receipt is created.

**H7 — refusal caps (369.25, 882.1 Q6).** Checked after replay and conflict. Each fails closed: the
input is refused and stays unaccepted, with no row, receipt or credit.

| Cap | Bound | Over the cap |
| --- | --- | --- |
| Overflow holds per stream scope | 256 rows | `quarantine_full` |
| Overflow holds per installation | 1024 rows | `quarantine_full` |
| Raw amount | 262144 bytes | `limit_exceeded` (H4 step 1) |

The 512-byte head is a storage bound (H5), not a refusal cap. Reason-0 rows are one per held receipt,
so receipt intake bounds them. Every reason-1 field has a length bound (§4), so a row's size is bounded.

**H8 — missing rate.** A parseable amount without a rate is not an overflow. It stays the
contribution's `missing_rate` outcome (spec l.319: "Missing currency rate: hold contribution for review
or manual valuation"), with no hold row.

**H9 — results.** `IntakeResult::hold` is set on `held`, on an `exact_replay` of a held input
(receipt or overflow), and on `Inspect` of a held key. `Inspect { key }` for a key held for overflow
returns `held`, `hold = numeric_overflow`, and no attempt, contribution or projection. A
`ContributionReview` preview of B shows its existing blocker `review_pending`. The hold reason is
not a `ContributionBlocker`; showing it in review is #1132.

**H10 — upgrade, no retroactive hold (882.1 Q4).** The step adds empty tables and indexes only. No
existing receipt is held or entered in the registry. The first support receipt with a key created
after the upgrade registers it, and later repeats are held. No release data exists yet (882.1 Q4).

## 4. Additive SQL design (no version number)

```sql
CREATE TABLE subathon_intake_holds(
 installation BLOB NOT NULL, provider BLOB NOT NULL, account BLOB NOT NULL, stream BLOB NOT NULL,
 intake_ref BLOB NOT NULL CHECK(typeof(intake_ref)='blob' AND length(intake_ref) BETWEEN 1 AND 4096),
 reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)),
 receipt_id BLOB REFERENCES subathon_receipts(receipt_id),
 origin_provider BLOB, origin_account BLOB, identifier_namespace BLOB, opaque_id BLOB,
 payment_namespace BLOB, payment_opaque_id BLOB, arrival_ms INTEGER, connection_ref BLOB,
 configuration_ref BLOB REFERENCES subathon_retained_configurations(reference),
 modifier_context_ref BLOB REFERENCES subathon_retained_contexts(reference),
 currency BLOB, amount_length INTEGER, amount_head BLOB, amount_sha256 BLOB,
 PRIMARY KEY(installation,provider,account,stream,intake_ref), UNIQUE(receipt_id),
 FOREIGN KEY(installation,provider,account,stream) REFERENCES subathon_intake_sources(installation,provider,account,stream),
 CHECK((payment_namespace IS NULL AND payment_opaque_id IS NULL) OR
  (typeof(payment_namespace)='blob' AND length(payment_namespace) BETWEEN 1 AND 4096 AND
   typeof(payment_opaque_id)='blob' AND length(payment_opaque_id) BETWEEN 1 AND 4096)),
 CHECK((reason=0 AND typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'
   AND origin_provider IS NULL AND origin_account IS NULL AND identifier_namespace IS NULL AND opaque_id IS NULL
   AND payment_namespace IS NULL AND arrival_ms IS NULL AND connection_ref IS NULL AND configuration_ref IS NULL
   AND modifier_context_ref IS NULL AND currency IS NULL AND amount_length IS NULL AND amount_head IS NULL
   AND amount_sha256 IS NULL) OR
  (reason=1 AND receipt_id IS NULL
   AND typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096
   AND typeof(origin_account)='blob' AND length(origin_account) BETWEEN 1 AND 4096
   AND typeof(identifier_namespace)='blob' AND length(identifier_namespace) BETWEEN 1 AND 4096
   AND typeof(opaque_id)='blob' AND length(opaque_id) BETWEEN 1 AND 4096
   AND typeof(arrival_ms)='integer' AND typeof(connection_ref)='blob' AND length(connection_ref)<=4096
   AND typeof(configuration_ref)='blob' AND length(configuration_ref) BETWEEN 1 AND 4096
   AND typeof(modifier_context_ref)='blob' AND length(modifier_context_ref) BETWEEN 1 AND 4096
   AND typeof(currency)='blob' AND length(currency) BETWEEN 1 AND 4096
   AND typeof(amount_length)='integer' AND amount_length BETWEEN 1 AND 262144
   AND typeof(amount_head)='blob' AND length(amount_head)=min(amount_length,512)
   AND typeof(amount_sha256)='blob' AND length(amount_sha256)=32)));
CREATE UNIQUE INDEX subathon_intake_hold_identity ON subathon_intake_holds(
  origin_provider,origin_account,identifier_namespace,opaque_id) WHERE reason=1;
CREATE INDEX subathon_intake_hold_budget ON subathon_intake_holds(installation,provider,account,stream) WHERE reason=1;
CREATE TABLE subathon_intake_payment_keys(
 origin_provider BLOB NOT NULL CHECK(typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096),
 origin_account BLOB NOT NULL CHECK(typeof(origin_account)='blob' AND length(origin_account) BETWEEN 1 AND 4096),
 payment_namespace BLOB NOT NULL CHECK(typeof(payment_namespace)='blob' AND length(payment_namespace) BETWEEN 1 AND 4096),
 payment_opaque_id BLOB NOT NULL CHECK(typeof(payment_opaque_id)='blob' AND length(payment_opaque_id) BETWEEN 1 AND 4096),
 receipt_id BLOB REFERENCES subathon_receipts(receipt_id),
 installation BLOB, provider BLOB, account BLOB, stream BLOB, intake_ref BLOB,
 PRIMARY KEY(origin_provider,origin_account,payment_namespace,payment_opaque_id),
 FOREIGN KEY(installation,provider,account,stream,intake_ref)
   REFERENCES subathon_intake_holds(installation,provider,account,stream,intake_ref),
 CHECK((typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'
   AND installation IS NULL AND provider IS NULL AND account IS NULL AND stream IS NULL AND intake_ref IS NULL) OR
  (receipt_id IS NULL AND installation IS NOT NULL AND provider IS NOT NULL AND account IS NOT NULL
   AND stream IS NOT NULL AND intake_ref IS NOT NULL)));
```

- Reason-0 rows carry no payment columns; their key is in the registry and on the receipt. A hold-side
  registry row may name only a reason-1 hold. The writer enforces this, since SQL cannot express it
  across tables.
- Every read names its index with `INDEXED BY` and uses `LIMIT`. A registry probe, an overflow identity
  probe (`subathon_intake_hold_identity`) and a receipt identity probe (the receipts' unique identity
  index) each read at most 1 row. A budget count reads at most 257 rows per stream and 1025 per
  installation (`subathon_intake_hold_budget`, as `sqlite_connector_intake.cpp:89–103`). No index is
  added on `subathon_receipts`.
- Row preservation: the step only adds objects. Every existing row, object and shipped statement stays
  byte-identical, and no `INSERT` or `UPDATE` runs (H10).
- Populated-upgrade examples for the rebind: (U1) a store at the predecessor head with support receipts
  sharing a reference upgrades with zero rows in both tables; (U2) after U1, a new support receipt
  repeating a pre-upgrade reference is not held and registers the key, and the next repeat is held;
  (U3) every reader in §5 passes its upgrade control at the new head.

## 5. Existing readers (first catalog review packet)

R1–R16 come from [credential-removal-sql-v1.md](credential-removal-sql-v1.md) l.206–221, and R17–R18
from [credential-removal-repin-v26.md](credential-removal-repin-v26.md) D8. A head-gated reader appends
the new exact head to its set, never as a range (`sqlite_successor_readers.hpp:8–13`). If #730's v26
merges first, its reader changes are this list's base.

| R | Reader | Gate on main | At the new head |
| --- | --- | --- | --- |
| R1 | `SqliteWriter::open` → `inspect_writer_catalog` | Sealed v22, v23 and list entries | New entry verified; forged row → `catalog_mismatch`; one past the list → `unsupported_version` |
| R2 | Clock initial staging, `sqlite_application_bundle.cpp:92` | `verified_v22` exact | Unchanged: `invalid_statement`, no rows |
| R3 | Plan finds and bundle audit, `sqlite_application_plans.cpp:444–446, 474–476`, `sqlite_application_bundle_access.cpp:305–307` | `verified_v23`, `verified_v24` or `verified_rules007` | The exact set gains the new head |
| R4 | `SqliteMigrationRunner::enqueue` | Caller manifests above v22 refused | Unchanged refusals |
| R5 | Clock pre-open probe and guarded clock advance | `clock_predecessor_version` 21 | Unchanged: `unsupported_version` |
| R6 | `inspect_v22_pre_open`, v23 donor inspection, `inspect_v23_pre_open` | Exact v22 or v23 manifests | Unchanged: `unsupported_version` |
| R7 | `SqliteRateOverrideUnit`, `sqlite_rate_overrides.cpp:639–640` | `routed_successor`, `rate_sync_relation` | Both gain the new head (the step keeps the relation) |
| R8–R13 | Modifier `sqlite_modifier_activations.cpp:253`, refund `sqlite_financial_catalog.hpp:47`, milestone `sqlite_milestone_detail.hpp:188`, interruption `sqlite_milestone_interruption.cpp:126`, terminal `sqlite_terminal_partition.hpp:25`, review `contribution_review_journal.hpp:57` | `routed_successor` | Through `routed_successor`, as at the predecessor |
| R14 | API host start | v10 manifest exactly current | Unchanged refusal |
| R15–R16 | Credential repositories; account sessions and permission graph | None | Unchanged results and bytes |
| R17 | RULES-007 host, `rule_chain_host.cpp:638` | `verified_rules007` and RULES-007 step last | Set gains the new head; "last" accepts the new tail (as #730 D15–D17) |
| R18 | Clock follow, `sqlite_clock_follow.cpp:227` | `routed_successor` | Through `routed_successor` |
| — | Manifest readers `sqlite_contributions.cpp:483`, `contribution_review.cpp:135–157`, `contribution_review_journal.hpp:50–51` | Base-step expected schema | Unchanged; control proves extra objects are tolerated |
| — | Direct SQL readers of receipt and intake tables (`sqlite_receipts.cpp`, `sqlite_connector_intake*.cpp`, `connector_intake_{live,history,start}.cpp`, `reference_intake.cpp`, `sqlite_reference_capture.cpp`, `sqlite_financial_refunds.cpp`) | Per their manifests | Unchanged SQL; one control each |

## 6. Examples

All values are synthetic. O is origin `("synthetic", "acct-1")`, O′ is `("synthetic", "acct-2")`, ns is
`synthetic.transaction`; A–F, B, H and X are distinct receipt identities in O, G an overflow identity.
Inputs are individual support unless stated. "Credit 0" means no plan, effect or job row; "hold r"
names `IntakeResult::hold`. Every token in O1–O8 and C1–C4 is grammatical (exact-decimal-v1 l.46).

| # | Given | Input | Expected | Source |
| --- | --- | --- | --- | --- |
| R1 | empty | A, ref (ns,"tx-1") | `created`; ordinary path; registry row → A; no hold row | l.131–134 |
| R2 | R1 | B, ref (ns,"tx-1") | `held`, hold r repeated; B has its own receipt ID and CID, review pending; credit 0; A unchanged | 369.3, H3 |
| R3 | R1 | as R2, other reported provider label | same as R2 | 369.3 |
| R4 | R2 | B again, identical facts, new arrival | `exact_replay`, hold r repeated; one hold row; one more `retry` attempt | H9, receipt-intake-v1 |
| R5 | R1 | A again, identical facts | `retry`; no hold | H2 |
| R6 | R1 | A with ref (ns,"tx-2") | `conflict` attempt; no hold; registry unchanged | H2 |
| R7 | R1 | C in O′, ref (ns,"tx-1") | not held; registers its own key | 369.3, l.117 |
| R8 | R1 | D ref (ns′,"tx-1"); E ref (ns,"TX-1") | neither held | H1 |
| R9 | R1 | F, no ref | not held; no registry row | H1 |
| R10 | R1, catch-up `automatic` | as R2 | as R2; review pending | l.508 |
| R11 | R2 | a third support receipt, ref (ns,"tx-1") | held, like R2 | H3 |
| R12 | R1 | history-page support item, ref (ns,"tx-1") | held, like R2 | l.510 |
| R13 | R1 | confirmation X, ref (ns,"tx-1") | not held; existing confirmation path; registry unchanged | 882.1 Q1, l.129 |
| R13b | empty | confirmation X ref (ns,"tx-1"), then support A same ref | X → `pending_original` (`connector_intake_live.cpp:527–530`), no registry row; A → not held, registry → A | 882.1 Q1, l.129 |
| R14 | R1 | R2 with a `before_commit` veto | no receipt, hold or registry change; a retry gives R2 | l.131–137 |
| R15 | R2 | authorized reviewer accepts B through `ContributionReview` | preview shows `review_pending`; ordinary accept outcome | H9, l.216–225 |
| R16 | A carries verified activity V | B, same ref, same activity V | `held`, hold r repeated; B links under the activity rule, no new CID; credit 0 | H3, `contribution_evidence.hpp:12` |
| O1 | empty | `AmountOverflow` G, 600-byte token (`1` + 599 zeros), ref (ns,"tx-9") | `held`, hold r overflow; length 600, head = bytes 1–512, SHA-256 of all 600; registry → G; no receipt; credit 0 | l.150, H5 |
| O2 | empty | `Item`, 300-digit amount `1` + 299 zeros | held; head = whole token | exact-decimal-v1 l.59–64 |
| O3 | empty | `Item`, amount `1e257` | held | exact-decimal-v1 l.59–64 |
| O4 | O1 | G again, same values, **new arrival** | `exact_replay`, hold r overflow; one row; first arrival kept | H6 |
| O5 | O1 | G with another overflowing amount | `conflict`; no write | H6 |
| O6 | O1 | `Item` with G's identity, amount `4.2` | `conflict`; no receipt | H6 |
| O7 | O1 | H, amount `4.2`, ref (ns,"tx-9") | held, hold r repeated | 882.1 Q2, H3 |
| O8 | empty | 262144-byte token (`1` + 262143 zeros) | held; head 512 bytes | H7 |
| O9 | empty | `Item`, amount `1.2.3` | `invalid_input`; no row | H4 step 2 |
| O9b | empty | `AmountOverflow`, 600-byte token `1.2.3` + 595 zeros | `invalid_input`; no row | H4 step 2, exact-decimal-v1 l.46 |
| O10 | empty | parseable amount, rate missing | no hold; contribution `missing_rate` | l.319, H8 |
| O11 | empty | O1 with a `before_commit` veto | no row; a retry gives O1 | H5 |
| O12 | empty | G's identity outside the selection's scope | `wrong_scope`; no write | H4 |
| O13 | empty | G under key k1, then G's identity under key k2 | k2 → `conflict`; no write | H6 |
| O14 | empty | overflowing amount on a confirmation `Item`; on an aggregate `Item` | `invalid_input`; no write | H4 step 4 |
| O15 | A received | `Item` with A's identity, overflowing amount | `conflict`; no write, no attempt | H4 step 5 |
| C1 | 256 overflow rows in the stream | another overflow | `quarantine_full`; no write | H7, 882.1 Q6 |
| C2 | 1024 rows in the installation, < 256 in this stream | another overflow | `quarantine_full`; no write | H7 |
| C3 | empty | 262145-byte token | `limit_exceeded`; no write | H7 |
| C4 | empty | 512-byte token `1` + 511 zeros (512 digits over the 256 limit); 513-byte token `1` + 512 zeros | both held; head = all 512 bytes, then the first 512 of 513 with length 513 | H5 |
| U1–U3 | see §4 | | | H10 |
