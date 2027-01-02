# Durable rule-chain state — numbered corrections from later tasks

Corrections to [rule-chain-state-v1.md](rule-chain-state-v1.md) (RULES-007, [#776](https://github.com/Kernol12/subathon-bot-ai/issues/776))
that later tasks make. This file exists because the contract would exceed 300 lines with them. Each
correction is numbered after the contract's own [1]–[64] and is reviewed in the owning task's packet.

> **2 January 2027 (#738):** the format-1 witnesses and the rules_007 fixture programs in [65] to [68] are history.
> The head of §6 step 1 is the last release. K25 of [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md) says what holds now.

## [65] — §6 step 1 and `advance()` at the v26 head (730.6, 730.9)

Owner: SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A, in its v26 re-pin packet
([credential-removal-repin-v26.md](credential-removal-repin-v26.md), D15–D17; fix rounds in
[credential-removal-repin-v26-fixes.md](credential-removal-repin-v26-fixes.md)). Advisor decisions
[730.6, option (A)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303589027) and [730.9](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303885384), which corrects 730.6 item 2; both are 1 Dec decisions, not
the 26 Nov ones with the same numbers. Bound to main `28124ac0`.

**Problem.** `startup_scope` (`server/src/rule_chain_host.cpp:56–58`) refuses `unsupported_version` unless
`verified_rules007` holds **and** the RULES-007 entry is the successor list's last entry (`rules007_step().last`,
`:41–52`). Once #730 appends v26 to the production list, no production store passes: at head 26
`verified_rules007` is false, and at head 25 the RULES-007 entry is no longer last. `advance()` (`:81–86`)
hands the port the v25 step whatever the head is. No CI row shows this, because every rules_007
executable compiles its own `fixture-` list (K18–K20 in [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md)).

**§6 step 1, old:**

> 1. vN is recognized (R1) and inspection reports current. Otherwise the host refuses and writes nothing.

**§6 step 1, new:**

> 1. The verified head is in the exact set `verified_rules007 || verified_v26` and is the successor list's last entry
>    [65]. Otherwise the host refuses (`unsupported_version`) and writes nothing. Each later step appends its own witness.

- **Exact set, never a range.** The set is written as named witnesses, never as "any head ≥ 25" or
  "any later head". This follows the sibling rule in
  [rate-sync-codecs-v1.md:96](rate-sync-codecs-v1.md): "exact heads only; a later step that keeps the
  relation appends its own exact head in its own change". RATES-016 applied that rule in the same way
  (I016A-1, PR #1030). A later successor step adds its own witness to this set in its own change.
- **Current-head boundary kept (776.93).** The verified head must also be the version of the list's
  last entry. So a store whose head is in the set but is not current (head 25 under a v26 binary)
  still refuses. The startup session only reads and is rolled back. The rest of 776.93 (any chain
  row, restore marker, clearance or pending intake gives `unavailable`) ends with RULES-008 ([66], [67]).
- **Fixture builds.** In a rules_007 fixture build the list ends at fixture vN (v25), and
  `verified_v26` never holds. Step 1 therefore behaves exactly as today there, and no rules_007 row changes.
- **Comments kept in sync.** #730's implementation updates these to name the exact set and the pure
  delegate: the header `server/include/subathon/server/rule_chain_state.hpp:257–261` ("unless the head is
  the current RULES-007 head"), `server/src/rule_chain_host.cpp:79–80` (the `advance()` comment: "The
  port applies it") and `:88–91` ("the writer's head must be the current RULES-007 head").

**`advance()`, new (730.9).** `advance()` is a pure delegate to the shared guarded successor
mechanism (#943 A3, l.106: "applies every entry above the head in version order, and applies nothing
at N"). The RULES-007 host adds no per-head logic. Under a v26 binary:

| Verified head | Result through the port | Writes |
| --- | --- | --- |
| 23, 24 or 25 | Every entry above the head is applied in version order through the list's last entry, so the store reaches 26: 23 → 24, 25, 26; 24 → 25, 26; 25 → 26 (A3, A4). The writer closes and its owner reopens (§8 row 1) | Each applied entry's statements plus one history row each |
| 26 | Verify-only: no step and no history row; the writer stays open (A3; §8 row 2; E14) | None |
| Below 23, or drift | The mechanism's own refusals, unchanged (§7; A3) | None |

No step is reapplied: nothing at or below the authenticated head is applied again (A3). Production
runs the advance only under the OPS-02 stopped-server hold (#855), behind the production gate (#943
§8 [C2], `resource_limit` until 609.16 and #855). The host inherits that and adds nothing. After an
applied advance, `start()` holds at 26. The tests reach the real admission through the testing friend,
as `FakeSuccessorCatalog` does.

**Tests-stage rows.** These run in #730's tests stage, in an executable that links the **production**
successor list (no `SUBATHON_SUCCESSOR_FIXTURE_CATALOG`). Each row that writes nothing compares the
main-file digest and WAL before and after. The T730-4 rows follow the #943 E13/E14 pattern.

| Row | Store under the v26 production list | Expected |
| --- | --- | --- |
| T730-1 | Head 26, empty chain state, advanced from v23 and reopened | `start()` returns `none`; nothing written |
| T730-2 | Head 25, built as in D9 (776.95 pattern) | `start()` returns `unsupported_version`; nothing written |
| T730-3 | Head 26, opened by the shipped writer that the host is bound to. An owner-thread session on that writer shows the exact witness `verified_v26` (`open()` returning `none` alone does not establish recognition; `RuleChainHost::start()` takes no session and opens its own, `ccf5513b:server/src/rule_chain_host.cpp:92–102`). Then one complete chain seeded through the writer as in `ccf5513b:tests/qt/rules_007/upgrade_tests.cpp:527–589` (part (a)'s `a776StartRefusesExistingChainUntilPartB`, removed by RULES-008): configuration, capture, attempt, first unit, root event and roots row, with every NOT NULL, CHECK and FK enforced and the seed committed; then `start()` is called on that host | `start()` returns `none` ([66], [67]); the chain, marker, clearance, receipt and operation row counts are unchanged |
| T730-4a | Head 23, populated; `advance()` with the testing-friend port | `none`; report `applied` 3; history gains exactly rows 24, 25 and 26; reopened head 26; then `start()` returns `none` |
| T730-4b | Head 24, built (776.95) | `none`; `applied` 2; history gains rows 25 and 26; reopened head 26; then `start()` returns `none` |
| T730-4c | Head 25, built (D9) | `none`; `applied` 1; history gains row 26; reopened head 26; then `start()` returns `none` |
| T730-4d | Head 26 | `none`; `applied` 0; history unchanged; writer open; nothing written; then `start()` returns `none` |
| T730-5 | Withdrawn by 730.9: it tested the removed head-25 refusal. Head 25 is T730-4c | — |

## [66] — §6: what `start()`'s `unavailable` means (V776A-2)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), Tier A, tests stage. Advisor decision
[1026.1](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7325223710) point 4, on V776A-2 of PR #1022's
replacement verification. A clarification: no header value and no behaviour beyond §6 is added.

**Gap.** `start()` returns the same `unavailable` when the writer cannot run the startup read (a transient writer
state) and, under part (a)'s interim 776.93 boundary, when chain state is present (a persistent store state).
`ChainRefusal` has no second value that tells them apart (`server/include/subathon/server/rule_chain_state.hpp:257–261`).

**Clarification.**
- `unavailable` from `start()` means only that startup did not complete: no chain is open and no queue turn may
  run. It does not say whether the cause is transient or persistent, and no caller may infer either. The shared
  value is kept.
- From RULES-008 on, stored chain state is never a cause. Terminal, held, runnable and unreadable chains, restore
  markers with or without a clearance, and pending intakes are §6 step 2–3 and selection outcomes, reported per
  chain or per receipt (held items in Recovery review, C5 `history_unavailable`, C6 `Unavailable`), and `start()`
  returns `none` for them. The interim 776.93 refusal for present chain state ends with RULES-008 (I1026-PINS).
- The remaining causes are: the writer refuses or fails the idle owner work; the startup session does not end as a
  read-only rollback, including a port that ends the host's session (C776A-1: `ArrivalPort::pending`, `resolve`
  and `in_force` only read on the host's session and never end it); or the startup read fails.
- On `unavailable` the caller starts no turn and may call `start()` again after the writer's owner reopens or
  recovers the writer. The host itself writes nothing on this path. Writes that a misbehaving port committed
  before the refusal are outside the host's control and stay durable (C776A-1).
- Step 1's `unsupported_version` is unchanged and stays distinct from `unavailable`.

## [67] — [65] text after RULES-008 (I1026-PINS)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), Tier A, implementation stage. Advisor
decisions [1026.1](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7325223710) point 2 and
[1026.3](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7343756208). A text sync of [65] to [66]: §6
step 1 and `advance()` are unchanged.

- **[65], "Current-head boundary kept", old:**
  > The rest of 776.93 is unchanged: any chain row, restore marker, clearance or pending intake gives
  > `unavailable`, and the session only reads and is rolled back.

  **New:**
  > The startup session only reads and is rolled back. The rest of 776.93 (any chain row, restore marker,
  > clearance or pending intake gives `unavailable`) ends with RULES-008 ([66], [67]).
- **[65], T730-3 row, expected cell, old:** "`start()` returns `unavailable` (776.93); the chain, marker, receipt
  and operation row counts are unchanged". **New:** "`start()` returns `none` ([66], [67]); the chain, marker,
  clearance, receipt and operation row counts are unchanged". The seeded chain is terminal under §6 step 3 from its
  rows alone, as in the chain target's `a776StartRecoversTerminalChainAndClearedMarker`. The row's input cell is
  unchanged. The same correction of the fixes file's T730-3 row is
  [F20](credential-removal-repin-v26-fixes.md). T730-3's credited green belongs to #730's v26 implementation, which
  adds `verified_v26` to step 1 (1026.3 Q5).
- **[65], T730-3 row, input cell (T1026B1-2, citations under 750.34).** RULES-008 removes the upgrade row the cell
  cites and rewrites `start()`, so both line citations point at the fixed revision `ccf5513b`. Old:
  > `RuleChainHost::start()` takes no session and opens its own, `rule_chain_host.cpp:92–102`). Then one complete chain
  > seeded through the writer as in `tests/qt/rules_007/upgrade_tests.cpp:527–590` (`a776StartRefusesExistingChainUntilPartB`):

  New:
  > `RuleChainHost::start()` takes no session and opens its own, `ccf5513b:server/src/rule_chain_host.cpp:92–102`). Then one
  > complete chain seeded through the writer as in `ccf5513b:tests/qt/rules_007/upgrade_tests.cpp:527–589` (part (a)'s
  > `a776StartRefusesExistingChainUntilPartB`, removed by RULES-008):

  The historical F9, F14, F18 and F20 quotations in the fixes file stay as they are.

## [68] — K20's named executables gain `server_rules_007_recovery` (1026.3 Q6)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026). Advisor
[1026.3](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7343756208) Q6 splits part (b) into sub-PRs
b1 and b2, each enrolling its own executable. The chain cases are therefore run by two executables built from the
same `tests/qt/rules_007/chain_tests.cpp`: `server_rules_007_chain` (b1 rows) and `server_rules_007_recovery` (b2
rows, selected by `RULES_007_CHAIN_RECOVERY`). K20 in [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md)
§11 names K18's executables; `server_rules_007_recovery` joins them. It compiles the rules_007 fixture list under the
same gate, with the same B3 link rules and preconditions. Nothing else in K18, K19 or K20 changes, and no row's
behaviour changes. This record lives here because that contract is already over 300 lines.

## [69] — I1026-AUTH: the authority port for rule actions (1026.4)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), Tier A. Advisor
[1026.4](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7344231957), option A. It corrects §6 (the host
ports, `server/include/subathon/server/rule_chain_state.hpp:240–244`) and §5 step 2 (which action checks run before an
effect). Authority: specification l.369–371, "Creating/enabling rules cannot be used to acquire actions beyond the
editor's delegated authority. Automatic rule execution uses explicitly authorized automation capabilities."

**Gap.** Every unit runs its selected actions through the core `consume_rule_actions`, which submits an action only after
`check_action` has evaluated the rule author's USE and GRANT from `RuleActionAuthorityFacts`
(`core/src/rule_actions.cpp:181–235`). The host ports had no source for those facts.

**Correction.**
- **Port.** `HostPorts` gains `AuthorityPort *authority`, absent by default. It answers
  `std::optional<RuleActionAuthorityFacts>` for one `(author, PermissionRequest)`. It also takes the unit's
  `SqliteWorkSession`, as the other ports do, so that #1113 reads the permission graph at the authoritative cut of the
  unit's queue turn (1026.5 (2)). The author is the rule's captured original author (`_captures`).
- **Fail-closed.** No port, or an empty answer, gives `authority_unavailable` at that action's position, and the
  existing core outcome applies: the rule stops there, earlier accepted actions of the rule keep their effects, the
  other selected rules continue, and the unit commits its pass as usual. The host never supplies or widens facts.
  Until the permission-graph adapter exists ([#1113](https://github.com/Kernol12/subathon-bot-ai/issues/1113), the owner
  of the production port), production composes no port, so
  every rule action refuses `authority_unavailable`.
- **Bound request per payload** (the host's `RuleActionMapper`). **Non-normative:** the operation, slot and unit
  names below are proposals; the permission-catalog mapping is owned by #1113 (1026.5 (3)). No row and no fake decides
  on these names. The two `unresolved_input` cases are the fail-closed interim, also in #1113's scope:

  | Payload | Operation | Resources | Quantities |
  | --- | --- | --- | --- |
  | `RuleDeltaAction`, fixed | `rule.delta` | `target` = target_ref | `amount`, unit `milliseconds`, `micro_points` or `whole_count`, value = the fixed decimal |
  | `RuleDeltaAction`, calculation | — | — | `unresolved_input` (no calculation owner in the host) |
  | `RuleActivateModifier` | `rule.modifier.activate` | `definition` = definition_version_ref | — |
  | `RuleExtendModifier` | `rule.modifier.extend` | `modifier` = modifier_ref | `duration`, unit `milliseconds`, value = duration_ms |
  | `RuleTerminateModifier` | `rule.modifier.terminate` | `modifier` = modifier_ref | — |
  | `RuleChatAction`, sender bot or broadcaster | `rule.chat` | `route` = route_ref, `sender` = `bot` or `broadcaster` | — |
  | `RuleChatAction`, configured default | — | — | `unresolved_input` (the default is not resolved by the host) |
  | `RuleAnnouncement`, `RuleAnimation` | `rule.announcement`, `rule.animation` | `presentation` or `animation` = its version ref | — |
  | `RuleTimerControl` | `rule.timer` | `timer` = timer_ref, `command` = command_version_ref | — |
  | `RuleNamedEvent` | `rule.emit` | `name` = event_name | — |
  | `RuleConnectorAction` | `rule.connector` | `connection` = connection_ref, `operation` = operation_ref | — |

- **The other three checks are owner-side facts** (1026.5 (1)). `ActionOwner` gains `execution(bound, snapshot)`,
  `valid_target(bound)` and `capability(bound)`, and the host wires them into `RuleActionChecks` unchanged. The core
  runs them after the author check and **before submission**, each with its own refusal
  (`core/src/rule_actions.cpp:237–257`): execution deny → `authorization_hold` (channel `execution`), unavailable →
  `authority_unavailable`; a false target → `invalid_target`; capability → `unsupported_capability` or
  `capability_unavailable`. The execution gate is the independent sender or execution-subject gate, never folded into
  the author's request. An owner that does not answer keeps the port's defaults, the core's own values for a
  missing check (1026.6): execution `unavailable` and capability `unavailable`; `checks_target()` is `false` unless
  the owner checks targets, and while it is `false` the host leaves the core's target check empty, so the core
  gives `unresolved_input`. The host hard-codes none of them.
- **Rows.** The b1 chain rows run with a fake port. Every existing row's rules are authored by `author`, whom the fake
  grants USE and GRANT for each bound request's exact tuple; the fake owner answers permit, true and supported. Three
  new rows cover a denied author request (`authorization_hold`), an unavailable answer (`authority_unavailable`, also
  with no port at all) and an owner-denied execution gate (`authorization_hold`, channel `execution`), each stopping
  at its position with no effect while the rest runs as the contract says.

### [69] revision (1026.5)

Advisor [1026.5](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7344393671) ruled on the three readings of
the first [69] text: (1) execution, target and capability are owner-side, (2) the session parameter is accepted, (3) the
names are non-normative. The [69] text above is the revised one. Old and new:

- **Port, old:**
  > `std::optional<RuleActionAuthorityFacts>` for one `(author, PermissionRequest)` on the unit's session, at the
  > authoritative cut of the unit's queue turn. The author is the rule's captured original author (`_captures`).

  **New:**
  > `std::optional<RuleActionAuthorityFacts>` for one `(author, PermissionRequest)`. It also takes the unit's
  > `SqliteWorkSession`, as the other ports do, so that #1113 reads the permission graph at the authoritative cut of the
  > unit's queue turn (1026.5 (2)). The author is the rule's captured original author (`_captures`).
- **Bound request, old:**
  > - **Bound request per payload** (the host's `RuleActionMapper`). Operation names are proposals that #1113 maps to
  > the permission catalog:

  **New:**
  > - **Bound request per payload** (the host's `RuleActionMapper`). **Non-normative:** the operation, slot and unit
  > names below are proposals; the permission-catalog mapping is owned by #1113 (1026.5 (3)). No row and no fake decides
  > on these names. The two `unresolved_input` cases are the fail-closed interim, also in #1113's scope:
- **The other three checks, old:**
  > - **The other three checks.** The sender's authority is a resource of the `rule.chat` request, so the port answers it;
  > the host's execution gate permits. The action owner checks the target and the capability when it applies the action
  > (`ActionOwner::apply`), and its refusal stops the rule at that position as `handler_refusal`; the host's target and
  > capability checks therefore pass. None of these is a second source of authority.

  **New:**
  > - **The other three checks are owner-side facts** (1026.5 (1)). `ActionOwner` gains `execution(bound, snapshot)`,
  > `valid_target(bound)` and `capability(bound)`, and the host wires them into `RuleActionChecks` unchanged. The core
  > runs them after the author check and **before submission**, each with its own refusal
  > (`core/src/rule_actions.cpp:237–257`): execution deny → `authorization_hold` (channel `execution`), unavailable →
  > `authority_unavailable`; a false target → `invalid_target`; capability → `unsupported_capability` or
  > `capability_unavailable`. The execution gate is the independent sender or execution-subject gate, never folded into
  > the author's request. An owner that does not answer keeps the port's defaults, the core's own values for a
  > missing check (1026.6): execution `unavailable` and capability `unavailable`; `checks_target()` is `false` unless
  > the owner checks targets, and while it is `false` the host leaves the core's target check empty, so the core
  > gives `unresolved_input`. The host hard-codes none of them.
- **Rows, old:**
  > grants USE and GRANT for each bound request's exact tuple. Two new rows cover a denied action
  > (`authorization_hold`) and an unavailable answer (`authority_unavailable`), each stopping at its position with no
  > effect while the other rule's actions run; the unavailable row also runs with no port at all.

  **New:**
  > grants USE and GRANT for each bound request's exact tuple; the fake owner answers permit, true and supported. Three
  > new rows cover a denied author request (`authorization_hold`), an unavailable answer (`authority_unavailable`, also
  > with no port at all) and an owner-denied execution gate (`authorization_hold`, channel `execution`), each stopping
  > at its position with no effect while the rest runs as the contract says.

### [69] sync (1026.6, T1026FIX-1)

Advisor [1026.6](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7344586042): an owner that gives no answer
must not produce an answer it never gave. `ActionOwner` gains `checks_target()` (default `false`), and the host wires
`valid_target` into the core's checks only when it returns `true`. The defaults sentence of [69], and its "New" quote in the
1026.5 revision above, change. Old:
  > the author's request. An owner that does not answer keeps the defaults of the port, which fail closed: execution
  > `unavailable`, target `false` and capability `unavailable`. The host hard-codes none of them.

New: as in [69] above.

## [70] — Staged groups come from the group owner (1026.12, Q1026-GRP)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026). Advisor
[1026.12](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7346905087), option (b): one source of truth.

- **Port growth.** `MilestonePort` gains `staged(session, operation_scope, operation_ref)`, which returns
  `std::optional<std::vector<StagedGroup>>`: the groups a source unit staged, read from the group owner by that unit's
  operation, in queue order. Its default answers `nullopt`. `nullopt` means the owner cannot answer: the chain is held
  (not terminal, no release), never treated as having no groups. Existing adapters compile unchanged.
- **Readers.** §6 step 3's terminality ("every group of its source units has an occurrence row"), the restart order's
  released or skipped groups, and the release unit's offers all read a source unit's groups through `staged()`.
- **Inside the release unit** (V1026b1-6, Codex fix round 1). If `staged()` answers `nullopt` in the release unit's own
  transaction, the unit rolls back and its attempt gets its kind 0 closure. The chain is held with no conflict audit and
  no automatic retry; only a restart releases it (T1026b1-14).
- **Ordering.** The host calls `stage()` inside the unit's transaction only after the unit's operation and its `_units`
  row exist, so the owner stages the groups under that unit's own operation (`subathon_milestone_groups` has an
  immediate FK to the operation).
- **§3.1, old:** "`pass_document` encodes the `RuleCommittedPass` and the ordered `NamedSuppression` list losslessly".
  Unchanged: the pass document holds no staged groups.

## [71] — RCN1, the cutoff notice job's document (1026.12)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026). Advisor
[1026.12](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7346905087): RCN1 is accepted as job-internal,
with an exact, lossless layout. The cutoff unit's notice job ([63], §5 step 3) carries, as its `action_document`:

1. the 4 ASCII bytes `RCN1`;
2. the chain's root_ref as a u32 big-endian byte length, then its bytes;
3. the cutoff's `last_event_ref` the same way;
4. that event's `_events.ordinal` as a u32 big-endian.

Every field is framed, so the document is lossless. It has no list field.

## [72] — §3.3 Context: MCA1 and RCF1 (1026.12, Q1026-CTX)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026). Advisor
[1026.12](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7346905087), option (a).

- **§3.3 Context, old:** "the configuration owner's existing document for the configuration in force (SRC1 on main,
  `server/src/reference_capture_values.cpp:468`; retained idempotently by ref) and a new MCA1 arrival-context record
  linked to it (`server/src/modifier_capture_codec.cpp:13`)". **New:** the configuration in force is retained as its
  RCF1 document under its `configuration_ref` (#944, `arrival_rule_configuration.hpp`), idempotently; and each internal
  receipt's arrival references a new MCA1 arrival-context record linked to it.
- **MCA1 content.** Written only by the shipped `modifier_capture_detail::encode`, from what the host holds: the
  internal receipt's identity and arrival and an `IssuedModifierEvent`. The cut, the decision, the original and the
  successor are absent, never defaulted, so the record is an unresolved capture with no cut.
  - A child event's receipt: event_ref is the child event, root_ref the chain's root, parent_ref the child's parent.
  - A release unit's receipt (R1026b1-11): event_ref is the release unit ref, root_ref the chain's root, parent_ref the
    unit's anchor event. The host retains the record directly through the retained-context store, without
    `inspect_modifier_record_shape`.
- **Modifier list.** An MCA1 without a cut carries no modifier list, so a child's admission-time modifier context stays
  in its capture document (`_captures`), where the read-back takes it from.

## [73] — The readers say unavailable (1026.10, 1026.13 Q1026-N)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor [1026.10](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7345847605) points 1–5 and
[1026.13](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7350854531), shape (A).

- `review()`, `notices()` and `audits()` return `std::optional<std::vector<T>>`, and an empty list is authoritative.
  `nullopt` means the read failed: its read-only rollback was not acknowledged, or, for `notices()` and `audits()`, a
  row did not read. For `review()` an unreadable chain is its own item instead, and `nullopt` means only that the
  listing read failed (see [76]).
- `open_chains()` reads nothing and keeps its plain list (1026.10 point 3).
- The only callers were #1026's own test suites (1026.10 point 1), so the change is made in place; their call sites
  unwrap behind an explicit availability check.

## [74] — `begin_disposition`'s "could begin" (1026.12 Q1026-BD)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor [1026.12](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7346905087).

- `begin_disposition` returns `std::optional<chain::BeginDisposition>`. `nullopt` means the event could begin; it no
  longer reports `not_admitted` for it. The core enum is unchanged.
- The other answers are unchanged: an unreadable chain is `history_unavailable`, or `capacity_hold` when its scratch
  open is one; an event not in the history is `not_admitted`; a `begin_event` refusal is returned as it is.

## [75] — Stopped automatic attempts in Recovery review (1026.13 Q1026-HOLD)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor [1026.13](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7350854531); §4 l.172–173
("at most one per restart or operator action", 776.7); 1026.8 (3b), (3c).

- A unit or first unit whose automatic attempts stopped (a conflict, a repeated writer rollback under I1026-RB, or an
  owner that could not answer) is listed in `review()` as `HoldReason::automatic_attempts_stopped`. Offers: `resume`,
  and `end_chain` when the chain has a roots row.
- **Resume** releases exactly one further automatic attempt: a new attempt row. The earlier attempts keep their kind 0
  closures; no closure is written on them. If that attempt rolls back again, the unit is held again.
- The decision has no row to carry it: its audit, with the decision ref and the principal, is memory-only under
  I1026-AUD until #1112.

## [76] — Unreadable history in Recovery review (1026.13 Q1026-VIS, 1026.11 T1026b1-2)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor [1026.13](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7350854531).

- A chain whose stored history does not read (C5) is listed in `review()` as its own item,
  `HoldReason::history_unavailable`, so other chains stay visible. `review()` as a whole is `nullopt` only when the
  listing read itself fails.
- Offers: `end_chain` only when it can be written without a decoded value: a roots row exists, and the `_ends` row and
  any kind 2 closure are keyed by refs read raw. Otherwise none.

## [77] — Decision permission and audit (1026.13 Q1026-PERM)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor [1026.13](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7350854531); sibling rule
`milestone_group_decisions.hpp` l.8–9.

- §6's "permissioned" is checked by the authoritative caller before `resume`, `end_chains`, `record_marker` and
  `clear_marker` (the API scope gate, #294). A `Decision` confers no authority.
- The host stores `decision_ref` durably (`_closures`, `_ends`, `_clearances`). The decision audit carries the ref and
  `Decision.principal` (`Audit::principal`); it is memory-only until #1112 (I1026-AUD), so a decision audit derived
  from rows after a restart has no principal.
- **Gap (initial review R1026b2-6; the coordinator's decision, recorded on
  [#1112](https://github.com/Kernol12/subathon-bot-ai/issues/1112#issuecomment-7353168068)):** `audits()` derives decision audits from `_closures` and `_ends` only. A
  clearance's `decision_ref` is stored in `_clearances`, but after a restart the clearance is not listed in `audits()`
  at all, not even without its principal. Deriving it from `_clearances` is left to #1112 with the other durable
  audits.

## [78] — Withheld and undispatched jobs (1026.14 Q1026-WD)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor
[1026.14](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7351069976), K3 plus K4; specification
l.144 (persisted queued state; no blind replay); §6 step 2, C19, C25.

- **Owner jobs.** `ActionOwner` jobs are delivery-store jobs. `ActionOwner::dispatch` makes the owner's exactly-once
  claim, with the delivery store's `queued → sending` by expected revision as the reference. A claimed job is never
  dispatched again; `sending` and `outcome_unknown` jobs stay on the delivery owner's `recover()` path.
- **Recovery read.** `ActionOwner::undispatched(session)` (compatible growth, as [70]) returns the owner's jobs still
  `queued`, each with its chain and the committed unit that queued it, in committed order. Its default answers
  `nullopt`, which holds dispatch and lists it in `review()` as `HoldReason::dispatch_unavailable`; it never means
  "nothing to dispatch".
- **What is dispatched.** Only `queued` jobs of committed RULES-007 units (a `_units` row exists), in committed order,
  once each: after the unit's COMMIT in the same process, or after a restart through the recovery read. Jobs of
  rolled-back or uncommitted units are never dispatched. A `queued` job left by a crash with no marker is dispatched
  once after the restart (l.144: it was never performed).
- **Recovery read pending (R1026b2-3).** While the recovery read has not answered since startup or the last clearance,
  no job is dispatched after its COMMIT either: it stays queued and goes out from that read, in committed order. So an
  owner whose read answers `nullopt` holds every job.
- **Marker.** An uncleared restore marker holds every one of them, also across a restart (the startup rebuild uses
  the same read). After the clearance they dispatch once, in committed order (C25).
- **Limitation.** Production dispatch waits for the production `ActionOwner` adapter; no production adapter exists in
  RULES-008. [#1121](https://github.com/Kernol12/subathon-bot-ai/issues/1121) owns it, and also the general gap that no
  production code calls `dispatch_delivery_job` for other owners' queued jobs (1026.14 points 4 and 6).

## [79] — A qualified `resume` (1026.17 Q1026-RES)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor [1026.17](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7352453501); initial review
R1026b2-1.

- **Old:** `resume(const std::string &attempt_unit, const Decision &)`. Attempt refs are per chain (§3), and every first
  unit's first attempt is `U1`, so the unit alone did not name one held item.
- **New, in place:** `resume(const HeldItem &, const Decision &)`. It names the held item as `review()` lists it: its
  chain key, or for a first unit without a roots row its receipt, and its `attempt_unit`. An item that does not match a
  held one is `not_offered`; it never resolves to another chain. There is no second form: the only callers are
  #1026's own suites, and #294 will be the first production caller.

## [80] — The causes of stopped attempts (1026.17 Q1026-REL; extends [75])

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor [1026.17](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7352453501); initial review
R1026b2-5.

- The operator release of [75] covers every hold that stops automatic attempts until a restart or an operator action
  (§4 l.172–173, 1026.8 (3c)): a conflict, a repeated writer rollback (I1026-RB), an unavailable begin (R1026b1-1) and
  the group owner unable to answer inside a release unit (1026.12, T1026b1-14). A repeat holds again.
- Each `automatic_attempts_stopped` item carries its `StopCause` (`HeldItem::cause`), so the operator knows what is
  released; a held dispatch stays its own `dispatch_unavailable` item ([78]). The release's audit records the cause with
  the decision ref and the principal (`Audit::cause`), memory-only under I1026-AUD.

## [81] — Chains the core will not open (initial review R1026b2-2; extends [76])

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. 1026.11 (T1026b1-2): a
skipped chain is "visible as unavailable … never just missing".

- `review()` classifies a chain as `load()` does: its rows are selected (bounds, decoding) and opened in a scratch core.
  A chain that does not select, or that the core does not open, is a `history_unavailable` item, and `HeldItem::load`
  carries `load()`'s answer for it: `history_unavailable`, `resource_limit` or `capacity_hold`. A chain whose rows do
  not read at all carries `unavailable`, as `load()` answers then (T1026b2-F6). Offers are as [76].

## [82] — Decision writes that do not start (1026.17 Q1026-NS; writer-transactions-v1 l.170–180)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor [1026.17](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7352453501); initial review
R1026b2-7.

A decision or an owner's row (`resume`, `end_chains`, `record_marker`, `clear_marker`) whose work item does not start:
- `writer_unavailable` (a terminal writer): the host stops every chain turn until a restart and answers `unavailable`;
- `busy` (a healthy writer, no replay): `unavailable` without the stop; nothing was written, and the caller may try again;
- any other `not_started` (an exception before BEGIN, no transaction): nothing was written, so `conflict` (1026.8 (4)).

## [83] — `resume` acts only on a current offer (T1026b2-F11)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Source: the coordinator's
decision on T1026b2-F11 (Codex verification finding V1026b2-1), for this case. It settles the reading of [79]: an item
"matches a held one" as `review()` lists it now.

- `resume` acts only on an item that `review()` would list now with `Offer::resume`. Otherwise it answers
  `not_offered` and writes nothing; a chain that `load()` refuses ([81]) offers no Resume.

## [84] — A chain held by an unavailable group owner (1026.24; extends [76], [80])

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), sub-PR b2. Advisor
[1026.24](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7354731811), option (a); Codex finding
V1026b2-7; 1026.22.

- `HoldReason` grows by `groups_unavailable` (compatible growth of #1026's own header, with no production consumer). It
  applies to a rooted chain whose rows read and where nothing stopped, but `MilestonePort::staged()` is unavailable (a
  typed `nullopt`) and blocks the chain's next work: §6's restart order releases groups before pending event passes, so
  `next_work()` cannot schedule the chain, whether or not its terminality is otherwise decided. Such a chain is held
  every turn, and `review()` lists it, never leaves it out (1026.11, 1026.22).
  ([1026.28](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7355998603) replaces the earlier
  scope "terminality is unknown", and corrects 1026.27.)
- The item is listed only while `staged()` is the cause of the hold, never beside another hold reason for the same chain.
  The other reasons take precedence: an open attempt (`open_attempt`), a stop (`automatic_attempts_stopped`), unreadable
  history (`history_unavailable`) or an uncleared marker with pending events (`restore_marker`). `groups_unavailable` is
  listed only when none of them applies.
- Offers: `end_chain` only (a roots row and raw refs, as [76]); never Resume: there is no attempt to resume, and the chain
  continues by itself once `staged()` answers again. With an `_ends` row, §6 step 3 makes the groups irrelevant.
- An End chain decision records the reason the chain was listed under in its audit (`Audit::reason`), memory-only under
  I1026-AUD (1026.17 REL).
- **Audit reason** ([1026.25](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7355180997),
  T1026b2-F25): "`Audit::reason` holds the `HoldReason` the chain was listed under at decision time; `nullopt` when
  `review()` listed no item for it." This does not widen which chains `end_chains` may end (§6 and [76] stand), and it
  adds no `HoldReason` for Review or Defer group holds.
