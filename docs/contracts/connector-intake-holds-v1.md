# Connector intake review holds — revision 1

Task: API-882 ([#882](https://github.com/Kernol12/subathon-bot-ai/issues/882)). Tier A (writer and storage).
Authority: [specification v0.45](../specification.md) §§3.2–3.5, 14, 18; advisor 369.3, 369.6, 369.25 (#369),
882.1–882.12 and owner item I (#882); [receipt intake revision 1](receipt-intake-v1.md); [exact decimal](exact-decimal-v1.md).
Status: contract stage; fixes R882C-1 to -41 (R882C-37: lane half only, the cut half awaits owner item I2), Codex V882C-1 to -11, order lists (882.4–882.9) in the [order file](connector-intake-holds-v1-order.md). Planned; nothing authored or verified.

## 1. Boundary

Connector intake owns one typed, retained hold for two reasons (369.6), neither of which credits, merges by payment reference or truncates
silently. `repeated_payment_reference`: a later, distinct *support* receipt repeats an exact payment reference that an earlier support intake
in the same `ReceiptOrigin` registered (369.3, 882.1 Q1–Q2). `numeric_overflow`: an identified support input's exact amount exceeds the
supported representation (spec l.150: "Numerical overflow holds the affected input for review without applying its effects"; l.639: "hold
overflowing input for review without effects").

Out of scope: (a) resolving a hold (accept, reject, manual valuation) and showing its reason in review: follow-up
[#1132](https://github.com/Kernol12/subathon-bot-ai/issues/1132) (882.1 Q3, 882.2 point 2). This task *retains* the hold, the holding part of
l.150; a held creation-eligible receipt can be decided via its pending contribution (H3), overflow holds have none and wait for #1132;
audit-only support is never held (H3). (b) Overflow of a final credited effect (`core::round_effect_units`): [application holds](sqlite-application-holds-v1.md). (c) The
production StreamElements `HoldOwner` wiring (`streamelements_astro.hpp:71–76`):
[#371](https://github.com/Kernol12/subathon-bot-ai/issues/371), the first consumer (882.1 Q5), mapping `submit` to `Item`, `retain_overflow`
to `AmountOverflow`, `held` to `Status::held`. (d) Step number, prefix, digest and budget (240.11): #882 joins the migration order after #240
(882.1 Q0); a numbered rebind assigns them before the tests stage, and no tests or tracked SQL come before it.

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

`sqlite_connector_intake.hpp`: `ManagedInput` gains a last member `ManagedKind kind`; `ManagedKind` wraps `{support, confirmation,
readback_only}` and has no default constructor, so an omitted `kind` does not compile (never a silent `support`). Each construction's source:

- `receipt_unit`, `connector_intake_live.cpp:470` (live and history items, creates receipts): `Item::kind`.
- `recovery::admit`'s caller (creates a receipt only on `missing`, `sqlite_connector_intake_receipt.cpp:616–617`, when no retained closure
  exists): the kind of the same observation it classified into `admission`, never a retained `recovery::Closure` or ARD1 detail (admission
  only, ambiguous for `audit_only`). A caller without that observation does not admit through recovery; storage never infers `kind`.
- Rebuild sites `read_entry` (`connector_intake_live.cpp:274–284`) and the start attestation (`connector_intake_start.cpp:969–977`):
  `readback_only`. Their input reaches only `read_attempt`, `evidence_unit`, `select_evidence`, `stage_intake_disposition` and `Inspect`, none
  of which creates a receipt, so the registry never consults their kind.

`admit_managed` and `recovery::admit` first, before scope, fence and replay, refuse `readback_only`, `confirmation_only` with `support`, and
`creation_eligible_verified_support` with `confirmation` as `conflict`, no write. Requirement on `OwnerInputs::capture`
(`connector_intake.hpp:197`): for an `Item` whose amount overflows (H4), it returns the arrival without valuing the amount or throwing. Both
reasons return the existing `IntakeStatus::held`; other statuses keep their meaning.

## 3. Writer rules

**H1 — key.** `(origin.provider, origin.source_account, payment.identifier_namespace, payment.opaque_id)`, byte for byte
(receipt-intake-v1 "Identity, facts and attempts"), from *original* facts; never the reported provider label (369.3).

**H2 — support only.** Only support observations (`kind == support`) are checked, held or registered, never confirmations (882.1 Q1; spec
l.129: "Payment confirmation links to the original contribution and must not create a second credit";
[receipt-intake-v1](receipt-intake-v1.md) l.50: "A received event and a confirmation event may share payment evidence but have distinct
receipt IDs", `SharedPayment…` l.136). Only a *created* receipt is checked; retry and conflict attempts keep receipt-intake-v1 ("Existing
same-receipt retry/conflict behavior applies").

**H3 — registry and atomic hold.** `subathon_intake_payment_keys` holds one row per key: the first support intake carrying it after the step,
a created receipt that is not audit-only or an overflow hold (882.1 Q2). Support is told from confirmation by `kind` at write time, never from
`subathon_receipts` (no kind there). Audit-only support (`ManagedInput::admission == audit_only`, on every route, including the
proof-guard demotion at `connector_intake_live.cpp:446–461`) skips H3 entirely: no registry probe, registry row or reason-0 hold row
(owner item I, R882C-36 (b)); its reference neither holds a later receipt nor is held (R17, R18).

- A created support receipt with a reference, unless audit-only, probes the registry by primary key (≤1 row): no row → insert the key row
  naming it; a row → insert the reason-0 hold row, registry unchanged. Probe, insert and receipt commit in one writer transaction; on a hold, `review = pending`
  precedes capture retention.
- B, a held receipt, keeps its own receipt ID. Creation-eligible without an anchored verified activity, it runs the units of any
  review-pending contribution whatever the catch-up mode: evidence creates its own contribution with review pending; capture retains its
  initial plan (spec l.135: "construct an inspectable plan"; l.140: "Arrival-time rules and modifiers govern pending contributions");
  `review_pending` blocks dispatch (`connector_intake_live.cpp:621–622, 774–786`), so no application, applied effect or job follows (l.508:
  "Automatic application still requires sufficient payment evidence, valuation, and duplicate checks"). The units, including a resumed
  `Phase::capture`, keep their statuses (`pending_review`, or `exact_replay` for a retained plan) with `hold` set; evidence never returns
  `held`, or capture would be skipped (`:774–777`). Only the owner chain's final result reports `held`: after capture in place of
  `pending_review` (R2), or after evidence in place of `linked` (R16; no capture runs). A `duplicate` replay stays `exact_replay` with `hold`
  set. Review (R15) decides B against the retained plan. The hold never links by payment reference: with an anchored activity the existing
  rule applies (`contribution_evidence.hpp:96`, `:114`: link or duplicate, no new contribution or credit) and B still gets the hold row.
  Audit-only support keeps today's no-contribution result and gets no hold row (above).

**H4 — overflow classification.** Steps 1–5 classify `AmountOverflow` and an `Item` with `facts.money`; their place among the other checks is
list A of the [order file](connector-intake-holds-v1-order.md). No refusal writes. An `Item`'s arrival is `inputs.capture(item).arrival` (as
`quarantine_live`, `connector_intake_live.cpp:884–886`; §2).

1. More than 262144 bytes → `limit_exceeded`.
2. Over 512 bytes only: the owner checks the exact-decimal-v1 l.46 grammar `-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?` over every byte →
   `invalid_input` on failure, because `parse_decimal` refuses over 512 bytes before checking syntax (exact-decimal-v1 l.82). Tokens of 512
   bytes or fewer go to `parse_decimal` as today. *Deviation:* an `Item` with a malformed amount over 512 bytes, today a receipt, is now
   `invalid_input` (O9b).
3. Within the exact-decimal-v1 l.61–63 limits (512 bytes, 256 digits, exponent 256), or `invalid_argument` from a token of 512 bytes or fewer,
   there is no overflow. An `Item` continues on the ordinary path unchanged; an `AmountOverflow` is `invalid_input`.
4. Only creation-eligible individual support and an `AmountOverflow` on a primary, non-aggregate lane get here; order list A.4 routes
   confirmation, aggregate, non-primary items as shipped (H2) and refuses an `AmountOverflow` on any other lane with no write.
5. A receipt already exists for the identity (receipts' unique identity index, ≤1 row). Under the receipt's own intake key, order list A.2b
   applies: a byte-identical input replays its original outcome (P9), any other `Item` is `conflict` with no attempt or write (P10), as today
   (`connector_intake_live.cpp:430–445`). Under another key an `Item` takes the ordinary receipt path (a re-delivery there replays, O15c): a
   `conflict` attempt with the complete observation (receipt-intake-v1 ConflictRetains l.138) within `item_limit` 32768 and `document_limit`
   16384 (`sqlite_connector_intake_private.hpp:11–12`), else `ManagedStatus::intake_limit` (`sqlite_connector_intake_receipt.cpp:578–580`),
   reported as `limit_exceeded` (`connector_intake_live.cpp:208–209`); it settles observed only, never valued (`:504–516`). An
   `AmountOverflow` is `conflict`, no write. *Deviation:* it lacks normalized facts or capture for an attempt.

**H5 — overflow row.** One row only: no receipt, contribution, plan, effect or job (l.150). It retains the identity, payment reference,
currency, first arrival, `amount_length` (byte count), `amount_sha256` (all bytes) and `amount_head`, the first `min(amount_length, 512)`
bytes, a *storage bound*; `amount_length > 512` marks a prefix, and length and digest keep the value identifiable (l.150 "Never silently
truncate values"). An unregistered payment key is registered (H3).

**H6 — key ownership and idempotence.** An intake key (scope plus `intake_ref`) has one owner, an intake entry (receipt or quarantine; a
reason-0 row shares its receipt's key) or a reason-1 hold. Principle: every writer that inserts into `subathon_intake_entries`, and every
bound-key read used for routing, probes `subathon_intake_holds` for a reason-1 row at the key (primary key) and, for an identified input, for
the identity (`subathon_intake_hold_identity`), each at most 1 row, inside the writer transaction; an overflow probes
`subathon_intake_entries` the same way. The second arrival is `conflict`, no write (P1–P8). The only inserts (`git grep`) and their call
sites: (1) `stage_entry` (`sqlite_connector_intake_receipt.cpp:380`) in `admit_managed_impl`, for `admit_managed` (`receipt_unit`, live and
history) and `recovery::admit`'s `missing` branch (`:616–617`); (2) the quarantine insert (`sqlite_connector_intake.cpp:238`) behind `prepare`
(`:139`), for `stage_quarantine` (`:224`; `quarantine_live`, history `connector_intake_history.cpp:561`), `preflight_quarantine` (`:178`) and
`detail::preflight_page_quarantines` (`:187`), each as `QuarantineStatus::conflict`. The UPDATEs (`sqlite_connector_intake.cpp:278`,
`sqlite_connector_intake_receipt.cpp:929`) only change existing rows. Routing: `run_item`'s bound-key read (`connector_intake_live.cpp:942`)
probes in the same read; at a reason-1 key an overflowing `Item` takes the overflow path (replay or conflict below) and any other item ends
`conflict`, no write, before the cut and unbound routes (`:1008–1031`). Its place in every writer's order is fixed by lists A–C of the [order
file](connector-intake-holds-v1-order.md): an occupied key is `conflict` before any document limit (P6–P8). Overflow replay compares identity,
payment reference, currency, `amount_length` and `amount_sha256`, never arrival (receipt-intake-v1 Reconnect, l.125–140, l.40–60): same key
and equal values → `exact_replay` whatever the arrival, keeping the first arrival (holds have no attempt rows). Same key with another identity
or a differing compared value, the same identity under another key (unique index), or an ordinary delivery of an overflow-held identity →
`conflict`, no write.

**H7 — refusal caps (369.25, 882.1 Q6).** At their place in the order lists; each fails closed: refused, unaccepted, no row, receipt or credit.

| Cap | Bound | Over the cap |
| --- | --- | --- |
| Overflow holds per stream scope | 256 rows | `quarantine_full` |
| Overflow holds per installation | 1024 rows | `quarantine_full` |
| Raw amount | 262144 bytes | `limit_exceeded` (H4 step 1) |

The 512-byte head is a storage bound (H5), not a cap. Reason-0 rows (one per held receipt) are bounded by receipt intake; every reason-1 field is length-bounded (§4).

**H8 — missing rate.** A parseable amount without a rate is no overflow; it stays `missing_rate` (spec l.319: "Missing currency rate: hold contribution for review or manual valuation").

**H9 — results.** `IntakeResult::hold` is set on every result (unit, chain or `Inspect`) whose receipt has a reason-0 row (lookup by
`receipt_id`) or whose key has a reason-1 row, except `denied` and `stale`; otherwise empty, also for today's other `held` results
(audit-only, policy guard, quarantine). `Inspect { key }`, after its authority and fence checks (`connector_intake_live.cpp:1061–1068`),
probes `subathon_intake_holds` first, in place of the `read_entry` at `:1069`: a reason-1 row returns `held`, `hold = numeric_overflow`, no
attempt, contribution or projection; otherwise today's entry result. B's `ContributionReview` preview shows `review_pending`; the reason in
review is #1132 (882.2 point 2). The hold probe runs only after the path's authorization and fence checks pass, so no hold reaches an
unauthorized reader; a later `run_phase` unit at a reason-1 key keeps today's `stale` (`connector_intake_live.cpp:656–658`) without `hold`.

**H10 — upgrade, no retroactive hold.** The step adds empty tables and indexes only; no existing receipt is held or registered. The first
support receipt with a key after the upgrade registers it; later repeats are held (882.1 Q4, 882.2 point 1; U2).

## 4. Additive SQL design (no version number)

```sql
CREATE TABLE subathon_intake_holds(
 installation BLOB NOT NULL, provider BLOB NOT NULL, account BLOB NOT NULL, stream BLOB NOT NULL,
 intake_ref BLOB NOT NULL CHECK(typeof(intake_ref)='blob' AND length(intake_ref) BETWEEN 1 AND 4096),
 reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)),
 receipt_id BLOB REFERENCES subathon_receipts(receipt_id),
 origin_provider BLOB, origin_account BLOB, identifier_namespace BLOB, opaque_id BLOB, payment_namespace BLOB, payment_opaque_id BLOB,
 arrival_ms INTEGER, connection_ref BLOB,
 configuration_ref BLOB REFERENCES subathon_retained_configurations(reference), modifier_context_ref BLOB REFERENCES subathon_retained_contexts(reference),
 currency BLOB, amount_length INTEGER, amount_head BLOB, amount_sha256 BLOB,
 PRIMARY KEY(installation,provider,account,stream,intake_ref), UNIQUE(receipt_id),
 FOREIGN KEY(installation,provider,account,stream) REFERENCES subathon_intake_sources(installation,provider,account,stream),
 CHECK((payment_namespace IS NULL AND payment_opaque_id IS NULL) OR
  (typeof(payment_namespace)='blob' AND length(payment_namespace) BETWEEN 1 AND 4096 AND
   typeof(payment_opaque_id)='blob' AND length(payment_opaque_id) BETWEEN 1 AND 4096)),
 CHECK((reason=0 AND typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'
   AND origin_provider IS NULL AND origin_account IS NULL AND identifier_namespace IS NULL AND opaque_id IS NULL AND payment_namespace IS NULL
   AND arrival_ms IS NULL AND connection_ref IS NULL AND configuration_ref IS NULL AND modifier_context_ref IS NULL AND currency IS NULL
   AND amount_length IS NULL AND amount_head IS NULL AND amount_sha256 IS NULL) OR
  (reason=1 AND receipt_id IS NULL
   AND typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096 AND typeof(origin_account)='blob'
   AND length(origin_account) BETWEEN 1 AND 4096 AND typeof(identifier_namespace)='blob'
   AND length(identifier_namespace) BETWEEN 1 AND 4096 AND typeof(opaque_id)='blob' AND length(opaque_id) BETWEEN 1 AND 4096
   AND typeof(arrival_ms)='integer' AND typeof(connection_ref)='blob' AND length(connection_ref)<=4096
   AND typeof(configuration_ref)='blob' AND length(configuration_ref) BETWEEN 1 AND 4096 AND typeof(modifier_context_ref)='blob'
   AND length(modifier_context_ref) BETWEEN 1 AND 4096 AND typeof(currency)='blob' AND length(currency) BETWEEN 1 AND 4096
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
  (receipt_id IS NULL AND installation IS NOT NULL AND provider IS NOT NULL AND account IS NOT NULL AND stream IS NOT NULL AND intake_ref IS NOT NULL)));
```

- Reason-0 rows carry no payment columns; their key is in the registry and on the receipt. A hold-side registry row may name only a reason-1
  hold; the writer enforces this (SQL cannot, across tables).
- Every read names its index (`INDEXED BY`) with `LIMIT`. At most 1 row each: registry probe; overflow identity probe
  (`subathon_intake_hold_identity`); receipt identity probe (receipts' unique index); reason-0 lookup by `receipt_id` (`UNIQUE(receipt_id)`);
  H6 and H9 key probes of `subathon_intake_entries` and `subathon_intake_holds` (primary keys). A budget count reads at most 257 rows per
  stream and 1025 per installation (`subathon_intake_hold_budget`, as `sqlite_connector_intake.cpp:89–103`). No receipts index.
- Row preservation: the step only adds objects; existing rows, objects and shipped statements stay byte-identical; no `INSERT` or `UPDATE`
  runs (H10). Upgrade examples: U1 (a store with support receipts sharing a reference upgrades with zero rows in both tables), U2 (§6), U3
  (every §5 reader passes its upgrade control at the new head).

## 5. Existing readers (first catalog review packet)

R1–R16: [credential-removal-sql-v1.md](credential-removal-sql-v1.md) l.206–221; R17–R18: [repin-v26](credential-removal-repin-v26.md) D8. A head-gated
reader appends the exact new head, never a range (`sqlite_successor_readers.hpp:8–13`); #730's v26, if first, is the base.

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

Synthetic. O = `("synthetic", "acct-1")`, O′ = `("synthetic", "acct-2")`, ns = `synthetic.transaction`; A–F, B, H, P, X: distinct receipt
identities in O, each first received under its own key (kA, kB, …); G: an overflow identity; individual support on a primary, non-aggregate
live lane unless stated. "Credit 0": no
application operation, applied effect or job row (a review-pending contribution may retain its initial plan, H3); "hold r":
`IntakeResult::hold`; "own key"/"new key": the identity's first/another admissible key. O1–O8, C1–C4 tokens are grammatical (exact-decimal-v1
l.46). Results are intake statuses unless named attempts.

| # | Given | Input | Expected | Source |
| --- | --- | --- | --- | --- |
| R1 | empty | A, ref (ns,"tx-1") | receipt `committed`, then the ordinary chain and its final status; registry row → A; no hold row | l.131–134 |
| R2 | R1 | B, ref (ns,"tx-1") | `held`, hold r repeated; B has its own receipt ID and CID, review pending, initial plan retained; credit 0; A unchanged | 369.3, H3 |
| R3 | R1 | as R2, other reported provider label | same as R2 | 369.3 |
| R4 | R2 | B again under its own key, identical facts, new arrival | `exact_replay`, hold r repeated; retained attempt returned, no new attempt (`connector_intake_live.cpp:430–445`) | H6, H9 |
| R4b | R2 | B's identity and facts under a new key | `retry` attempt added; `exact_replay`, hold r repeated; still one hold row | H2, H9, receipt-intake-v1 |
| R5 | R1 | A again, identical facts: own key; new key | own key: `exact_replay`, no new attempt; new key: `retry` attempt, `exact_replay`; no hold | H2 |
| R6 | R1 | A with ref (ns,"tx-2"): own key; new key | own key: `conflict`, no attempt; new key: `conflict` attempt, settles observed only, `conflict`; no hold; registry unchanged | H2, `:504–516` |
| R7 | R1 | C in O′, ref (ns,"tx-1") | not held; registers its own key | 369.3, l.117 |
| R8 | R1 | D ref (ns′,"tx-1"); E ref (ns,"TX-1") | neither held | H1 |
| R9 | R1 | F, no ref | not held; no registry row | H1 |
| R10 | R1, catch-up `automatic` | as R2 | as R2; review pending, nothing dispatched | l.508 |
| R11 | R2 | a third support receipt, ref (ns,"tx-1") | held, like R2 | H3 |
| R12 | R1 | history-page support item in a member slot (creation-eligible), ref (ns,"tx-1") | held, like R2 | l.510 |
| R13 | R1 | confirmation X, ref (ns,"tx-1") | not held; existing confirmation path; registry unchanged | 882.1 Q1, l.129 |
| R13b | empty | confirmation X with verified activity V, ref (ns,"tx-1"), then support A same ref | X → `pending_original` (`connector_intake_live.cpp:555–556`), no registry row; A → not held, registry → A | 882.1 Q1, l.129 |
| R14 | R1 | R2 with a `before_commit` veto | no receipt, hold or registry change; a retry gives R2 | l.131–137 |
| R15 | R2 | authorized reviewer accepts B through `ContributionReview` | preview shows `review_pending`; ordinary accept outcome against B's retained plan | H3, H9, l.216–225 |
| R16 | A carries verified activity V | B, same ref, same activity V | `held`, hold r repeated; B links under the activity rule, no new CID; credit 0 | H3, `contribution_evidence.hpp:96` |
| R17 | empty | audit-only support S (no verified activity, empty disjointness proof: `classify :194–195`), amount `4.2`, ref (ns,"tx-7"); then support A, ref (ns,"tx-7"), as R1 | S → audit-only receipt, `held` without hold r (`connector_intake_live.cpp:504–515`); no registry or hold row; A → as R1: not held, registry → A | H3, R882C-36 (b) |
| R18 | R1 | audit-only support S as in R17, ref (ns,"tx-1") | S → audit-only receipt, `held` without hold r; no hold row; registry → A unchanged | H3, H9, R882C-36 (b) |
| P1 | A received under key K | `AmountOverflow` G (other identity) under K | `conflict`; no write; `Inspect{K}` returns A's entry result | H6 |
| P2 | O1 (G under key K) | `Item` A (other identity) under K | `conflict`; no receipt, no write; `Inspect{K}` → `held`, hold r overflow | H6, H9 |
| P3 | P2's G held under K | fresh `recovery::admit` of identity A (`missing`) under K | `conflict`; no receipt, entry or write | H6 |
| P4 | P2's G held under K | history page with an unidentified item at K | quarantine preflight and stage → `QuarantineStatus::conflict`; nothing staged | H6 |
| P5 | O2 (`Item` G2 held under K) | identified live `Item` A under K before the cut; then G2's identical `Item` under K | A → `conflict`, not `baseline_only`, no write; G2 → `exact_replay`, hold r overflow | H6 |
| P6 | G held under K; A received under kA | live `Item` under K: A's identity, valid 600-byte overflowing amount, normalized document over 32768 bytes | `conflict`, not `limit_exceeded`; no receipt, attempt, hold or registry change | H6, order list A |
| P7 | O1 (G under key K) | fresh `recovery::admit` of identity A under K with a normalized document over 32768 bytes | `conflict`, not `intake_limit`; no receipt, entry or write | H6, order list B |
| P8 | O1 (G under key K) | `stage_quarantine` of an unidentified item at K whose charged size exceeds the 32768-byte limit | `QuarantineStatus::conflict`, not `intake_limit`; nothing staged | H6, order list C |
| P9 | pre-upgrade receipt A at kA from an `Item` with a grammatical overflowing amount | the same `Item` at kA after the upgrade, byte-identical; A's chain had completed | own-key replay: `exact_replay` with A's original attempt; no new attempt, hold row or registry row | order list A.2b, H10 |
| P10 | P9's A at kA | an `Item` at kA differing from A's retained input | `conflict`; no attempt, receipt, hold or registry change | order list A.2b |
| P11 | O1 (G under key K) | history-page `Item` with G's identity, amount `4.2`, at free key J | `conflict`; no receipt, credit or hold change | H6, order list A.3 |
| P12 | O1 (G under key K) | fresh `recovery::admit` of G's identity, amount `4.2`, at free key J | `conflict`; no receipt, entry, credit or hold change | H6, order list B.3 |
| P13 | pre-upgrade receipt M at kM from an `Item` whose amount is a malformed 600-byte token (`1.2.3` + 595 zeros) | the same `Item` at kM after the upgrade, byte-identical; M's chain had completed | M's original outcome (`exact_replay`, retained attempt), not `invalid_input`; no new attempt, hold, registry row or other write | order list A.2b, 882.7 |
| O1 | empty | `AmountOverflow` G, 600-byte token (`1` + 599 zeros), ref (ns,"tx-9") | `held`, hold r overflow; length 600, head = bytes 1–512, SHA-256 of all 600; registry → G; no receipt; credit 0 | l.150, H5 |
| O2 | empty | `Item`, 300-digit amount `1` + 299 zeros | held; head = whole token | exact-decimal-v1 l.61–63 |
| O3 | empty | `Item`, amount `1e257` | held | exact-decimal-v1 l.61–63 |
| O4 | O1 | G again, same values, **new arrival** | `exact_replay`, hold r overflow; one row; first arrival kept | H6 |
| O5 | O1 | G with another overflowing amount | `conflict`; no write | H6 |
| O6 | O1 (G under key K) | live `Item` with G's identity, amount `4.2`, under free key J | `conflict`, not through the cut (`baseline_only`); no receipt, credit or hold change | H6, order list A.3 |
| O7 | O1 | H, amount `4.2`, ref (ns,"tx-9") | held, hold r repeated | 882.1 Q2, H3 |
| O8 | empty | 262144-byte token (`1` + 262143 zeros) | held; head 512 bytes | H7 |
| O9 | empty | `Item`, amount `1.2.3` (5 bytes) | no overflow; ordinary path unchanged from today; no hold row | H4 steps 2–3 |
| O9b | empty | `AmountOverflow`, and an `Item`, each with 600-byte token `1.2.3` + 595 zeros | each `invalid_input`; no row, no receipt | H4 step 2, exact-decimal-v1 l.46 |
| O10 | empty | parseable amount, rate missing | no hold; contribution `missing_rate` | l.319, H8 |
| O11 | empty | O1 with a `before_commit` veto | no row; a retry gives O1 | H5 |
| O12 | empty | G's identity outside the selection's scope; G with no lane at the head's policy revision | `wrong_scope`; `stale`; no write | order list A.1 |
| O13 | empty | G under key k1, then G's identity under key k2 | k2 → `conflict`; no write | H6 |
| O14a | primary or aggregate lane, cut C | confirmation `Item` before C, token T | `baseline_only` (unknown relation: `unproved`; no qualifier: `stale`); nothing written | order list A.4, `connector_intake_live.cpp:1026–1028` (`:1009–1011`) |
| O14b | activity V verified | confirmation `Item` with V, evidence `confirmed`, token T, after the cut or on a non-primary lane (live or history) | `linked` if V's original exists, else `pending_original`; receipt, attempt, entry (`committed`), AIC1 capture, contribution observation, disposition `evidence_committed`; if linked, the original's `payment_evidence` becomes confirmed; no registry row (H2), plan or application | `classify :181–182`; `connector_intake_live.cpp:543`, `:545`, `:550–551`, `:555–556`, `:778–779`; `contribution_evidence.cpp:63`, `:65–70`, `:76` |
| O14c | empty | confirmation `Item` without activity, token T, after the cut or on a non-primary lane | `held` without hold r; receipt, attempt, entry, capture, disposition `observed_only`; no registry row (H2) | `classify :182`; `connector_intake_live.cpp:504–515` |
| O14d | aggregate lane, after its cut | aggregate `Item` (`award_class "aggregate"`, metric and money), token T, ref (ns,"tx-8") | `baseline_only` with no earlier total, `unproved` with one; writes as O14c, `prior_total` only reads (`:481–482`); `aggregate_delta` empty (`parse_decimal` throws `std::length_error`, caught at `:709`); no registry or hold row (H3, audit-only) | `classify :183`; `connector_intake_live.cpp:686–711`, `:766–771` |
| O14e | live non-aggregate lane | aggregate `Item`, token T | `held` without hold r; nothing written | `connector_intake_live.cpp:997–999` |
| O14f | history page | aggregate `Item`, token T, ref (ns,"tx-8") | `held` without hold r; writes as O14c; no registry or hold row (H3, audit-only) | `classify :183` (`aggregate=false`, `connector_intake_history.cpp:593`); `connector_intake_live.cpp:504–515` |
| O14g | live non-primary, non-aggregate lane | individual support `Item`, token T, ref (ns,"tx-8") | `held` without hold r; writes as O14c; no registry or hold row (H3, audit-only); the cut is skipped (`:1008`) | `classify :183`; `connector_intake_live.cpp:504–515` |
| O14h | primary lane, cut C | `Item` with a non-individual award class other than `"aggregate"`, token T, ref (ns,"tx-8"): before C; after C | before C: as O14a; after C: `held` without hold r, writes as O14c, no registry or hold row (H3, audit-only) | `connector_intake_live.cpp:1026–1027`; `classify :183`; `:504–515` |
| O14i | aggregate lane; primary lane | non-individual award class other than `"aggregate"` on the aggregate lane; `"aggregate"` on the primary lane; token T | `held` without hold r; nothing written | `connector_intake_live.cpp:997–999` |
| O15 | A received under kA | `Item` with A's identity, 600-byte overflowing amount: new key kZ; own key kA | kZ: `conflict` attempt with the complete observation, settles observed only; kA: `conflict`, no attempt; no hold row | H4 step 5, receipt-intake-v1 l.138 |
| O15b | A received | `AmountOverflow` with A's identity | `conflict`; no write | H4 step 5 |
| O15c | O15's kZ attempt retained | the identical `Item` re-delivered under kZ | `exact_replay` with the retained attempt; no new attempt, hold or registry change (`connector_intake_live.cpp:430–445`) | order list A.2b |
| K1 | empty | `recovery::admit` (fresh), `audit_only`, kind `confirmation`, ref (ns,"tx-1"); then support A, same ref | receipt created, no registry row; A not held, registry → A | §2, H2 |
| K2 | empty | `admit_managed` and `recovery::admit`, each with `readback_only`; `confirmation_only` + `support`; `creation_eligible_verified_support` + `confirmation` | each `conflict`; no write | §2 |
| C1 | 256 overflow rows in the stream | another overflow | `quarantine_full`; no write | H7, 882.1 Q6 |
| C2 | 1024 rows in the installation, < 256 in this stream | another overflow | `quarantine_full`; no write | H7 |
| C3 | empty | 262145-byte token | `limit_exceeded`; no write | H7 |
| C4 | empty | 512-byte token `1` + 511 zeros (512 digits over the 256 limit); 513-byte token `1` + 512 zeros | both held; head = all 512 bytes, then the first 512 of 513 with length 513 | H5 |
| U2 | upgraded store (U1, §4) with pre-upgrade support receipt P, ref (ns,"tx-5") | new support A, ref (ns,"tx-5"); then support B, same ref | A not held, registry → A; B held | H10, 882.2 point 1 |

O14a–O14i (882.10, R882C-40) start from an empty store at a free key whose identity no overflow holds, with the authority, fence, lane and
profile gates passing. Token T is the valid overflowing `1` + 599 zeros (600 bytes); §2's `capture` returns the arrival without valuing it. No
row applies an effect: audit-only rows stop at `connector_intake_live.cpp:504–516`; `linked` and `pending_original` never reach `capture_unit`
(`:774–777`); `observe` creates no effects (`contribution_evidence.hpp:113`); `aggregate_delta` is set only by a successful `increase`. No row
truncates: T is stored whole (receipt bytes, AIC1 text, item encoding) and `parse_decimal` refuses whole. *Size proviso:* if T makes the AIC1
capture exceed 16384 bytes or `normalized` exceed 32768 bytes, every receipt-writing row instead ends `limit_exceeded`
(`sqlite_connector_intake_receipt.cpp:578–581`, reported at `connector_intake_live.cpp:208–209`) with no write. *O14b note:* a linked
confirmation promotes the original's evidence, which can later let the original's own chain credit the original's valid amount; T is never
read, as for any confirmation today (l.129). If the owner reads evidence promotion as an effect under l.150, O14b changes.
