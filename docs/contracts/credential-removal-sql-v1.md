# Provider credential removal storage — revision 1

SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A. Specification v0.45 §10 and §16. This
contract is the physical SQL boundary of the frozen
[logical contract](credential-removal-logic-v1.md) and extends the #270
[credential storage](server-credential-storage-v1.md). Review receipts for this
revision are PR comments. Earlier receipts are linked under History.

Tags: 02.n, C4, C6 and V872-n name #941's reviewed text
([rate-sync-publication-v1.md at `d0757603`](https://github.com/Kernol12/subathon-bot-ai/blob/d075760345d8d0ae739e582768f3359339b0745f/docs/contracts/rate-sync-publication-v1.md)) and its counted Codex
verification. 776.1 is the advisor's next-free-slot rule. Plain 730.n tags are
the 26 Nov decisions; the 29 Nov decisions are linked as
[730.1–730.3 (29 Nov)](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7260646138).

Rebound (correction 01) to protected main `26dc092e`, whose v23 head is
#609's merge `58512144`. The v23 identity equals the reviewed pin `8fc6dde9`.
Frozen logical SHA 71286f02ab044ab12d75a39bc994b3d687e56674257df1c9a389fddd260dd8a2.
The step is the next free version at slot [776.1]: v25 after RATES-015 (#872)
if that lands first, otherwise v24. It is one additive entry of
`sqlite_successor_catalog()` (Catalog binding). No step binds before #943 merges.
The binding gate on #609 is met by its merge `58512144`.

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
grant) followed by a 1–4096 byte ref. Accepted UTC is signed 64-bit.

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

Resolve current principal, complete granular permission and trusted
freshness first. Check bounded intent shape and compare canonical stored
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
| Populated predecessor (v23, or v24 after #872), healthy A/B and unsupported-format C, account and audit data | All predecessor objects and rows preserve exact bytes by key/rowid. Two empty relations and two NULL-SQL indexes are added. |
| Failure after a subset of DDL | Known rollback leaves zero candidate objects and unchanged predecessor. Retry adds exactly the four objects. |
| Fresh process and exact removal | Independent fixture epochs E1 and E2 yield distinct handles at the same counter. First acceptance adds one intent and audit, A absent and B unchanged. Exact retained replay under E2 leaves B and replacement A2 unchanged. |
| Known rollback after delete and both inserts | A and B unchanged and neither new evidence row remains. Explicit resubmission is the only path to re-evaluation while original live selection is valid. |
| Lost acknowledgement, then replacement | Resolved exact receipt proves the first removal and disallows a second effect. New A2 survives. Without receipt there is no success and only an explicit still-valid resubmission can be considered. |
| Refusal or oversized unreadable input | No credential change, no accepted intent or audit. Neither raw row nor secret data is emitted. |
| Invalid handle closure | Wrong domain, malformed counter or missing original live handle cannot admit fresh work. An accepted receipt retains the original historical epoch for replay. |
| Scope names another installation | With fresh authority that passes, remove and reset each refuse typed (`invalid_input`) before selection. The credential row stays byte-identical, no intent or audit row exists, and no FK failure or rollback occurs. |
| Initialization failure | Prepare without process randomness refuses with no durable write or handle. |
| Inconsistent retained receipt | Intent without matching audit or conflicting typed disposition fails closed without repair. |
| Later retention owner removes both resolved rows | An independently prepared image without those rows and without a live handle cannot admit the old intent, even with fresh authority. No purge path is in #730. |

Rebind correction 01 records the actual merged predecessor, exact scope
decoder, opaque ID domains and bounds, limits and a scratch populated
projection. Owner-map exclusivity and recovery and historic audit closure
remain gates for the tests and implementation stages. A selected-driver
fixture must confirm the digest, prefix and limits. No production SQL in
this stage. No tests ran.

## Catalog binding

The mechanism owner is [#943](https://github.com/Kernol12/subathon-bot-ai/issues/943) (STORAGE-035). Its reviewed source
text is #941's Correction 02 (02.1, 02.4, 02.7, 02.9), section "Catalog
advance and extension point" of [`rate-sync-publication-v1.md`](https://github.com/Kernol12/subathon-bot-ai/blob/d075760345d8d0ae739e582768f3359339b0745f/docs/contracts/rate-sync-publication-v1.md).
This entry is re-pinned to #943's contract when #943 merges
([730.3, 29 Nov](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7260646138)). P2 is the position after #872's v24; P1 applies
only if #730 binds first. Values are provisional (Review packet).

| Field | Value |
| --- | --- |
| version [02.4] | Next free at slot. P2: 25. P1: 24 |
| id [02.4] | `provider-credential-removal-v1`, 30 UTF-8 bytes |
| statements [02.4] | Two, in file order: intents (1,401 UTF-8 bytes), then audit (812). Each is a statement of the DDL block without its terminal `;` and newline |
| projection [02.4] | Full catalog projection: the predecessor plus both tables and `sqlite_autoindex_subathon_credential_removal_intents_1` and `sqlite_autoindex_subathon_credential_removal_audit_1`, both with NULL SQL. P2: 301 objects. P1: 298 |
| step digest [02.4] | P2 `b0002caf4af1f34d7118e9768c18419fbab5b563e40e5565bb58595f32a965a8`. P1 `3ea7b98ea1be0a6846e035961b2e99d539b9abfc6e3182920b51be7972380f49` |
| prefix [02.4] | P2 `e19fd9b5e8dfc71fe87b94fb5aba0ffe44374c367a020f3044e22f7a6e27d6d5`. P1 `d1bcf7e27e594d77ebe547e0bcb7fb0c11c11e9692a122056f3c29362397059f` |
| P2 chain | Over #872's provisional v24 digest `add365e2…8f3a`. A change to #872's entry recomputes P2 mechanically |
| Compile check [02.4] | Digest and prefix are recomputed at list compilation and compared with these literals. Any mismatch refuses the whole list with `invalid_manifest` |
| Advance limits [02.1] | P2: versions 25, id_bytes 55, schema_objects 301, manifest_utf8_bytes 2,394,957. P1: 24, 55, 298, 2,235,129. The step adds 4,756 UTF-8 bytes over the predecessor projection: 2,213 statement bytes plus 2,543 projection growth. This entry's change re-seals them [730.3, 29 Nov] |
| Advance allowance [730.3, 29 Nov] | The advance's session budget is #943's sealed, capped allowance computed from the entry list, not the owner's `StorageLimits`. History appends run once per applied entry, in version order. The packet's scratch trace estimate for P2 is 1,247 rows and 1,412,390 bytes |
| Recognition [02.1] | Writer charge P2 10/187/1009 and 333/3802/358680, P1 10/187/1009 and 329/3759/355957. The caps 12/187/1322 and 634/7334/693858 are unchanged |
| Lifecycle [02.7, 02.9] | Nothing entry-specific. Clock exclusions, idle admission, successor fence, post-commit close and authenticated reopen are the mechanism's |
| Capability sets [C4] | The entry's change appends its version to each exact literal set present at binding: plan and bundle heads (R3) and the rate routing set (R7) |

## Catalog readers and upgrade controls

Each control builds a populated store at the protected predecessor, advances
it through head N (this entry's version) with the successor advance, reopens
it with a normal writer and calls the reader's normal entry. Refusal cases
compare the main-file digest and WAL before and after. R1–R14 follow #941's
reviewed table at main `26dc092e`.

| R | Reader (normal entry) | Version or marker check on main | Upgrade control at N |
| --- | --- | --- | --- |
| R1 | `SqliteWriter::open` → `inspect_writer_catalog` | Sealed v22+v23, head 22 or 23 | Verified head N, governing policy, a governed batch admitted. A forged row N (correct ID, wrong digest) gives `catalog_mismatch`; one past the highest entry gives `unsupported_version` [02.2]. Neither mutates |
| R2 | Clock initial staging (`sqlite_application_bundle.cpp:124`) | `verified_v22()` exact | `invalid_statement`, no rows |
| R3 | Plan finds, bundle audit, hold, reference capture | `verified_v23()` exact | The exact set gains N, never a range [C4]. Legacy and exact revisions read byte-equal to v23 |
| R4 | `SqliteMigrationRunner::enqueue` | Caller manifests above v22 refused | Canonical v22 advance `unsupported_version`, inspect refused typed. A caller manifest through N gives `invalid_manifest` before SQL |
| R5 | Clock pre-open probe (v21 manifest), guarded clock advance (compiled v22) | `clock_predecessor_version` 21 | Both `unsupported_version` from `inspect_store` [V872-3]. File unchanged |
| R6 | `inspect_v22_pre_open`, v23 donor inspection, `inspect_v23_pre_open` | Exact v22 or v23 manifests | `unsupported_version`; production `inspect_v23_pre_open` keeps `resource_limit` |
| R7 | `SqliteRateOverrideUnit` (`RateRows`) | Top row v17–v21 | #867's routing gains N only. Manual save, removal and receipt replay match v23 byte-for-byte. Needs #867 |
| R8–R13 | Modifier, refund, milestone pending, interruption, terminal partition, Contribution Review | v21-bounded checks | Mirror main's v23 result at binding [C6]; today a typed refusal |
| R14 | API host start (`api_host.cpp:1053`) | v10 manifest exactly current | `operation_refused`/`unavailable`, as at v23 |
| R15 | Credential repository: connector (`credential_storage.cpp:85–155`) and FX (`rate_credentials.cpp`) | None; exact `subathon_provider_credentials` columns | Get, put, replace and remove for A/B in both families give v23's typed results and bytes. The new relations stay empty |
| R16 | Account sessions and permission graph over `subathon_account_installation` | None; FK parent of the intents | `insert_installation` and `replace_installation_epoch` (`sqlite_account_sessions.cpp:1056–1094`) behave as at v23 with intent and audit rows present |

No other file in `server/src` or `server/dev` reads `subathon_migration_history`,
calls `verified_v2x` or calls `inspect_store`. Other repositories make schema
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
