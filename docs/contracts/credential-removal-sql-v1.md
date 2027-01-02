# Provider credential removal storage — revision 2

SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A. Specification v0.45 §10 and §16. This
contract is the physical SQL boundary of the frozen
[logical contract](credential-removal-logic-v1.md) and extends the #270
[credential storage](server-credential-storage-v1.md). Review receipts for this
revision are PR comments. Earlier receipts are linked under History.

Tags: C4, C6 and V872-n name #941's reviewed text
([rate-sync-publication-v1.md at `d0757603`](https://github.com/Kernol12/subathon-bot-ai/blob/d075760345d8d0ae739e582768f3359339b0745f/docs/contracts/rate-sync-publication-v1.md)) and its counted Codex
verification. L, A, § and E tags name #943's merged
[successor catalog](sqlite-successor-catalog-v1.md). 776.1 is the advisor's next-free-slot rule. Plain 730.n tags are
the 26 Nov decisions; the 29 Nov decisions are linked as
[730.1–730.3 (29 Nov)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7260646138).
D1–D20 are the v26 re-pin corrections in
[credential-removal-repin-v26.md](credential-removal-repin-v26.md) (correction 02).

Re-pinned (correction 02) to protected main `28124ac0`, where #943's list holds
RATES-015's v24 and RULES-007's v25. Rebound earlier (correction 01) to main
`26dc092e`, whose v23 head is #609's merge `58512144`; the v23 identity equals
the reviewed pin `8fc6dde9`.
Frozen logical SHA 71286f02ab044ab12d75a39bc994b3d687e56674257df1c9a389fddd260dd8a2.
The step is v26, the next free version at slot [776.1; L2; board.9]. It is one
additive entry of `sqlite_successor_catalog()` (Catalog binding). The binding
gates on #609 and #943 are met by their merges `58512144` and `6b4472e5`. The
logical contract's sentence that binding "waits on #609" is superseded by
Catalog binding (D11; 730.2, 29 Nov).

The DDL adds two tables and their two primary-key autoindexes with
NULL SQL. Existing credential, account, permission and accounting audit
tables and rows, including opaque unsupported credential records, stay
unchanged. No ALTER, trigger, seed, backfill or predecessor write.
The installation FK uses the existing UNIQUE installation_ref. Audit
references the exact composite intent key. There is no FK to the deleted
credential row or current session, principal revision or permission graph.
The audit preserves the authorized historical facts through the parent.
The 4096 installation bound derives from #270 credential scope.
Principal refs use existing configurable writer limits. The authority BLOB
has one tag byte (01 grant, 02 role, 03 individual override, 04 delegated
grant) followed by a 1–4096 byte ref. Accepted UTC is signed 64-bit. Correction 04 in [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md) reserves tag 04: it is never written.

## DDL

The step statements are the two statements of the following reviewed text, in
order, each without its terminal `;` and newline. The bytes of the block body are
SHA-256 `1a814bb89e044696d0264bc14a1be771a0eea340cbb9dd237f19ab9dedd46781`.

```sql
CREATE TABLE subathon_credential_removal_intents(
    installation_ref BLOB NOT NULL REFERENCES subathon_account_installation(installation_ref)
        CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
    intent_ref BLOB NOT NULL CHECK(typeof(intent_ref)='blob' AND length(intent_ref)=25
        AND substr(intent_ref,1,1)=X'01'
        AND substr(intent_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF'),
    principal_ref BLOB NOT NULL
        CHECK(typeof(principal_ref)='blob' AND length(principal_ref)>0),
    action INTEGER NOT NULL CHECK(typeof(action)='integer' AND action IN (0,1)),
    scope BLOB NOT NULL CHECK(typeof(scope)='blob' AND length(scope) BETWEEN 11 AND 16394),
    selection_ref BLOB NOT NULL CHECK(typeof(selection_ref)='blob' AND length(selection_ref)=25
        AND substr(selection_ref,1,1)=X'02'
        AND substr(selection_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF'),
    confirmation_ref BLOB CHECK(confirmation_ref IS NULL OR
        (typeof(confirmation_ref)='blob' AND length(confirmation_ref)=25
        AND substr(confirmation_ref,1,1)=X'03'
        AND substr(confirmation_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF')),
    CHECK((action=0 AND confirmation_ref IS NULL) OR
          (action=1 AND confirmation_ref IS NOT NULL)),
    PRIMARY KEY(installation_ref,intent_ref)
);

CREATE TABLE subathon_credential_removal_audit(
    installation_ref BLOB NOT NULL
        CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
    intent_ref BLOB NOT NULL CHECK(typeof(intent_ref)='blob' AND length(intent_ref)=25),
    authority_ref BLOB NOT NULL
        CHECK(typeof(authority_ref)='blob' AND length(authority_ref) BETWEEN 2 AND 4097
            AND substr(authority_ref,1,1) IN (X'01',X'02',X'03',X'04')),
    accepted_utc_ms INTEGER NOT NULL CHECK(typeof(accepted_utc_ms)='integer'),
    disposition INTEGER NOT NULL CHECK(typeof(disposition)='integer' AND disposition IN (0,1)),
    PRIMARY KEY(installation_ref,intent_ref),
    FOREIGN KEY(installation_ref,intent_ref)
        REFERENCES subathon_credential_removal_intents(installation_ref,intent_ref)
);
```

## Issuance and retained shape (730.7–.9)

Each process starts with 128 random bits drawn from the existing libsodium
randombytes service. Use one in-memory, checked positive counter under the
serialized owner for each newly issued reference. The proposed encoding is
a one-byte domain (01 intent, 02 selection, 03 confirmation), 16 epoch bytes,
and eight big-endian counter bytes. Refuse issuance if randomness is
unavailable or the counter is exhausted. The current owner map binds the
action, principal, session, exact scope, current intent, held selection and
typed confirmation. Prepare performs no durable write. No active handles
survive restart. No persistent epoch is seeded or reserved.

Consume a handle after acknowledged acceptance and suspend it after
uncertainty until resolved. Confirmed rollback may preserve it while
issuing authority and freshness remain valid. Exact committed replay
uses retained bytes and current authority, independently of the live map.
A missing receipt allows new evaluation only while the original handle
remains valid and exact. Expired or purged accepted identities cannot
be readmitted. Restoring old rows cannot reinstate the former live map.

Receipt and audit remain verifiable together until authorized deletion
under DATA-01. Any later retention owner removes both, child first, only
after outcome resolution, without reactivating a handle. Historical
principal and authority refs deliberately lack live FKs. Export may
include only independently authorized nonsecret display fields. It never
includes intent/selection/confirmation handles, canonical scope bytes,
keys, paths or credential bytes. This task supplies stored shape only.
Retention, purge, account-erasure redaction and export are later owners.

## Writer closure and retained readback

First, before authority, selection or any read of the two relations, the
writer's verified head must be in the exact set `verified_v26` (later entries
append theirs). Otherwise remove and reset refuse `unsupported_version` with no
mutation, audit or receipt, as `rule_chain_host.cpp:57` and R1, R4–R6 do (D19;
[730.7, 1 Dec](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303589027)). Then resolve current principal, complete granular permission and trusted
freshness. Check bounded intent shape and compare canonical stored
scope, action, principal, selection and confirmation exactly. The writer
validates canonical scope decoding and redundant installation identity.
Before selection, and so before any delete or intent write, the decoded
scope installation must equal the local singleton installation, as
`local_installation` requires for connector intake. A mismatch refuses
typed as invalid scope (`invalid_input`) with no mutation, so no FK
failure or rollback is reached ([730.1, 29 Nov](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7260646138)).
Validate reference domains, exact retained byte lengths and positive
signed-64 counter fields. Unknown retained tag or inconsistent relation
fails closed. The epoch bytes are historical identity for accepted replay.
Only fresh admission checks current map and process epoch.
Scope equality stays in the writer because it already decodes and
validates the entire canonical scope, including its installation field.
It verifies
exact audit closure and action/disposition agreement (0 remove, 1 reset)
before returning a retained result. The disposition is intentionally redundant. A collision discloses no other receipt.

For a fresh attempt, exact credential selection is private owner data.
Bound metadata before materializing any row. The writer rechecks record
shape, bytes and eligibility under the same serialized unit as exact-scope
delete. The record bytes, key material and their fingerprints do not enter
either new relation. Append the canonical intent and accepted audit only
for the staged exact deletion, sharing its COMMIT. Both rows act as a
success witness only after authoritative acknowledged completion or
resolved exact readback. A missing or malformed audit is invalid retained
data. No success claimed from absence alone. No provider operation.

## Independent populated cases

| Case | Expected |
| --- | --- |
| Populated predecessor (v25, and the same store at v23 and at built v24, D9), healthy A/B and unsupported-format C, account and audit data | All predecessor objects and rows preserve exact bytes by key/rowid. Two empty relations and two NULL-SQL indexes are added. |
| Failure after a subset of DDL | Known rollback leaves zero candidate objects and unchanged predecessor. Retry adds exactly the four objects. |
| Fresh process and exact removal | Independent fixture epochs E1 and E2 yield distinct handles at the same counter. First acceptance adds one intent and audit, A absent and B unchanged. Exact retained replay under E2 leaves B and replacement A2 unchanged. |
| Known rollback after delete and both inserts | A and B unchanged and neither new evidence row remains. Explicit resubmission is the only path to re-evaluation while original live selection is valid. |
| Lost acknowledgement, then replacement | Resolved exact receipt proves the first removal and disallows a second effect. New A2 survives. Without receipt there is no success and only an explicit still-valid resubmission can be considered. |
| Refusal or oversized unreadable input | No credential change, no accepted intent or audit. Neither raw row nor secret data is emitted. |
| Invalid handle closure | Wrong domain, malformed counter or missing original live handle cannot admit fresh work. An accepted receipt retains the original historical epoch for replay. |
| Scope names another installation | With fresh authority that passes, remove and reset each refuse typed (`invalid_input`) before selection. The credential row stays byte-identical, no intent or audit row exists, and no FK failure or rollback occurs. |
| Head without the relations (22–25 under a v26 build) | Remove and reset refuse `unsupported_version` before authority or selection, with or without fresh authority. No credential change, intent, audit or receipt; the store is unchanged (D19). |
| Initialization failure | Prepare without process randomness refuses with no durable write or handle. |
| Inconsistent retained receipt | Intent without matching audit or conflicting typed disposition fails closed without repair. |
| Later retention owner removes both resolved rows | An independently prepared image without those rows and without a live handle cannot admit the old intent, even with fresh authority. No purge path is in #730. |

Rebind correction 01 records the exact scope decoder, opaque ID domains and
bounds. The v26 re-pin (D3–D5, D14) records the merged predecessor, limits and a
scratch populated projection. At binding, validate the actual merged
predecessor, limits, allowance and populated projection against main (D10).
Owner-map exclusivity and recovery and historic audit closure
remain gates for the tests and implementation stages. A selected-driver
fixture must confirm the digest, prefix, limits and allowance. No production SQL in
this stage. No tests ran.

## Catalog binding

The mechanism is [#943](https://github.com/Kernol12/subathon-bot-ai/issues/943)'s merged
[successor catalog](sqlite-successor-catalog-v1.md) (STORAGE-035, r5 with K17–K20). Its
reviewed source text was #941's Correction 02; 02.4 maps to L1–L4, 02.1 to §4, §5 and
A1–A5, and 02.7/02.9 to §6–§8 (D2). The 730.3 (29 Nov) criteria hold there (A4, L3, L7, §5).
Values are provisional and re-derived for v26 (D3–D5, D14).

| Field | Value |
| --- | --- |
| version [L2] | 26: appended last after RULES-007's v25, the highest entry on main (D1) |
| id [L1] | `provider-credential-removal-v1`, 30 UTF-8 bytes |
| statements [L1] | Two, in file order: intents (1,401 UTF-8 bytes), then audit (812). Each is a statement of the DDL block without its terminal `;` and newline |
| projection [L1] | Full catalog projection: the sealed v25 projection (338) plus both tables and `sqlite_autoindex_subathon_credential_removal_intents_1` and `sqlite_autoindex_subathon_credential_removal_audit_1`, both with NULL SQL. 342 objects |
| step digest [L3] | `bdeed1cfe9817340010c1ec674c89bfbfd8745cad79b0ffa80aa449f1422f742` |
| prefix [L1, L3] | `482b1541eaa427b60e6a29dc078883f1e1555d037b6427c36df9bbb519a958c4` |
| Chain | Over the sealed v24 `add365e2…8f3a` and v25 `4a39e8ae…edf2`. A change to either entry recomputes v26 mechanically |
| Compile check [L3, L4, L7] | Digest and prefix are recomputed at list compilation and compared with these literals. Any mismatch refuses the whole list with `invalid_manifest`, and the shipped-list gate (E01) refuses the merge |
| Advance limits [§4] | Re-sealed at N = 26: versions 26, id_bytes 55, schema_objects 342, manifest_utf8_bytes 2,607,624. The step adds 4,756 UTF-8 bytes over the predecessor projection: 2,213 statement bytes plus 2,543 projection growth. This entry's change re-seals them [730.3, 29 Nov] |
| Advance allowance [§5; 730.3, 29 Nov] | The advance's session budget is #943's sealed, capped allowance computed from the entry list, not the owner's `StorageLimits`. History appends run once per applied entry, in version order (A4). Re-sealed at N = 26: statements 39, width 3,564, rows 1,668, value bytes 1,890,755, within the caps |
| Recognition [L6] | Writer charge at 26: 10/187/1009 and 375/4301/401875. The caps 12/187/1322 and 634/7334/693858 are unchanged |
| Lifecycle [§6–§8] | Nothing entry-specific. Clock exclusions, idle admission, successor fence, post-commit close and authenticated reopen are the mechanism's |
| Witness [L5] | `credential_removal_v26_identity` and the exact `CatalogWriterAccess::verified_v26` (D6) |
| Capability sets [L5; C4] | The entry's change appends `verified_v26` to each exact set that holds at v25: `routed_successor` (R7–R13, R18), the plan and bundle gates (R3) and `rate_sync_relation` once RATES-016 is on main (D7, D20). The RULES-007 host gate is D15 |

## Catalog readers and upgrade controls

Each control builds a populated store at each predecessor head of D9 (v25,
built v24, v23), advances it through head N = 26 with the successor advance,
reopens it with a normal writer and calls the reader's normal entry. Refusal cases
compare the main-file digest and WAL before and after. R1–R14 follow #941's
reviewed table, re-checked at main `28124ac0` (D8).

| R | Reader (normal entry) | Version or marker check on main | Upgrade control at N |
| --- | --- | --- | --- |
| R1 | `SqliteWriter::open` → `inspect_writer_catalog` | Sealed v22, v23 and list entries, heads 22–25 | Verified head N, governing policy, a governed batch admitted. A forged row N (correct ID, wrong digest) gives `catalog_mismatch`; one past the highest entry gives `unsupported_version` [02.2]. Neither mutates |
| R2 | Clock initial staging (`sqlite_application_bundle.cpp:106`) | `verified_v22()`, or routed heads 23–25 on an empty store (ruling 1296.1) | `invalid_statement`, no rows |
| R3 | Plan finds, bundle audit, hold, reference capture | `verified_v23`, `verified_v24` or `verified_rules007` | The exact set gains `verified_v26`, never a range [L5; C4]. Legacy and exact revisions read byte-equal to v25 |
| R4 | `SqliteMigrationRunner::enqueue` | Caller manifests above v22 refused | Canonical v22 advance `unsupported_version`, inspect refused typed. A caller manifest through N gives `invalid_manifest` before SQL |
| R5 | Clock pre-open probe (v21 manifest), guarded clock advance (compiled v22) | `clock_predecessor_version` 21 | Both `unsupported_version` from `inspect_store` [V872-3]. File unchanged |
| R6 | `inspect_v22_pre_open`, v23 donor inspection, `inspect_v23_pre_open` | Exact v22 or v23 manifests | `unsupported_version`; production `inspect_v23_pre_open` keeps `resource_limit` |
| R7 | `SqliteRateOverrideUnit` (`RateRows`) | Top row v17–v21; `routed_successor`; `rate_sync_relation` | `routed_successor` and `rate_sync_relation` gain `verified_v26` only (D7, D20). Manual save, removal and receipt replay match v25 byte-for-byte. Sync read (F11): on a v26 copy of RATES-016's base with store A's closure, as in I016A-1 (`tests/qt/rates_016/rules007_control.cpp`), `rate_sync_relation` holds, `head()` returns snapshot bytes equal to `s1`'s, and the X24-style sync occurrence on store B's manual decision refuses `invalid_retained_data` |
| R8–R13 | Modifier, refund, milestone pending, interruption, terminal partition, Contribution Review | v21-bounded checks; `routed_successor` | Mirror main's result at v25 through `routed_successor` [C6; D7] |
| R14 | API host start (`api_host.cpp:1053–1062`) | v10 manifest exactly current | `operation_refused`/`unavailable`, as at v25 |
| R15 | Credential repository: connector (`credential_storage.cpp:85–155`) and FX (`rate_credentials.cpp`) | None; exact `subathon_provider_credentials` columns | Get, put, replace and remove for A/B in both families give v25's typed results and bytes. The new relations stay empty |
| R16 | Account sessions and permission graph over `subathon_account_installation` | None; FK parent of the intents | `insert_installation` and `replace_installation_epoch` (`sqlite_account_sessions.cpp:1056–1094`) behave as at v25 with intent and audit rows present |
| R17 | RULES-007 host `start()` (`rule_chain_host.cpp:56–58`) | `verified_rules007` and the RULES-007 step last | Exact set `verified_rules007 \|\| verified_v26` and the list's last entry ([65], D15–D17); `advance()` per D16 |
| R18 | Clock follow `governed_checkpoint` (`sqlite_clock_follow.cpp:224–230`) through `SqliteApplicationBundleStore::stage` | `routed_successor`; other governing heads refuse the unit at its first routed check, the financial history class (`sqlite_application_bundle_access.cpp:1439`, `sqlite_financial_catalog.hpp:46–47`): rolled back, `work_exception`, no response, store unchanged; I834I-6's `sql_failure` is `governed_checkpoint`'s own result and is reached only when the financial check routes | E12's populated-store shape (W1's clock checkpoint and evidence at v22, then v23) on STORAGE-003's W2–W4 seed (receipt 1, contribution 0, plan F), the only shipped non-financial staging fixture; preconditions asserted before the advance, brought to 25 (D9) and to 26. The same non-financial bundle is staged at each head with the same inputs. Each stage commits, appends exactly one `subathon_clock_evidence` root row and moves the `subathon_clock_checkpoint` slot. Those two clock rows are byte-equal between 26 and 25, and every other clock row is unchanged. Every ordinary row the selected bundle writes is byte-equal between 26 and 25, for example the application state rows, the `subathon_app_operations`, `subathon_app_results` and `subathon_app_audit` rows and the `subathon_app_head` token update (`sqlite_application_bundle_access.cpp:1591–1603`, `:1677–1690`, `:1724–1732`) (F10, F13, F17) |

No other file in `server/src` or `server/dev` reads `subathon_migration_history`
or calls `inspect_store`, a `verified_*` witness or `routed_successor`, apart from
#943's mechanism and manifest declarations. Other repositories make schema
assumptions only, and the populated byte-equality oracle covers them.

## Review packet

Rebind correction 01 is kept untracked in the stage worktree under
`build/SESSION-016/rebind-author/`. It holds the difference table, the reader
census, the budget arithmetic and the scratch probe.

| Packet file | SHA-256 |
| --- | --- |
| `rebind-correction-01.md` | `0bf8f6c51285278aefb6f54425dc35e5a5283717335157bdb968b797c57e109a` |
| `sql-contract.md` (rebound source of this contract) | `348bf69c1d436afdc67cf482d9c883f654449aba2da441682c8931389a7504b2` |
| `credential-removal.sql` | `1a814bb89e044696d0264bc14a1be771a0eea340cbb9dd237f19ab9dedd46781` |
| [`credential-removal-logic-v1.md`](credential-removal-logic-v1.md) (frozen logical contract, tracked) | `71286f02ab044ab12d75a39bc994b3d687e56674257df1c9a389fddd260dd8a2` |
| `probe/catalog_probe.py` | `00e05269a249b65f1874a54f01db6ecd6c3c7c55306954ee6787b22dcda63b14` |
| `probe/catalog-probe-output.txt` | `9f3fe06c88a11e49594210d9ffa9ef04a781a2d6413c602c80a8e23ea4cc0d40` |
| `probe/r872-publication-occurrence.sql` | `3b80b74c3bc798d0450bdfb0fc7210e41fb85e34882493f334e689d0e393a121` |

## History

- [Advisor decisions 730.1–730.3](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7189744955),
  [730.4–730.6](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7189810992) and
  [730.7–730.9](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7190010965) (2026-11-26).
- [Tier A logical contract closing](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7189932722) (2026-11-26):
  `contract.md` `71286f02…dd8a2` against `aca04e43`.
- [Tier A slot-independent SQL design approval](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7190067428)
  (2026-11-26): `sql-contract.md` `ce87db01…c961` and `credential-removal.sql`
  `1a814bb8…6781` against `8fc6dde9`.
- [Advisor decisions 730.1–730.3 (29 Nov)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7260646138) and
  [owner decision 730.4 (29 Nov)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7261089385): rebind accepted;
  installation check, logical contract kept byte-identical, mechanism criteria on #943.
- Revision 1 frozen at `cc809e08` (PR #947, body `14afc3b2…`, merged `8c48abbf`). Revision 2
  is the v26 re-pin (correction 02, D1–D14, re-pin r2 D15–D20 for
  [730.6–730.8 (1 Dec)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303589027), fix rounds 1 and 1b F1–F7 for [730.9 (1 Dec)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303885384)
  and Codex fix rounds 1 to 3 F8–F19 for [730.10 (1 Dec)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7304705791) in
  [credential-removal-repin-v26.md](credential-removal-repin-v26.md) and
  [credential-removal-repin-v26-fixes.md](credential-removal-repin-v26-fixes.md); advisor board.9).
- R18-C1 (correction of R18's refusal column) and R18-R2 (reading of its store) for
  [advisor 730.32 (1 Dec)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7322575622), tests PR2d.
- Correction 05 (refusal categories of the logical contract; 730.37 item 4, 1083.3 and
  [730.38](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7429267689)) in
  [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md).
- Correction 06 (slot-domain classes and session mapping; R730H-2 and R730H-4 under
  [730.39](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7429622638)) in
  [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md).
- Correction 07 (graph-failure table, in-domain wording of 06.1, projection limits; Codex V730P3A-2/-3/-6 under
  [730.42](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7429943542)) in
  [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md).
- Correction 08 (check order with caller-input validation first, evaluator mapping, key-failure position; C730P3A-1
  and C730P3A-5 under [730.43](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7430418585) and
  [730.44](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7430448417)) in
  [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md).
- Correction 09 (step 6 per operation, step-1 action and confirmation-presence checks, unresolved and broken
  intents, rates citation range; R730H3R-1 to R730H3R-4 under
  [730.45](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7430699774) and the step matrix under
  [730.46](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7430766310)) in
  [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md).
- Correction 10 (full canonical replay, undecodable-row order, step-7 continuation, suspended scope; V730P3A-10 to
  V730P3A-14 under [730.47](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7431044370) and
  [730.48](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7431073659)) in
  [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md).
- Correction 11 (composition invariant after an uncertain outcome; 10.4 corrected; V730P3A-17 and R730H5R-1 under the
  owner's decision HH = A, recorded by advisor 730.50) in
  [credential-removal-repin-v26-corrections.md](credential-removal-repin-v26-corrections.md).
