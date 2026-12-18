# Connector intake review holds — check order (revision 1)

Part of [connector-intake-holds-v1.md](connector-intake-holds-v1.md); both files are one contract revision (advisor
882.4); 882.7 supersedes the 882.3 order for list A; 882.9 refines 882.8's R882C-31 order (288.27 first). This file
holds only the precedence lists. Every rule they order is stated once in the main file and cited here by its H-number.
Each list runs top to bottom; the first refusal ends the input with no write.

## Placement of H6

H6 has two point probes, at the same place in every list: the key-ownership probe (the key's primary key in
`subathon_intake_entries` and `subathon_intake_holds`) and the overflow-identity probe (`subathon_intake_hold_identity`),
each at most 1 row. They run right after the checks that identify the input's kind and target scope (the §2 kind
refusal, scope, and the route gates that precede routing today), and before cut and lane routing (list A), the H4
classification, every check that bounds or reads what a key's owner retained, every later fence check and every H7 cap.
So an occupied key or an overflow-held identity is `conflict` before any routing outcome or document limit could answer
(main §6 P6–P8, O6, P11–P12; rows L4–L5 below). The identity probe is mandatory deduplication: it fails closed with
`conflict`, no receipt, no credit and no hold change, on every route (882.9: an audit-only outcome would write a receipt).

**Replay survives.** One owner per key: a retained entry at K means no reason-1 row at K, and the reverse. One holder per
identity: an identity with a receipt is never held for overflow (an overflow of it gets a conflict attempt or `conflict`,
never a hold, H4 step 5), and an identity held for overflow never gets a receipt (H6). So neither probe refuses a legitimate
replay. An entry-owned key hands every `Item` to `receipt_unit`'s retained-entry comparison, where an equal input whose
admission passes the shipped `same_admission` rule replays with its original outcome and retained attempt (A.2b; P9, O15c);
at a reason-1 key only that overflow's own replay matches.

## A. Live and history route and `AmountOverflow`

For `AmountOverflow` and for a live or history `Item` with `facts.money`: `run_item` (`connector_intake_live.cpp:922–1033`);
history slots, which enter `run_item_units` directly (`connector_intake_history.cpp:593`); `run_phase(Phase::receipt)`
(`connector_intake.hpp:206`), which reaches `receipt_unit` without `run_item`'s routing read (`connector_intake_live.cpp:653–654`),
so its probes are step 2b in `receipt_unit` and list B.3; and the overflow writer. The order is: route gates, owned-key
probes, identity probe, cut and lane routing for a free key, then H4.
*Correction CD-8 (882.21):* a history slot at a reason-1 key gets `conflict` + hold `numeric_overflow` (as B.3). The A.2a replay
for history slots and the finalize and prefix of a page with a held slot (882.18 reading 4) are deferred to the #882 follow-up.

1. Route gates, as today: live authority (`Action::live`, `connector_intake_live.cpp:930`, `denied`), source head and fence
   (`:931–935`, `stale`), lane (`:936–938`, `stale`) and the profile/registry binding (`:969–980`, `stale`), all before
   the bound-key branch (`:984`). An `AmountOverflow` passes the same authority, head/fence and lane read first
   (`:930–938`: `denied`, `stale`, `stale` for a missing lane; R882C-37 (a)), then scope (`wrong_scope`, reported as `conflict` as today, `connector_intake_live.cpp:216–219`; O12). History
   slots pass their fence and lane checks inside `receipt_unit`.
2. H6 owned-key probes, before any routing, so a replay survives a moved cut, a changed aggregate grant (`:1000–1003`) and
   any amount spelling (288.27, `connector_intake_live.cpp:981–983`); an admission that fails `same_admission` (A.2b) is
   `conflict`, as shipped (`:436–444`; L7). Neither writes anything new:
   a. A reason-1 row at the key: the same overflow identity with equal compared values → `exact_replay`; anything else
      (another identity, a differing value, a non-overflowing `Item`) → `conflict`, no write.
   b. An intake entry at the key: an identified `Item` at a quarantine entry's key → `conflict` (`:984–986`, V288I-17).
      Otherwise an `Item`, overflowing or not, leaves list A for `receipt_unit`'s retained-entry comparison
      (`connector_intake_live.cpp:433–448`): every retained field byte for byte, and `same_admission` (`:436–438`): the
      retained admission equals the current one from `classify` (`:417`), or the item is proof-dependent (`:424–425`) and
      the retained admission is `audit_only`, as the proof guard's demotion (`:461–463`) retained it. Equal → its replay
      with the original outcome and retained attempt (P9, P13, O15c, L6, L17); any other difference, including any other
      changed admission → `conflict`, no attempt or other write (P10, L7). An `AmountOverflow` → `conflict`, no write. No
      owned key opens a new write path.
3. H6 identity probe, at a free key: the identity is held for overflow under another key → `conflict` for an `Item`
   (overflowing or not, whatever its routing would be) or an `AmountOverflow`; no receipt, credit or hold change (L4–L5).
