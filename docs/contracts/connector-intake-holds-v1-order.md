# Connector intake review holds — check order (revision 1)

Part of [connector-intake-holds-v1.md](connector-intake-holds-v1.md); both files are one contract revision (advisor 882.4).
This file holds only the precedence lists. Every rule they order is stated once in the main file and cited here by its
H-number. Each list runs top to bottom; the first refusal ends the input with no write.

## Placement of H6 key ownership

H6 sits at the same place in every list: after the checks that classify the input and identify its target scope (the §2
kind refusal, the H4 overflow classification, scope, and the source fence where a route checks it before routing today),
and before every check that bounds or reads what a key's owner retained, every replay, every later fence check and every
H7 cap. So an occupied key is `conflict` before any document limit could answer (main §6 P6–P8).

**Replay survives.** Under one owner per key (H6), a retained intake entry at K means no reason-1 row exists at K, and a
reason-1 row at K means no intake entry exists there. The H6 probe therefore never refuses the replay of an entry retained
at K: it passes, and that entry's existing replay check returns its original outcome. At a reason-1 key only that
overflow's own replay can match (H6 replay equality); everything else there was already a `conflict` under H6.

## A. Live and history route and `AmountOverflow`

For `AmountOverflow` and for a live or history `Item` with `facts.money` (`run_item`, `connector_intake_live.cpp:934–1030`;
`receipt_unit`; the overflow writer):

1. Scope (`wrong_scope`) and source fence (`stale`), as the route checks them today.
2. H4 steps 1–4: raw amount bound (`limit_exceeded`), grammar over 512 bytes (`invalid_input`), overflow or not,
   confirmation or aggregate (`invalid_input`). A non-overflowing `Item` leaves this list: at a reason-1 key the routing
   read ends it `conflict` before the cut (H6); elsewhere it takes the ordinary path, where list B applies.
3. H6 key ownership: a key owned by an intake entry, or by a reason-1 row of another overflow identity → `conflict`; the
   same overflow identity → H6 replay (`exact_replay`) or H6 conflict. An `AmountOverflow` at an entry-owned key →
   `conflict`.
4. H4 step 5: an existing receipt for the identity.
5. The other H6 identity conflicts: the same overflow identity under another key; an ordinary delivery of an identity held
   for overflow.
6. Retained-reference resolution (`conflict`).
7. H7 caps (`quarantine_full`).
8. The write: the reason-1 row and, if the payment key is unregistered, its H3 registry row.

## B. `admit_managed_impl`

For `admit_managed` (live and history `receipt_unit`, history pages) and `recovery::admit` (both reach
`admit_managed_impl`, `sqlite_connector_intake_receipt.cpp:568`):

1. §2 kind refusal: `readback_only`, `confirmation_only` with `support`, `creation_eligible_verified_support` with
   `confirmation` → `conflict`.
2. Scope (`local_scope`, `:576–577`) → `wrong_scope`.
3. H6 key ownership: a reason-1 row at the key → `conflict`. An entry at the key passes (replay survives).
4. Bounds (`:578–580`): intake ref, normalized item, capture, activity → `intake_limit`.
5. `recovery::admit` only (`:584–656`): detail and document bounds (`intake_limit`), detail shape (`conflict`), the
   retained-closure replay (`recovered` → `exact_replay` or `conflict`; `missing` → continue as fresh), history purpose
   (`stale` or `conflict`) and detail match (`conflict`).
6. Source row (`:657–659`) → `wrong_scope`.
7. `admit_managed` only (`:660–667`): retained-entry replay (`read_attempt`) or `conflict`.
8. Fence and page slot (`:669–671`) → `stale`.
9. The write unit (`:675–722`): retained documents and context (`conflict`), on a created support receipt the H3 registry
   probe and reason-0 hold row, `exact_closure_fits` (`:716`, `intake_limit`), the `before_commit` veto, and the ordinal
   limit (`:726`, `intake_limit`).

## C. Quarantine `prepare`

For `stage_quarantine` (`sqlite_connector_intake.cpp:224`; `quarantine_live`, history `connector_intake_history.cpp:561`),
`preflight_quarantine` (`:178`) and `detail::preflight_page_quarantines` (`:187`), all through `prepare` (`:139`):

1. Scope (`authorized_scope`, `:141–142`) → `wrong_scope`.
2. H6 key ownership: a reason-1 row at the key → `conflict`. A retained quarantine entry at the key passes (replay
   survives).
3. Key bound and charged size (`:143–147`) → `intake_limit`.
4. Source row and fence (`:148–150`) → `wrong_scope` or `stale`.
5. Retained-entry replay (`:152–167`) → `exact_replay`, or `conflict` / `stale`.
6. Occupied slot (`:169–170`) → `conflict`.
7. History slot qualification (`:171–172`) → `stale`.
8. Quota: per entry (`:181–183`, `:228–229`) or per page (`:212–222`) → `quarantine_full`.
9. The insert (`:238`), for `stage_quarantine` only.
