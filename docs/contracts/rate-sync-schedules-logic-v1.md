# RATES-005 rate synchronization and durable usage — draft r6

Issue #402, v0.45 §9 and FX-01/04/05. Reference: `b1c02b0d83e552e782b63189228a290a7524a2e3`.
Tier A for the single writer, eventual migration and concurrent admission/settlement.
Storage is unbound, after #609 v23 and the existing migration queue.

## Decisions 402.1–402.8

- **402.1–.2.** Provider, qualified route and base define the anchored generation. Coalesce elapsed slots on its grid. Only equivalent in-flight work can absorb a due slot.
- **402.3–.4.** Re-arm unprovable elapsed waits, hold unknown quota resets, and count possible sends conservatively. Warn at equality for qualified fetch/publication ages and retain usable valuation.
- **402.5.** Meter per adapter and retain immutable observations separately from effective rates. Downstream owners are [#404 fallback](https://github.com/Kernol12/subathon-bot-ai/issues/404), [#406 overrides/effective table](https://github.com/Kernol12/subathon-bot-ai/issues/406), [#408 historical display](https://github.com/Kernol12/subathon-bot-ai/issues/408) and [#553 retained valuation](https://github.com/Kernol12/subathon-bot-ai/issues/553).
- **402.6.** A committed unanchored success without qualified UTC arms one automatic intent at elapsed receipt + interval. Without a qualified tick, arm at the first qualified tick. Apply 402.3 across an unprovable epoch.
- **402.7.** Entering or correcting credentials on the same route creates one immediate recovery intent per recorded authorized change. Other gates still apply.
- **402.8.** Release a same-scope quota hold on qualified reset or a recorded authorized provider-facing key/account or documented plan/tier change, with no provider proof required for the configuration change. Either grants one attempt, with renewed exhaustion holding again. Different qualified scopes have independent gates. Retain prior holds across selection changes.

## Server boundary

Proposed public header `server/include/subathon/server/rate_sync.hpp`, namespace
`subathon::server::rate_sync`. C++20 declarations below define the logical API.
Refs are bounded opaque types distinct by tag (including IntentKey, AttemptRef,
EvidenceRef, WorkRef, Generation, Revision and Scope). Ms is signed int64
milliseconds. Optional facts mean unknown unless the type explicitly says otherwise.

```cpp
struct Tick { Epoch epoch; Ms ms; };
struct Clocks { std::optional<Ms> utc; std::optional<Tick> elapsed; };
enum class Operation { latest, historical_day, quota_usage };
enum class Origin { manual, activation, periodic, retry, dependent, recovery };
enum class Disposition { accepted, joined, replayed, pending, held, rejected, conflict };
enum class Reason { none, forbidden, stale_binding, invalid_selector, credentials,
                    access, route, cadence, quota, provider_wait, retry, busy,
                    clock_unknown, storage_unavailable, invalid_reply, transient };
enum class Dispatch { not_sent, sent, possibly_sent };
enum class History { unknown, never_succeeded, succeeded };
enum class Warning { unknown, no_fetch, clear, due };
struct Binding { InstallationRef installation; Provider provider; RouteRef route; Currency base;
                 std::optional<Scope> scope; Generation generation; ConfigurationRef configuration;
                 Revision selection; std::optional<Revision> credential; };
struct Selector { Operation operation; std::optional<Currency> base;
                  std::vector<Currency> quotes; std::optional<Day> date; };
struct Intent { IntentKey key; Binding binding; Selector selector; Origin origin; };
struct Decision { Disposition disposition; Reason reason; std::optional<AttemptRef> attempt;
                  std::optional<Ms> eligible_utc; };
struct Completion { AttemptRef attempt; EvidenceRef evidence; Dispatch dispatch; Clocks receipt; AdapterOutcome outcome; };
struct ConfigurationChange { IntentKey key; Binding expected; QualifiedConfiguration proposed; };
struct BasisAge { ObservationRef observation; std::optional<Ms> publication_age;
                  Warning publication; std::optional<Day> rate_date; Warning date_warning; };
struct Counts { std::optional<uint64_t> http, metered, uncertain_http; };
struct Usage { Counts total, since_sample; std::optional<ProviderSample> sample;
               std::optional<Ms> sample_age, reset_utc; Reason latest_sample_status;
               std::optional<uint64_t> reference_allowance; };
struct View { std::optional<CacheHead> cache; History history; std::optional<Ms> fetch_utc, fetch_age;
              Warning fetch_warning; std::vector<BasisAge> basis;
              std::optional<Ms> nominal_utc, eligible_utc, provider_min_interval;
              Reason latest_status; std::vector<Gate> gates; Usage usage; };
enum class Commit { committed, aborted, indeterminate };
enum class WorkStatus { applied, absent, unavailable };
struct Readback { WorkStatus status; std::optional<OwnerState> state; };
enum class Action { configure_provider, edit_credentials, manual_sync, view_usage_cache, internal_sync };
struct AuthorityPort {
    virtual ~AuthorityPort() = default;
    virtual Authorization check(const ExecutionContext&, Action, InstallationRef) = 0;
};
struct ClockPort { virtual ~ClockPort() = default; virtual Clocks sample() = 0; };
struct TimerPort { virtual ~TimerPort() = default; virtual void arm(InstallationRef, Clocks next) = 0; };
struct StorePort {
    virtual ~StorePort() = default;
    virtual Commit apply(const Work&) = 0;
    virtual Readback readback(InstallationRef, std::optional<WorkRef>) = 0; // no work: snapshot applied/unavailable
};
struct AdapterPort {
    virtual ~AdapterPort() = default;
    virtual Qualification qualify(const Binding&, const Selector&) const = 0;
    virtual Admission evaluate(const QualifiedRequest&, const GateSnapshot&, Clocks) const = 0;
    virtual void handoff(CommittedDispatch&&, CompletionSink&&) = 0;
};
class Service {
public:
    Service(ClockPort&, TimerPort&, StorePort&, AdapterPort&, AuthorityPort&);
    Commit restore(InstallationRef);
    Decision configure(const ExecutionContext&, const ConfigurationChange&);
    Decision request(const ExecutionContext&, const Intent&);
    std::vector<Decision> wake(InstallationRef); // internal owner-queue timer ingress
    std::optional<View> read(const ExecutionContext&, InstallationRef);
private:
    Decision settle(const Completion&); // reached only through the private adapter sink
};
```
Binding carries installation, provider, route, base, qualified original scope,
generation, configuration and selection/credential revisions. Selector carries
operation, canonical base/quotes and exact date where applicable. Qualification
is a qualified canonical request or typed refusal. Admission is approval with
meter class and required probe claims, or a refusal with qualified wait evidence.
AdapterOutcome is a rate proposal, sample or typed failure. The private move-only sink routes trusted facts
by installation and attempt to the current owner queue. It is independent of any Service instance.
CommittedDispatch is a move-only owner-issued single-use handoff bound to the
exact attempt, canonical request and private credential permit where required.
AuthorityPort resolves the trusted execution context and exact scoped obligations
for provider configuration, credential edits, manual sync and usage/cache reads
under effective permissions (rates/overrides and integrations/credentials families). Internal producers require their own qualified
authority. Recheck rights at execution and after reservation before handoff.
Audit provider and credential changes with actor, action, target and disposition
using nonsecret refs. A caller intent key is scoped to installation and authorized
producer. It supports replay/conflict only. Identical key and canonical command
replays the recorded decision; changed content conflicts. A distinct key can join
an equivalent active attempt. Only the owner allocates attempt/evidence refs.
Configure shares the scoped replay namespace (command kind is canonical content). A real change differs in
qualified credential binding or documented plan entitlement; a repeated revision or display edit does not.
Commit change, replay receipt and one-shot recovery/probe grant atomically; on indeterminate commit read
back the WorkRef and its recorded key disposition before repeating. Consume each scoped reset identity once.

## Adapter qualification and restore

Route means a qualified endpoint family and request-shaping capability identity:
Frankfurter uses its contracted public EUR route; ExchangeRate-API distinguishes
open and keyed endpoint families with the documented profile capabilities;
Open Exchange Rates uses its app-id endpoint family and qualified feature authority (alternative base/historical symbols). Operation-specific
paths and selectors are within the route. A profile edit changes route only
when it changes qualified routing capability, rather than quota entitlement alone.
Credentials and account identity are separate from route. Unknown qualification
cannot be promoted to a known route or scope. The adapters resolve scope under
their reviewed open-use/account rules; unknown continuity cannot clear a hold.

The RATES-005 queue and store own all gates, probes, dispatch and ledger state.
At restore the owner loads and validates durable closure, settles unresolved
reservations as uncertain, and evaluates each next request against a snapshot of
that committed scope/lane, including waits, holds, probes, active reservations,
sample/bucket cut and attempt-derived totals. Evaluation is side-effect free.
Reserve and consume probe/slot atomically, revalidate, then call handoff once.
HTTP runs outside writer work. The owner applies normalized reply facts and
dispatch refinements to durable state, then notifies listeners. ERA and OER need
separate reviewed header changes in this slice to expose prepare/evaluate,
committed handoff and normalization without entering their stateful start/finish
ledger paths. Existing standalone callers retain those paths. Frankfurter uses
its request formation/proposal and trusted transport evidence. No adapter keeps
a second mutable gate or counter in this composition.

## Schedule and freshness

- Tuple change starts an unanchored generation and immediate intent. Same-route credential recovery retains the anchor. The first committed accepted latest reply with qualified receipt UTC anchors. Until then apply 402.6 and re-arm one intent after each further unanchored success. Quota/history and invalid or uncommitted outcomes cannot anchor.
- Default interval 12h. Slots are A+nI, n>=1. A positive checked interval edit retains A, finds the first strictly future new-grid slot, skips retrospective slots and retains pending activation/retry. Report provider cadence separately and defer actual eligibility to it.
- A slot is due at equality. Consume through the latest due slot on reservation or join to equivalent in-flight work. Restart/suspension collapses missed slots into one catch-up. Held slots remain pending and collapse. Completed manual work leaves future slots on the original grid.
- Store the latest successful fetch separately from the latest outcome and from
  active observations' rate-as-of/publication facts. Compute nonnegative checked
  ages from qualified UTC samples. Missing, future, contradictory or overflowing
  endpoints yield unknown age. Fetch history distinguishes unknown, never
  succeeded and succeeded. Known never-succeeded gives an actionable no-fetch
  warning immediately. With known age, warn at age >= threshold (24h fetch and
  72h publication by default). Report publication per active basis observation so
  refreshed quotes cannot mask stale retained ones. Frankfurter date-only data
  keeps unknown publication age and shows its own date warning, due strictly
  after the threshold measured from the following UTC midnight. An accepted
  unchanged-date Frankfurter refresh updates fetch success and age.
- A failed/held sync reports its reason, applicable deadline or required action
  and leaves the last usable cache available. For a successful latest update use
  the reviewed provider proposal/normalization and existing effective-table
  authority. Commit accepted exact observations, chosen basis, cache publication,
  success time and schedule/retry advancement together. Preserve retained
  provenance and existing pin/valuation rules. A stale outcome cannot publish
  over the current selection or revise its status.

## Retry, dispatch and usage

- The transient latest ladder is 1m, 5m, 15m, then 60m per further consecutive
  transient failure, measured from the respective failure. Successful committed
  publication clears it. Count one failure per leader. Validation, quota
  inspection, credential waits and duplicate followers do not advance it.
  Distinct operation lanes retain their own adapter refusal/retry semantics.
- A retry, overdue slot or manual click must satisfy the central ladder (latest
  lane), admission/credentials, provider cadence, route/access, quota, and every
  qualified provider wait. Where known, show the latest applicable deadline,
  separately from nominal grid time. Invalid credentials wait for qualified
  correction. Quota exhaustion follows 402.8.
  Apply each adapter's hold and probe rules independently. A reference allowance, interval or display edit,
  reboot or repeated correction evidence cannot release a hold. Unknown reset
  stays unknown. A refusal preserves reason and source of evidence.
- Join equivalent canonical work in the same current binding before issuing
  another attempt. Origin is not part of equivalence. Scheduled, retry and
  manual intents use the same lane. Different selectors are never identical
  jobs. Respect adapter lane/account concurrency and serialize where needed
  for quota/admission correctness. Followers, conflicts, replays and preflight refusals make zero
  requests. Historical, latest and quota/usage operations remain distinct.
- Commit a unique dispatch reservation before any external handoff. Capture
  trusted `not_sent`, `sent`, or `possibly_sent` exactly once per attempt.
  A qualified reply proves sent. Guaranteed pre-handoff rejection is not_sent.
  A crash between reservation and settlement leaves a potentially sent attempt
  unless durable evidence proves otherwise. Never resend its identity. Recover
  it as uncertain, apply conservative wait/quota policy, and admit a fresh
  attempt only once eligible. Unknown writer completion requires authoritative
  readback before another send or any success publication. Accept matching late
  dispatch evidence as a refinement, without counting a second attempt. A recovered reservation loses
  publication and schedule authority. Late replies refine its original ledger and may tighten the still-
  matching provider gate under its qualification rules. They never shorten a wait, clear a hold, publish
  cache, or change slot, anchor or retry state. Facts from an old binding cannot affect its successor.
- Maintain local server counts by original provider scope, including sent and
  possibly sent uncertainty. Use each adapter's metering classification. OER
  usage counts toward HTTP volume and does not consume rate-request metered
  count. ExchangeRate-API uses its contracted local request ledger, including
  quota calls it counts. Frankfurter reports local usage unless a provider
  sample is qualified. Label local counts “This server’s usage” and retain the
  provider sample as a separately qualified fact.
- Retain the most recent usable provider sample with its receipt and qualified
  ledger boundary and show age and local usage since that boundary. Track
  sample/boundary ordering through late settlement. Preserve adapter-specific
  boundaries and lag caveats. Failed sample attempts report failure while
  retaining the preceding usable sample. Across unknown scope continuity,
  ambiguous boundaries or overflow expose affected aggregates as unknown.
  A reset can change current-bucket restrictions while retaining historical
  dispatch evidence. Reference allowance is display metadata and has no effect
  on availability, holds, allowance observed from the provider or dispatch.

## Clock and restart

Inject a clock supplying optional qualified UTC and optional elapsed tick with
epoch identity. Sample in the owner on admission/wake, outcome and read.
Persist the absolute periodic grid and slot progress, but prove relative
waits with elapsed evidence in the same valid epoch. Absolute provider
deadlines/reset hints require the provider's qualification and a valid UTC
sample. A forward wall jump may make a periodic slot due but cannot satisfy
elapsed waits. A backstep cannot replay an already consumed slot. Invalid
or missing UTC yields explicit unknown for UTC-dependent eligibility and
ages. When a relative wait crosses an elapsed epoch, carry same-epoch proof
when available. Otherwise re-arm the full known duration from the first
qualified new tick, durably, as a conservative bound. Indeterminate
provider waits may require qualified recovery instead of a guessed deadline.
Keep relative and absolute constraints independently until both are met.
Restore before admission. Restore and committed changes enqueue one coalesced immediate wake for already
due work; otherwise arm earliest qualified UTC and elapsed deadlines, or disarm if neither exists.
Wake samples owner time and checks all lanes under normal gates and `internal_sync`. Never loop on an unchanged hold.

## Logical storage and invariants

| Record | Durable relation |
| --- | --- |
| Selection and schedule | Installation and schedule generation, exact selected configuration/binding, qualified scope continuity, interval and thresholds, anchor and next slot/high-water, pending activation/catch-up, last successful fetch/time qualification and latest status. |
| Gate state | Scope and operation lane, retry order and wait evidence with epoch/UTC qualification, hold identity/generation and probe authorization consumption. |
| Attempt/dispatch | Unique attempt, immutable binding/operation/selector and evidence identities, owner order, attached work and original scope. Reservation, dispatch classification, terminal outcome and authoritative refinement. One active equivalent leader and explicit replay/conflict. |
| Usage and sample | Attempt-derived counts (or a transactionally equivalent rollup), sample and local cut in owner order, scope continuity/reset qualification, separate display allowance. |
| Observations and cache | Immutable exact fetched observations and typed provenance suitable for retained valuation closure. Accepted basis and current snapshot/cache reference, owned and advanced atomically with latest success. Preserve old referenced observations. |

Keep typed links from the retained observation to its provider configuration,
request and source evidence, with exact immutable identity/content checks.
Retain the nonsecret adapter evidence needed by the observation's source policy.
Reuse identical immutable records and refuse identity collisions. Reject unresolved
required links at publication. Existing captured valuations keep their own closure
under RATES-009 and do not acquire a dependency on the mutable cache.

OwnerState is the coherent committed closure of the five record families above
plus intent dispositions and audit records. GateSnapshot is its original-scope
admission projection. Gate carries typed reason, lane, evidence, scope, qualification,
deadline and one-shot claim state. Work carries installation, unique WorkRef,
expected committed revision and the typed changes to those records. Apply is
all-or-nothing in a caller-owned writer session. Reservation includes slot/intent
and gate updates. Settlement includes ledger/gates, accepted observations, cache
head, status and schedule changes. Identical work replays and changed work under
the same ref conflicts. Readback returns a coherent committed snapshot and
applied/absent status for that exact work, or unavailable. Absent is authoritative
only after the writer resolves the work. Unknown commit blocks further handoff
and publication until resolved. Refuse inconsistent closure before admission.

The durable fake can stop execution after reservation commit and before dispatch
evidence is committed, then restore a fresh service against the same store. It
can return indeterminate with either full apply or zero apply and delay readback
until the chosen outcome is visible. The private fake adapter records handoffs
and supplies independent dispatch evidence. These seams need no SQL. Physical
DDL, codecs, catalog assignment and existing-reader upgrades remain with later
writer/integrator review. Bound closure and writer work by reviewed limits.

## Independent examples (fake UTC/elapsed, fake adapters and writer)

Intervals are minutes or hours as marked. A UTC instant is qualified unless
stated otherwise. Counts refer to local transmitted-or-possibly-transmitted
attempts; the uncertain subset remains visible.

| ID | Input | Expected |
| --- | --- | --- |
| S1 | Configure D1 08:00. A transient failure settles at 08:00. Retry succeeds at receipt 08:01. Manual success 10:00, restart 11:00. | Immediate first attempt, anchor D1 08:01, next D1 20:01, last fetch 10:00. |
| S2 | Anchor D1 08:00, interval 12h, offline until D3 09:00 with no holds. | An immediate restore wake admits one catch-up covering due slots through D3 08:00; next D3 20:00. Backstep to 08:00 does not replay. |
| S3 | Anchor 08:00. At 13:00 edit interval to 4h, provider denies dispatch before 18:00. | Nominal 16:00, earliest eligible 18:00, no dispatch at 16:00. After admission at 18:00 next nominal 20:00. |
| S4 | Keyed ERA anchored D1 08:00. Correct same-route credential at 11:00, with gates clear. Change base at 13:00, then qualified quota success 13:01 and latest success 13:02. | Exactly one recovery attempt at 11:00; grid still 20:00. Base change requests activation; quota leaves new grid unanchored; latest sets 13:02 and D2 01:02. |
| S4b | ERA open route anchored 08:00. At 11:00 configure a qualified keyed free route. | New generation and immediate activation intent; old 20:00 slot is superseded. |
| S5 | First success has no UTC, elapsed E/100h. UTC becomes qualified before E/112h; automatic response received D2 15:00. Alternate restart with no epoch proof or original success with no tick: first qualified new tick N/20h. | Cache usable with unknown fetch age and grid until qualified success. No automatic send before E/112h, one then, anchor D2 15:00 and next D3 03:00. Alternate arms N/32h. |
| F1 | Successful fetch D1 12:00, used publication D0 12:00. Clock D2 11:59 then 12:00 then D3 12:00. | At first sample both clear. At D2 12:00 fetch age 24h due and publication 48h clear. At D3 12:00 publication 72h due. All retain valuation. |
| F2 | At Jan 5 00:00:01 UTC an accepted refresh retains a basis publication 73h old and a Frankfurter date-only basis dated Jan 1. A subsequent refresh fails at the same sampled time. | Fetch age 0 clear; first publication due, Frankfurter publication age unknown and date warning due (72h + 1s from Jan 2 midnight). At exactly 72h its date warning is clear. Failure leaves basis and last success intact. |
| F3 | Known never-succeeded, unknown history, and accepted success with future fetch time are read separately. | No-fetch warning, unknown history/age, and accepted with unknown age respectively. |
| R1 | Fail at elapsed minutes 0, 1, 6, 21, 81. Click at 20. | Eligibility 1, 6, 21, 81, 141. Click held with no additional pending retry and zero extra sends. Committed success at 141 resets ladder; next transient failure uses 1m. |
| R2 | Failure at minute 0; provider relative wait 7m and absolute UTC eligibility at minute 9. Advance wall 9m but elapsed 2m. | Still waiting. At elapsed 7m with qualified UTC deadline met, eligible. |
| R3 | Crash at elapsed 2m of a 7m wait, restart with no original epoch proof at tick 100m. | No dispatch at new tick 106m; eligible at 107m if all other constraints clear. |
| R4 | Invalid credential; repeat clicks and edit allowance. Correct exact credential. Later scope A exhausts quota with unknown reset. Edit interval/allowance, switch to independent B and return to A. Record an authorized same-scope tier change, then receive renewed exhaustion. | One qualified recovery attempt after correction with other gates clear. A stays held through edits, reboot or round trip; B has independent admission. Tier change grants one attempt; renewed exhaustion holds A again. |
| C1 | Equal manual and periodic intents with distinct keys while leader active. Replay original manual key, then reuse it with different selectors. Deliver same completion twice. | Join covers due slot. Exact key replay returns recorded decision; changed selectors conflict. One handoff, one count and one publication. |
| C2a | Anchor D1 08:00. Manual completes D1 19:59. At 20:00 periodic leader is admitted, then an equivalent manual intent arrives. | 20:00 slot still due after first manual success; second manual joins with zero additional sends; next D2 08:00. |
| C2b | Same as C2a with different canonical quotes and a single active lane. | No join; distinct manual intent waits busy. Settlement enqueues an immediate wake for separate admission; next periodic D2 08:00. |
| U1 | Known OER scope, qualified usage sample establishes cut including its own sent usage request. Then one sent latest, one possibly sent historical, one not_sent denial. | Total HTTP 3, metered 2, uncertain 1. Since cut HTTP 2, metered 2, uncertain 1. Sample stays separate. |
| U2 | ExchangeRate-API same scope uses one counted quota call then a sent latest. Scope continuity subsequently becomes unknown. | Local total 2 and one request since qualified report. On lost continuity, affected local totals/deltas unknown, with no synthetic quota authority. |
| X1 | Crash with committed reservation and no dispatch evidence. Recover, switch to a different scope, then receive a matching old reply proving sent. | Original scope has one uncertain count on restore and one sent count after refinement; no same-ID resend or effect on new scope/cache. |
| X2 | At elapsed 0, accepted reply proves sent. Settlement returns indeterminate; readback initially unavailable, then confirms zero apply. Prior cache and an independent provider wait to elapsed 7m are already committed. Reapply original settlement successfully at elapsed 2m. | Before resolution: zero new handoffs/publications. Readback shows prior cache and one unresolved reservation. Successful reapply records one sent attempt, publishes once and updates success/schedule. A fresh manual attempt is eligible at 7m with other gates clear. |
| X3 | Same as X2 but indeterminate work fully applied. | Applied readback exposes the committed publication and sent count once; no reapply or duplicate send. |
| X4 | Recover an unresolved reservation, then settle a newer attempt on the same binding. The old sink routes to the restored owner with sent proof and a qualified wait on that binding. | Two local requests, first uncertainty resolved. Wait may extend the provider gate only. Newer cache, slot, anchor and retry state stay unchanged. |
| C3 | A tier change commits with lost acknowledgement. Reopen and replay its key, then reuse it with changed payload. Consume the probe and receive exhaustion. Deliver one qualified reset identity twice. | Applied readback exposes one receipt and probe. Exact replay is `replayed`, changed payload conflicts. Probe permits one attempt, renewed exhaustion re-holds. The reset grants one further attempt and its replay changes nothing. |

## Corrections (402.12)

Lines 1–299 above are the frozen r6 text, byte-identical (`head -n 299 | sha256sum` =
822e8a30640d50eb8a33934d2791dc1160a442c0e27361dcd0a5be6f76ed8abe).

1. **Correction 01 (R402C1-6, l.141 and S3).** "Checked" in l.141 includes this check: an interval
   below the 12 h default is accepted only when a qualified provider limit for the route admits it
   (`provider_min_interval` or a documented plan cadence). Otherwise the edit is refused and the
   current interval stays (402.11 Q5). A longer interval needs no such check. S3 assumes a route
   whose qualified limit admits 4 h.
2. **Correction 02 (R402C1-8, l.1, 3, 5 and 7).** Status: the r6 logical contract was Tier A-closed
   on 26 Nov 2026 (receipt 7181860174) and recovered byte-exact on 6 Dec (402.11). Reference b1c02b0d
   and "after #609 v23" are historical. The storage binding follows in C2, on #402's migration turn
   after #882 (402.11).