4. Free key only, the shipped routing (`connector_intake_live.cpp:1000–1034`, `classify` `:179–198`, `:417`): an
   aggregate-grant mismatch → `held`, no write (`:1000–1002`); a missing cut qualifier → `stale` (`:1012–1014`); before the
   cut → `baseline_only`, an unknown relation → `unproved` (`:1027–1031`); a non-primary or aggregate lane, a
   non-individual award class, a non-member or unresolved history slot, or a confirmation → the existing audit-only,
   confirmation-only or confirmation path, as shipped. Then, in `receipt_unit`: the live proof guard (`:449–464`), whose
   policy-revision mismatch is `held` with no write and whose verdict other than `proved` demotes to audit-only, as
   shipped; and, for a creation-eligible item, `effective_conditions` (`:466–471`, `stale` or `unavailable`, no write).
   None of these gets a hold row, a registry key or a cap slot (spec l.150: only input that would have effects is held;
   L1–L3, L14; audit-only support skips H3, R882C-36 (b)). Only creation-eligible individual support continues.
   An `AmountOverflow` (R882C-37 (a); owner item I2: A, 882.14): a non-primary lane or an aggregate lane
   (aggregate-grant mismatch) is refused, `held` without `hold`, no write, as `connector_intake_live.cpp:1000–1002`
   (L11–L12). A primary, non-aggregate lane continues with no cut check, a recorded exception: an `AmountOverflow`
   carries no position, facts, evidence or normalized bytes for `qualify_live_item` (`:1012–1034`) and gains no provider
   field, so it reaches step 5 whatever its relation to the cut and is held for review (H5), never credited
   automatically (L15–L16).
5. H4 steps 1–4: raw amount bound (`limit_exceeded`), grammar over 512 bytes (`invalid_input`), overflow or not. A
   non-overflowing `Item` leaves this list for list B; an `AmountOverflow` that does not overflow is `invalid_input`.
6. H4 step 5: a receipt for the identity under another key (an `Item` takes the ordinary conflict attempt; an
   `AmountOverflow` is `conflict`).
7. Retained-reference resolution (`conflict`).
8. H7 caps (`quarantine_full`).
9. The write: the reason-1 row and, if the payment key is unregistered, its H3 registry row.

## B. `admit_managed_impl`

For `admit_managed` (live and history `receipt_unit`) and `recovery::admit` (both reach `admit_managed_impl`,
`sqlite_connector_intake_receipt.cpp:568`):

1. §2 kind refusal: `readback_only`, `confirmation_only` with `support`, `creation_eligible_verified_support` with
   `confirmation` → `conflict`.
2. Scope (`local_scope`, `:576–577`) → `wrong_scope`.
3. H6 probes, in the writer transaction: a reason-1 row at the key → `conflict`; the identity held for overflow under
   any key (`subathon_intake_hold_identity`) → `conflict`, also on fresh `recovery::admit`. An entry at the key passes.
4. Bounds (`:578–580`): intake ref, normalized item, capture, activity → `intake_limit`.
5. `recovery::admit` only (`:584–656`): detail and document bounds (`intake_limit`), detail shape (`conflict`), the
   history-operation bound (`:595–596`, `intake_limit`), the retained-closure replay (`recovered` → `exact_replay` or `conflict`; `missing` → continue as fresh), history purpose
   (`stale` or `conflict`) and detail match (`conflict`).
6. Source row (`:657–659`) → `wrong_scope`.
7. `admit_managed` only (`:660–667`): retained-entry replay (`read_attempt`) or `conflict`.
8. Fence and page slot (`:669–671`) → `stale`.
9. `write_managed_receipt` (`sqlite_receipts.cpp:956–975`): the reserved-origin refusal (`:960`); the prior-receipt
   lookup; the ordinal limit (`:964–966`, reported at `sqlite_connector_intake_receipt.cpp:726` as `intake_limit`) before
   preparation and before any write; preparation (`:967`: `preflight_intake_admission`, `sqlite_connector_intake_receipt.cpp:682`;
   retained documents, `conflict`; `context_failure`, `:698`); the receipt create
   or append (`:969–975`); then the extension stage: the entry, on a created support receipt that is not audit-only the
   H3 registry probe and reason-0 hold row, `exact_closure_fits` (`:716`, `intake_limit`) and the `before_commit` veto.

## C. Quarantine `prepare`

Unidentified inputs carry no receipt identity, so only the key-ownership probe applies. For `stage_quarantine`
(`sqlite_connector_intake.cpp:224`; `quarantine_live`, history `connector_intake_history.cpp:561`) and
`preflight_quarantine` (`:178`), through `prepare` (`:139`):

1. Scope (`authorized_scope`, `:141–142`) → `wrong_scope`.
2. H6 key ownership: a reason-1 row at the key → `conflict`. A retained quarantine entry at the key passes.
3. Key bound and charged size (`:143–147`) → `intake_limit`.
4. Source row and fence (`:148–150`) → `wrong_scope` or `stale`.
5. Retained-entry replay (`:152–167`) → `exact_replay`, or `conflict` / `stale`.
6. Occupied slot (`:169–170`) → `conflict`.
7. History slot qualification (`:171–172`) → `stale`.
8. Quota (`:181–183`, `:228–229`) → `quarantine_full`.
9. The insert (`:238`), for `stage_quarantine` only.

