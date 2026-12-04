# Provider credential removal storage — corrections 03 (fixture v26 identity) and 04 (authority tag 04)

SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A. This file holds correction 03 to
the v26 re-pin and correction 04 to the [SQL contract](credential-removal-sql-v1.md). The merged packet at `4f7f3485` ([credential-removal-repin-v26.md](credential-removal-repin-v26.md),
its [fixes file](credential-removal-repin-v26-fixes.md) and [rule-chain-state-v1-corrections.md](rule-chain-state-v1-corrections.md)
[65]) stays byte-stable; this sibling changes the readings below. Advisor decision
[730.17 (1 Dec)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7306820964), option (a), following
the RULES-007 precedent 776.84/776.87 (K19 in [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md)).

**Why.** #730's tests stage isolates the head-26 rows on a named fixture list (730.16, K18/K20). A
fixture build refuses every non-`fixture-` ID (`check_successor_literals`,
`server/src/sqlite_successor_entries.cpp:202–205`; K14, E36), so the fixture v26 entry carries a
`fixture-` ID and its own step digest. Under D6 as merged, `verified_v26` would never hold on that list,
and the rows that need the witness could not pass after the implementation either.

## Correction 03

- **03.1 — D6.** Old (credential-removal-repin-v26.md D6, last two sentences):

  > It is false at 24 and 25 and for any other identity at 26. The names are a routine choice.

  New:

  > It holds when the verified head's list entry carries the ID and step digest of
  > `credential_removal_v26_identity` or of `credential_removal_fixture_v26_identity`, and it is
  > false at 24 and 25 and for any other identity at 26. Fixture identities are refused in
  > production builds (`check_successor_literals`, K14/E36). The names are a routine choice.

  The implementation declares both identities in `sqlite_successor_catalog.hpp`, the fixture one
  beside `rules007_fixture_vn_identity`, and defines `verified_v26` as
  `verified_entry(head, credential_removal_v26_identity) || verified_entry(head, credential_removal_fixture_v26_identity)`,
  as `verified_rules007` does at `server/src/sqlite_writer.cpp:1490–1493`. The fixture identity is
  `{26, "fixture-provider-credential-removal-v1", <digest>}`. Its digest is a literal in production code
  that only checks the seal the #730 fixture list derives in code from v26's statements (776.87); a
  tests-stage drift row keeps the two equal.

- **03.2 — [65] witness wording.** Old ([65], "Fixture builds."):

  > In a rules_007 fixture build the list ends at fixture vN (v25), and `verified_v26` never holds.
  > Step 1 therefore behaves exactly as today there, and no rules_007 row changes.

  New:

  > In a rules_007 fixture build the list ends at fixture vN (v25), and `verified_v26` never holds.
  > Step 1 therefore behaves exactly as today there, and no rules_007 row changes. In a #730 fixture
  > build, `verified_v26` holds at fixture v26 through `credential_removal_fixture_v26_identity`
  > (correction 03.1). Fixture identities are refused in production builds (`check_successor_literals`,
  > K14/E36).

  The exact set `verified_rules007 || verified_v26` and the last-entry condition of §6 step 1 are
  unchanged.

Unchanged: every other D-, F- and [65] sentence, the DDL, the production v26 identity and values
(D3–D5) and the logical contract.

## Correction 04 (authority tag 04)

[#1083](https://github.com/Kernol12/subathon-bot-ai/issues/1083), advisor ruling 1083.1 (Q1083-1: A), from
[730.37](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7326938358) item 3. Basis: the
authority reference has three kinds, grant, role or override identity (logic l.82–83), and a received
delegated grant participates normally (logic l.24). No stored permission fact marks a grant as delegated
([sqlite-permission-graph-v1.md](sqlite-permission-graph-v1.md) §6).

- **04.1 — authority tag.** Old ([credential-removal-sql-v1.md](credential-removal-sql-v1.md) l.38–40):

  > The authority BLOB has one tag byte (01 grant, 02 role, 03 individual override, 04 delegated
  > grant) followed by a 1–4096 byte ref.

  New:

  > The authority BLOB has one tag byte (01 grant, 02 role, 03 individual override) followed by a
  > 1–4096 byte ref. Tag 04 is reserved and never written: no stored permission fact marks a grant
  > as delegated, and a received delegated grant is referenced like any other grant, under tag 01,
  > 02 or 03 (logic l.24, l.82–83; sqlite-permission-graph-v1 §6). A retained audit row carrying
  > tag 04 is inconsistent retained data and fails closed (SQL contract, "Unknown retained tag or
  > inconsistent relation fails closed").

- **04.2 — pointer.** Old ([credential-removal-sql-v1.md](credential-removal-sql-v1.md) l.40):

  > grant) followed by a 1–4096 byte ref. Accepted UTC is signed 64-bit.

  New (the l.38–40 sentence stays as it is; only the pointer is appended to l.40):

  > grant) followed by a 1–4096 byte ref. Accepted UTC is signed 64-bit. Correction 04 in
  > [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md)
  > reserves tag 04: it is never written.

Unchanged: the DDL, its CHECK `substr(authority_ref,1,1) IN (X'01',X'02',X'03',X'04')`, its SHA-256
`1a814bb89e044696d0264bc14a1be771a0eea340cbb9dd237f19ab9dedd46781` and v26. No v26 store exists, so no
retained tag-04 row can exist.
