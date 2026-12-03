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
replay. An entry-owned key hands every `Item` to `receipt_unit`'s retained-entry comparison, where an equal input replays
with its original outcome and retained attempt (A.2b; P9, O15c); at a reason-1 key only that overflow's own replay matches.

## A. Live and history route and `AmountOverflow`

For `AmountOverflow` and for a live or history `Item` with `facts.money`: `run_item` (`connector_intake_live.cpp:920–1030`);
history slots, which enter `run_item_units` directly (`connector_intake_history.cpp:593`); `run_phase(Phase::receipt)`
(`connector_intake.hpp:206`), which reaches `receipt_unit` without `run_item`'s routing read (`connector_intake_live.cpp:650–651`),
so its probes are step 2b in `receipt_unit` and list B.3; and the overflow writer. The order is: route gates, owned-key
probes, identity probe, cut and lane routing for a free key, then H4.

1. Route gates, as today: live authority (`Action::live`, `connector_intake_live.cpp:927`, `denied`), source head and fence
   (`:928–932`, `stale`), lane (`:933–935`, `stale`) and the profile/registry binding (`:966–977`, `stale`), all before
   the bound-key branch (`:981`). An `AmountOverflow` passes the same authority and head/fence checks first, then scope
   (`wrong_scope`). History slots pass their fence and lane checks inside `receipt_unit`.
2. H6 owned-key probes, before any routing or classification, so a replay survives a moved cut, a changed lane and any
   amount spelling (288.27, `connector_intake_live.cpp:978–980`). Neither writes anything new:
   a. A reason-1 row at the key: the same overflow identity with equal compared values → `exact_replay`; anything else
      (another identity, a differing value, a non-overflowing `Item`) → `conflict`, no write.
   b. An intake entry at the key: an `Item`, overflowing or not, leaves list A for `receipt_unit`'s retained-entry
      comparison (`connector_intake_live.cpp:430–445`, every retained field byte for byte): equal → its replay with the
      original outcome and retained attempt (P9, P13, O15c, L6–L7); otherwise `conflict`, no attempt or other write
      (P10). An `AmountOverflow` → `conflict`, no write. No owned key opens a new write path.
3. H6 identity probe, at a free key: the identity is held for overflow under another key → `conflict` for an `Item`
   (overflowing or not, whatever its routing would be) or an `AmountOverflow`; no receipt, credit or hold change (L4–L5).
4. Free key only, the shipped routing (`connector_intake_live.cpp:997–1031`, `classify` `:178–197`, `:414`): before the
   cut → `baseline_only`; a non-primary or aggregate lane, a non-individual award class, a non-member or unresolved
   history slot, or a confirmation → the existing audit-only, confirmation-only or confirmation path, as shipped. None
   of these gets a hold row, a registry key or a cap slot (spec l.150: only input that would have effects is held;
   L1–L3). Only creation-eligible individual support continues.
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
   or append (`:969–975`); then the extension stage: the entry, on a created support receipt the H3 registry probe and
   reason-0 hold row, `exact_closure_fits` (`:716`, `intake_limit`) and the `before_commit` veto.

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
| L2 | non-primary live lane | individual support `Item` with a valid 600-byte overflowing amount, free key | audit-only receipt as shipped (`held` without `hold`); no hold | A.4 |
| L3 | history page, slot not a member | `Item` with a valid 600-byte overflowing amount, free key | audit-only as shipped; no hold | A.4 |
| L4 | main O1 (G held under K) | `Item` with G's identity before cut C, free key J | `conflict`, not `baseline_only`; no receipt | A.3 (882.9) |
| L5 | main O1 (G held under K) | `Item` with G's identity on a non-primary lane, free key J | `conflict`, not audit-only; no receipt | A.3 (882.9) |
| L6 | `Item` I admitted at K after cut C1; a new baseline moves the cut to C2 past I | I re-delivered identically at K | `exact_replay` with I's original outcome, not `baseline_only` | A.2b (288.27) |
| L7 | `Item` I admitted at K on a primary lane; a policy revision makes that lane non-primary | I re-delivered identically at K | `exact_replay` with I's original outcome and retained admission | A.2b (288.27) |
| L8 | a `recovery::admit` closure retained at K after the upgrade | the identical `recovery::admit` at K | `exact_replay` (`sqlite_connector_intake_receipt.cpp:597–611`); no hold or registry change | B.5 (R882C-35) |
| L9 | an unidentified item quarantined at K after the upgrade | the identical `stage_quarantine` at K | `QuarantineStatus::exact_replay` (`sqlite_connector_intake.cpp:152–167`); no hold or registry change | C.5 (R882C-35) |
| L10 | main P9's A at kA, its chain stopped after the receipt unit | the identical `Item` at kA | receipt `exact_replay`; the chain resumes its first unfinished unit as today (V288I-2, `connector_intake_live.cpp:750–757`) | A.2b (R882C-33) |