The page wrapper `detail::preflight_page_quarantines` (`:187–222`) runs its own checks (`:190–209`) before `prepare`: the
entry count against the page (`:190–191`, `intake_limit`), then per entry its binding to the page (scope, source, slot,
revisions, continuation, page, reconnect, normalized bytes) and duplicate keys or slots (`:196–209`, `conflict`). It then calls
`prepare(…, true)` (`:212`), which runs steps 1–6 and skips step 7's fresh-slot qualification, and finally checks the
page's aggregate quota (`:220`, `quarantine_full`).

## D. Ordering rows

Synthetic, as in main §6. "No hold" means no hold row, registry key or cap slot. Each pins a list position above.

| # | Given | Input | Expected | List |
| --- | --- | --- | --- | --- |
| L1 | primary live lane, cut C | individual support `Item` before C with a valid 600-byte overflowing amount, free key | `baseline_only`; no write, no hold | A.4 |
| L2 | non-primary live lane | individual support `Item` with a valid 600-byte overflowing amount, ref (ns,"tx-7"), free key | audit-only receipt as shipped (`held` without `hold`); no hold, no registry row | A.4, R882C-36 (b) |
| L3 | history page, slot not a member | `Item` with a valid 600-byte overflowing amount, ref (ns,"tx-7"), free key | audit-only as shipped; no hold, no registry row | A.4, R882C-36 (b) |
| L4 | main O1 (G held under K) | `Item` with G's identity before cut C, free key J | `conflict`, not `baseline_only`; no receipt | A.3 (882.9) |
| L5 | main O1 (G held under K) | `Item` with G's identity on a non-primary lane, free key J | `conflict`, not audit-only; no receipt | A.3 (882.9) |
| L6 | `Item` I admitted at K after cut C1; a new baseline moves the cut to C2 past I | I re-delivered identically at K | `exact_replay` with I's original outcome, not `baseline_only` | A.2b (288.27) |
| L7 | `Item` I admitted at K on a primary lane as creation-eligible support (retained admission `creation_eligible_verified_support`); a policy revision makes that lane non-primary | I re-delivered identically at K | `conflict` (`classify` now gives `audit_only`, unequal to the retained admission, and I is not proof-dependent, `:424–425`); no attempt or write (`connector_intake_live.cpp:436–444`) | A.2b (R882C-38, V882C-12) |
| L8 | a `recovery::admit` closure retained at K after the upgrade | the identical `recovery::admit` at K | `exact_replay` (`sqlite_connector_intake_receipt.cpp:597–611`); no hold or registry change | B.5 (R882C-35) |
| L9 | an unidentified item quarantined at K after the upgrade | the identical `stage_quarantine` at K | `QuarantineStatus::exact_replay` (`sqlite_connector_intake.cpp:152–167`); no hold or registry change | C.5 (R882C-35) |
| L10 | main P9's A at kA, its chain stopped after the receipt unit | the identical `Item` at kA | receipt `exact_replay`; the chain resumes its first unfinished unit as today (V288I-2, `connector_intake_live.cpp:753–760`) | A.2b (R882C-33) |
| L11 | non-primary, non-aggregate live lane | `AmountOverflow` G (main O1's values), free key | `held` without `hold`; no hold row, registry key or cap slot | A.4 (R882C-37 (a)) |
| L12 | aggregate live lane | `AmountOverflow` G (main O1's values), free key | `held` without `hold`; no hold row, registry key or cap slot | A.4 (R882C-37 (a)) |
| L13 | main O1 (G held under K, primary lane); a policy revision makes that lane non-primary | G again under K, same values | `exact_replay`, `hold` overflow; one row | A.2a before A.4 |
| L14 | live primary lane | individual support `Item`, no activity, non-empty disjointness proof, verdict `unproved`, valid 600-byte overflowing amount, ref (ns,"tx-7"), after the cut, free key | audit-only receipt (`held` without `hold`, `:461–463`, `:507–518`); no hold, no registry row | A.4 (R882C-39, R882C-36 (b)) |
| L15 | primary, non-aggregate live lane, cut C; the profile's `qualify_live_item` answers `BeforeCut` for every input | `AmountOverflow` G (main O1's values), free key | `held`, `hold` overflow, as main O1; `qualify_live_item` is not called; no receipt; credit 0 | A.4 (I2: A, 882.14) |
| L16 | primary, non-aggregate live lane; the profile has no `qualify_live_item` | `AmountOverflow` G (main O1's values), free key | `held`, `hold` overflow, as main O1, not `stale`; no receipt; credit 0 | A.4 (I2: A, 882.14) |
| L17 | L14's `Item` retained at K with admission `audit_only` after the proof guard's demotion (`:461–463`) | the identical `Item` at K (`classify` again gives creation-eligible, proof-dependent, `:424–425`) | receipt `exact_replay` with the retained attempt (`same_admission`, `:436–438`, `:445–447`), not `conflict`; the validator is not called; no hold, registry row or other write | A.2b (V882C-12) |
