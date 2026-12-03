# Connector intake review holds — revision 1

Task: API-882 ([#882](https://github.com/Kernol12/subathon-bot-ai/issues/882)). Tier A (writer and storage).
Authority: [specification v0.45](../specification.md) §§3.2–3.5, 14, 18; advisor 369.3, 369.6, 369.25 (#369),
882.1, 882.2 (#882); [receipt intake revision 1](receipt-intake-v1.md); [exact decimal](exact-decimal-v1.md).
Status: contract stage, fix rounds 1–2 (R882C-1 to -15). Planned; nothing authored, implemented or verified.

## 1. Boundary

Connector intake owns one typed, retained hold for two reasons (369.6), neither of which credits, merges
by payment reference or truncates silently. `repeated_payment_reference`: a later, distinct *support*
receipt repeats an exact payment reference that an earlier support intake in the same `ReceiptOrigin`
registered (369.3, 882.1 Q1–Q2). `numeric_overflow`: an identified support input's exact amount exceeds
the supported representation (spec l.150: "Numerical overflow holds the affected input for review without
applying its effects"; l.639: "hold overflowing input for review without effects").

Out of scope:

- Resolving a hold (accept, reject, manual valuation) and showing its reason in review: follow-up
  [#1132](https://github.com/Kernol12/subathon-bot-ai/issues/1132) (882.1 Q3, 882.2 point 2). This task
  *retains* the hold, the holding part of l.150. A held creation-eligible receipt can already be decided
  through its pending contribution (H3); audit-only and overflow holds have none and wait for #1132.
- Overflow of a final credited effect (`core::round_effect_units`): [application holds](sqlite-application-holds-v1.md).
- The production StreamElements `HoldOwner` wiring (`streamelements_astro.hpp:71–76`):
  [#371](https://github.com/Kernol12/subathon-bot-ai/issues/371), the first consumer (882.1 Q5). It maps
  `submit` to `Item`, `retain_overflow` to `AmountOverflow`, and `held` to `Status::held`.
- Step number, prefix, digest and budget (240.11): #882 joins the migration order after #240 (882.1 Q0);
  a numbered rebind assigns them before the tests stage, and no tests or tracked SQL come before it.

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

`sqlite_connector_intake.hpp`: `ManagedInput` gains a last member `ManagedKind kind`, where `ManagedKind`
wraps `{support, confirmation, readback_only}` and has no default constructor, so an omitted `kind` does
not compile (never a silent `support`). Each construction names its source:

- `receipt_unit`, `connector_intake_live.cpp:470` (live and history items, creates receipts): `Item::kind`.
- `recovery::admit`'s caller (creates a receipt only on `missing`, `sqlite_connector_intake_receipt.cpp:616–617`,
  when no retained closure exists): the kind of the same observation it classified into `admission`,
  never a retained `recovery::Closure` or ARD1 detail (admission only, ambiguous for `audit_only`). A
  caller without that observation does not admit through recovery; storage never infers `kind`.
- Rebuild sites `read_entry` (`connector_intake_live.cpp:274–284`) and the start attestation
  (`connector_intake_start.cpp:969–977`): `readback_only`. Their input reaches only `read_attempt`,
  `evidence_unit`, `select_evidence`, `stage_intake_disposition` and `Inspect`, none of which creates a
  receipt, so the registry never consults their kind.

`admit_managed` and `recovery::admit` first, before scope, fence and replay, refuse `readback_only`,
`confirmation_only` with `support`, and `creation_eligible_verified_support` with `confirmation` as
`conflict`, with no write. Requirement on
`OwnerInputs::capture` (`connector_intake.hpp:197`): for an `Item` whose amount overflows (H4), it returns
the arrival without valuing the amount and without throwing. Both reasons return the existing
`IntakeStatus::held`; every other status keeps its meaning.

## 3. Writer rules

**H1 — key.** `(origin.provider, origin.source_account, payment.identifier_namespace, payment.opaque_id)`,
compared byte for byte (receipt-intake-v1 "Identity, facts and attempts"), from the receipt's
*original* facts. The reported payment-provider label never enters it (369.3; for StreamElements it is
`Attempt.reported_provider`).

**H2 — support only.** Only support observations (`kind == support`) are checked, held or registered;
confirmations never are (882.1 Q1). Spec l.129: "Payment confirmation links to the original contribution
and must not create a second credit". [receipt-intake-v1](receipt-intake-v1.md) l.50: "A received event
and a confirmation event may share payment evidence but have distinct receipt IDs" (`SharedPayment…`,
l.136). The check runs only when the receipt writer *creates* a receipt (disposition `created`); retry and
conflict attempts keep the receipt-intake-v1 decisions ("Existing same-receipt retry/conflict behavior
applies").

**H3 — registry and atomic hold.** `subathon_intake_payment_keys` holds one row per key: the first
support intake carrying it after the step, a created receipt or an overflow hold (882.1 Q2). Support is
told from confirmation by `kind` at write time, never by reading `subathon_receipts` (no kind there).

- A created support receipt with a reference probes the registry by primary key (at most 1 row). With
  no row it inserts the key row naming this receipt. With a row it inserts the reason-0 hold row and
  leaves the registry unchanged. Probe, insert and receipt commit in one writer transaction; on a hold
  the captured conditions get `review = pending` before the capture is retained.
- B, a held receipt, keeps its own receipt ID. Creation-eligible without an already anchored verified
  activity, it becomes its own contribution with review pending whatever the catch-up mode; credit 0
  (spec l.508: "Automatic application still requires sufficient payment evidence, valuation, and
  duplicate checks"). The hold never links by payment reference: with an anchored activity the existing
  rule applies unchanged (`contribution_evidence.hpp:12`: link or duplicate, no new contribution or
  credit). Audit-only support keeps today's no-contribution result. Both still get the hold row.

**H4 — overflow classification.** Order for `AmountOverflow` and an `Item` with `facts.money`: scope
(`wrong_scope`) and source fence (`stale`) first, as for receipts; then steps 1–5; then H6 replay and
conflict; then retained-reference resolution (`conflict`); then the H7 caps; then the write. Each
refusal writes nothing. An `Item`'s arrival is `inputs.capture(item).arrival` (as `quarantine_live`,
`connector_intake_live.cpp:884–886`; §2).

1. More than 262144 bytes → `limit_exceeded`.
2. Over 512 bytes only: the owner checks the exact-decimal-v1 l.46 grammar
   `-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?` over every byte → `invalid_input` on failure, because
   `parse_decimal` refuses over 512 bytes before checking syntax (exact-decimal-v1 l.82). A token of 512
   bytes or fewer goes to `parse_decimal` as today, so today's handling of short tokens is unchanged.
   *Deviation:* an `Item` with a malformed amount over 512 bytes, which today creates a receipt, is now
   `invalid_input` (O9b).
3. Within the exact-decimal-v1 l.61–63 limits (512 bytes, 256 digits, exponent 256), or `invalid_argument`
   from a token of 512 bytes or fewer, there is no overflow. An `Item` continues on the ordinary path
   unchanged; an `AmountOverflow` is `invalid_input`.
4. An overflowing amount on a confirmation `Item` or an aggregate `Item` (`award_class != "individual"`)
   → `invalid_input` (H2). Only individual support takes the hold.
5. A receipt already exists for the identity (receipts' unique identity index, at most 1 row). Under the
   receipt's own intake key, `receipt_unit` reads the retained entry and returns `conflict` with no
   attempt or write, as today (`connector_intake_live.cpp:430–445`). Under another intake key an `Item`
   takes the ordinary receipt path, which records a `conflict` attempt with the complete observation
   (receipt-intake-v1 ConflictRetains, l.138) within the intake limits `item_limit` 32768 and
   `document_limit` 16384 (`sqlite_connector_intake_private.hpp:11–12`), or `limit_exceeded` as today; a
   conflict attempt settles as observed only and is never valued (`connector_intake_live.cpp:504–516`).
   An `AmountOverflow` is `conflict` with no write. *Deviation:* it carries no normalized facts or capture
   from which a receipt attempt could be built.

**H5 — overflow row.** One row and nothing else: no receipt, contribution, plan, effect or job (l.150).
It retains the identity, payment reference, currency and first arrival; `amount_length` (byte count) and
`amount_sha256` (over all bytes); and `amount_head`, the first `min(amount_length, 512)` bytes, a
*storage bound*. `amount_length > 512` marks the head as a prefix, and length and digest keep the whole
value identifiable (l.150 "Never silently truncate values"). An unregistered payment key is registered
by the overflow (H3).

**H6 — idempotence.** Replay equality compares identity, payment reference, currency, `amount_length`
and `amount_sha256`, never arrival (receipt-intake-v1 Reconnect row, l.125–140, and l.40–60). Same intake
key and equal values → `exact_replay` whatever the arrival; the row keeps its first arrival, and the
replay's is not retained (holds have no attempt rows). Same key with another identity or any differing
compared value, the same identity under another key (unique identity index), or an ordinary delivery of
an identity held for overflow → `conflict`, with no write and no receipt.

**H7 — refusal caps (369.25, 882.1 Q6).** Checked after replay and conflict. Each fails closed: the
input is refused and stays unaccepted, with no row, receipt or credit.

| Cap | Bound | Over the cap |
| --- | --- | --- |
| Overflow holds per stream scope | 256 rows | `quarantine_full` |
| Overflow holds per installation | 1024 rows | `quarantine_full` |
| Raw amount | 262144 bytes | `limit_exceeded` (H4 step 1) |

The 512-byte head is a storage bound (H5), not a cap. Reason-0 rows (one per held receipt) are bounded by receipt intake; every reason-1 field is length-bounded (§4).

**H8 — missing rate.** A parseable amount without a rate is no overflow: it stays the `missing_rate`
outcome (spec l.319: "Missing currency rate: hold contribution for review or manual valuation").

**H9 — results.** `IntakeResult::hold` is set exactly when one of the two hold reasons applies (on
`held`, the `exact_replay` of such an input, and `Inspect` of such a key), otherwise empty, including for
today's other `held` results (audit-only, policy guard, quarantine). `Inspect { key }` for an overflow
key returns `held`, `hold = numeric_overflow`, and no attempt, contribution or projection. B's
`ContributionReview` preview shows `review_pending`; showing the reason in review is #1132 (882.2 point 2).

**H10 — upgrade, no retroactive hold.** The step adds empty tables and indexes only. No existing receipt
is held or registered; the first support receipt with a key created after the upgrade registers it, and
later repeats are held. No release data exists yet (882.1 Q4, 882.2 point 1; pinned by U2).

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
   AND typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096 AND typeof(origin_account)='blob'
   AND length(origin_account) BETWEEN 1 AND 4096 AND typeof(identifier_namespace)='blob'
   AND length(identifier_namespace) BETWEEN 1 AND 4096 AND typeof(opaque_id)='blob' AND length(opaque_id) BETWEEN 1 AND 4096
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
  registry row may name only a reason-1 hold; the writer enforces this (SQL cannot, across tables).
- Every read names its index with `INDEXED BY` and uses `LIMIT`. A registry probe, an overflow identity
  probe (`subathon_intake_hold_identity`), a receipt identity probe (the receipts' unique identity
  index) and a reason-0 lookup by `receipt_id` (`UNIQUE(receipt_id)`) each read at most 1 row. A budget count reads at most 257 rows per stream and 1025 per
  installation (`subathon_intake_hold_budget`, as `sqlite_connector_intake.cpp:89–103`). No index is
  added on `subathon_receipts`.
- Row preservation: the step only adds objects; every existing row, object and shipped statement stays
  byte-identical, and no `INSERT` or `UPDATE` runs (H10). Upgrade examples: U1 (a store with support
  receipts sharing a reference upgrades with zero rows in both tables), U2 (§6), U3 (every §5 reader
  passes its upgrade control at the new head).

## 5. Existing readers (first catalog review packet)

R1–R16: [credential-removal-sql-v1.md](credential-removal-sql-v1.md) l.206–221; R17–R18: [repin-v26](credential-removal-repin-v26.md) D8.
A head-gated reader appends the new exact head, never a range (`sqlite_successor_readers.hpp:8–13`). If
#730's v26 merges first, its reader changes are this list's base.

| R | Reader | Gate on main | At the new head |
| --- | --- | --- | --- |
| R1 | `SqliteWriter::open` → `inspect_writer_catalog` | Sealed v22, v23 and list entries | New entry verified; forged row → `catalog_mismatch`; one past the list → `unsupported_version` |
| R2 | Clock initial staging, `sqlite_application_bundle.cpp:92` | `verified_v22` exact | Unchanged: `invalid_statement`, no rows |
| R3 | Plan finds and bundle audit, `sqlite_application_plans.cpp:444–446, 474–476`, `sqlite_application_bundle_access.cpp:305–307` | `verified_v23`, `verified_v24` or `verified_rules007` | The exact set gains the new head |
| R4–R6 | `SqliteMigrationRunner::enqueue`; clock pre-open probe and guarded advance; `inspect_v22_pre_open`, v23 donor inspection, `inspect_v23_pre_open` | Caller manifests above v22 refused; `clock_predecessor_version` 21; exact v22/v23 manifests | Unchanged refusals (`unsupported_version`, `invalid_manifest` as on main) |
| R7 | `SqliteRateOverrideUnit`, `sqlite_rate_overrides.cpp:639–640` | `routed_successor`, `rate_sync_relation` | Both gain the new head (the step keeps the relation) |
| R8–R13, R18 | Modifier `sqlite_modifier_activations.cpp:253`, refund `sqlite_financial_catalog.hpp:47`, milestone `sqlite_milestone_detail.hpp:188`, interruption `sqlite_milestone_interruption.cpp:126`, terminal `sqlite_terminal_partition.hpp:25`, review `contribution_review_journal.hpp:57`; R18 clock follow `sqlite_clock_follow.cpp:227` | `routed_successor` | Through `routed_successor`, as at the predecessor |
| R14–R16 | API host start; credential repositories; account sessions and permission graph | v10 manifest exactly current; none | Unchanged refusal, results and bytes |
| R17 | RULES-007 host, `rule_chain_host.cpp:638` | `verified_rules007` and RULES-007 step last | Set gains the new head; "last" accepts the new tail (as #730 D15–D17) |
| — | Manifest readers `sqlite_contributions.cpp:483`, `contribution_review.cpp:135–157`, `contribution_review_journal.hpp:50–51` | Base-step expected schema | Unchanged; control proves extra objects are tolerated |
| — | Direct SQL readers of receipt and intake tables (`sqlite_receipts.cpp`, `sqlite_connector_intake*.cpp`, `connector_intake_{live,history,start}.cpp`, `reference_intake.cpp`, `sqlite_reference_capture.cpp`, `sqlite_financial_refunds.cpp`) | Per their manifests | Unchanged SQL; one control each |

## 6. Examples

Synthetic values. O = `("synthetic", "acct-1")`, O′ = `("synthetic", "acct-2")`, ns = `synthetic.transaction`;
A–F, B, H, P, X: distinct receipt identities in O; G: an overflow identity; inputs individual support unless
stated. "Credit 0": no plan, effect or job row; "hold r": `IntakeResult::hold`. O1–O8, C1–C4 tokens are grammatical (exact-decimal-v1 l.46).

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
| R13b | empty | confirmation X with verified activity V, ref (ns,"tx-1"), then support A same ref | X → `pending_original` (`connector_intake_live.cpp:555–556`), no registry row; A → not held, registry → A | 882.1 Q1, l.129 |
| R14 | R1 | R2 with a `before_commit` veto | no receipt, hold or registry change; a retry gives R2 | l.131–137 |
| R15 | R2 | authorized reviewer accepts B through `ContributionReview` | preview shows `review_pending`; ordinary accept outcome | H9, l.216–225 |
| R16 | A carries verified activity V | B, same ref, same activity V | `held`, hold r repeated; B links under the activity rule, no new CID; credit 0 | H3, `contribution_evidence.hpp:12` |
| O1 | empty | `AmountOverflow` G, 600-byte token (`1` + 599 zeros), ref (ns,"tx-9") | `held`, hold r overflow; length 600, head = bytes 1–512, SHA-256 of all 600; registry → G; no receipt; credit 0 | l.150, H5 |
| O2 | empty | `Item`, 300-digit amount `1` + 299 zeros | held; head = whole token | exact-decimal-v1 l.61–63 |
| O3 | empty | `Item`, amount `1e257` | held | exact-decimal-v1 l.61–63 |
| O4 | O1 | G again, same values, **new arrival** | `exact_replay`, hold r overflow; one row; first arrival kept | H6 |
| O5 | O1 | G with another overflowing amount | `conflict`; no write | H6 |
| O6 | O1 | `Item` with G's identity, amount `4.2` | `conflict`; no receipt | H6 |
| O7 | O1 | H, amount `4.2`, ref (ns,"tx-9") | held, hold r repeated | 882.1 Q2, H3 |
| O8 | empty | 262144-byte token (`1` + 262143 zeros) | held; head 512 bytes | H7 |
| O9 | empty | `Item`, amount `1.2.3` (5 bytes) | no overflow; ordinary path unchanged from today; no hold row | H4 steps 2–3 |
| O9b | empty | `AmountOverflow`, and an `Item`, each with 600-byte token `1.2.3` + 595 zeros | each `invalid_input`; no row, no receipt | H4 step 2, exact-decimal-v1 l.46 |
| O10 | empty | parseable amount, rate missing | no hold; contribution `missing_rate` | l.319, H8 |
| O11 | empty | O1 with a `before_commit` veto | no row; a retry gives O1 | H5 |
| O12 | empty | G's identity outside the selection's scope | `wrong_scope`; no write | H4 |
| O13 | empty | G under key k1, then G's identity under key k2 | k2 → `conflict`; no write | H6 |
| O14 | empty | overflowing amount on a confirmation `Item`; on an aggregate `Item` | `invalid_input`; no write | H4 step 4 |
| O15 | A received under key kA | `Item` with A's identity under key kZ ≠ kA, 600-byte overflowing amount; same under kA | kZ: `conflict` attempt with the complete observation, settles observed only; kA: `conflict`, no attempt; no hold row | H4 step 5, receipt-intake-v1 l.138 |
| O15b | A received | `AmountOverflow` with A's identity | `conflict`; no write | H4 step 5 |
| K1 | empty | `recovery::admit` (fresh), `audit_only`, kind `confirmation`, ref (ns,"tx-1"); then support A, same ref | receipt created, no registry row; A not held, registry → A | §2, H2 |
| K2 | empty | `admit_managed` and `recovery::admit`, each with `readback_only`; `confirmation_only` + `support`; `creation_eligible_verified_support` + `confirmation` | each `conflict`; no write | §2 |
| C1 | 256 overflow rows in the stream | another overflow | `quarantine_full`; no write | H7, 882.1 Q6 |
| C2 | 1024 rows in the installation, < 256 in this stream | another overflow | `quarantine_full`; no write | H7 |
| C3 | empty | 262145-byte token | `limit_exceeded`; no write | H7 |
| C4 | empty | 512-byte token `1` + 511 zeros (512 digits over the 256 limit); 513-byte token `1` + 512 zeros | both held; head = all 512 bytes, then the first 512 of 513 with length 513 | H5 |
| U2 | upgraded store (U1, §4) with pre-upgrade support receipt P, ref (ns,"tx-5") | new support A, ref (ns,"tx-5"); then support B, same ref | A not held, registry → A; B held | H10, 882.2 point 1 |
