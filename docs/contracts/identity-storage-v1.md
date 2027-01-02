# Identity storage — migration contract v1 (schema v27)

ACCESS-001a ([#1387](https://github.com/Kernol12/subathon-bot-ai/issues/1387)), Part 1 under
advisor decision 1387.1 (#1387 comment 7764165463). Class careful, module storage. Source base
main `d367c4a129bee7d322ec977ecd2886bc94cd5fb1`. This contract is the physical form of
[identity enrollment](identity-enrollment-v1.md) §2 (its row N2): the DDL of T1–T5, the schema
version number and its migration. It uses the merged
[successor catalog](sqlite-successor-catalog-v1.md) (tags L, §4, §5, §8a FS) unchanged and the
pinned-head pattern of advisor decision 1046.15 Q4 (#1046 comment 7749868775). No existing
contract changes.

## 1. Scope

| Row | Rule |
| --- | --- |
| S1 | In scope: the five tables, the v27 successor entry with its digest, prefix and seals, the exact witness `verified_v27` at the exact-head gates, the pinned-head moves and the migration rows on real SQL. |
| S2 | Not in scope (1387.1 S3, moved to #1401 ACCESS-001b): the SQL `DirectoryPort`, the `GuardedProducers` for `issue_setup` and `initial_owner` (P7–P9, P11–P14), the P15 generator, the host seam and the producer rows, the M1 username rows and the M1 refused-selection outcome. |
| S3 | Nothing in this step reads or writes the five tables at run time. No existing reader reads them, so the step is additive: every read that holds at v26 holds at v27 with the same result. |

## 2. Position

| Row | Rule |
| --- | --- |
| P1 | The step is **v27**, appended last after ACCT-012's v26 (`acct012_v26_identity`, #1046). L2: the highest version on main is 26, there are no reserved versions, and session_016's v27 exists only in its fixture list (1387.1 Step 0). |
| P2 | Step ID `identity-enrollment-storage-v1`. It is valid under `valid_id(id, 128)`, unique against v1–v26 and carries no `fixture-` prefix (L1, L4). |
| P3 | The step's statements are the five `CREATE TABLE` statements of §3, in that order. A production store reaches v27 only through the guarded advance (catalog §6–§8) or the fresh-store entry (FS1–FS9); nothing else writes the history row. |

## 3. DDL

Encodings used by the CHECKs:

| Column | Values |
| --- | --- |
| `subathon_identity_enrollment_control.bootstrap` | `0` open, `1` closed (T2) |
| `subathon_identity_recovery_codes.status` | `0` live, `1` used (T4; only ACCESS-005 writes `1`) |
| `subathon_identity_directory.normalization` | `1`, normalization version 1 (U2) |
| `subathon_identity_security_audit.category` | ASCII text; this contract names `setup_code_issued` and `initial_owner_enrolled` (T5); [overlay-grants-v1](overlay-grants-v1.md) §5 names three more, [http-api-streamelements-setup-v1](http-api-streamelements-setup-v1.md) §5 two and [rate_sync.hpp](../../server/src/rate_sync.hpp) one (`rate_configure_provider_accepted`) |

Statement 1 (T1, username directory):

```sql
CREATE TABLE subathon_identity_directory(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), username_key BLOB NOT NULL CHECK(typeof(username_key)='blob' AND length(username_key) BETWEEN 3 AND 32 AND instr(username_key,X'00')=0 AND CAST(username_key AS TEXT) GLOB '[a-z0-9]*' AND CAST(username_key AS TEXT) NOT GLOB '*[^a-z0-9._-]*'), normalization INTEGER NOT NULL CHECK(typeof(normalization)='integer' AND normalization=1), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), binding_ref BLOB NOT NULL CHECK(typeof(binding_ref)='blob' AND length(binding_ref) BETWEEN 1 AND 4096), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,username_key), UNIQUE(installation_ref,account_ref), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_accounts(installation_ref,account_ref))
```

Statement 2 (T2, enrollment control):

```sql
CREATE TABLE subathon_identity_enrollment_control(installation_ref BLOB NOT NULL PRIMARY KEY CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), bootstrap INTEGER NOT NULL CHECK(typeof(bootstrap)='integer' AND bootstrap IN (0,1)), code_digest BLOB CHECK(code_digest IS NULL OR (typeof(code_digest)='blob' AND length(code_digest)=32)), code_issued_utc_ms INTEGER CHECK(code_issued_utc_ms IS NULL OR typeof(code_issued_utc_ms)='integer'), code_expires_utc_ms INTEGER CHECK(code_expires_utc_ms IS NULL OR typeof(code_expires_utc_ms)='integer'), CHECK((code_digest IS NULL)=(code_issued_utc_ms IS NULL) AND (code_digest IS NULL)=(code_expires_utc_ms IS NULL)), CHECK(code_digest IS NULL OR code_issued_utc_ms<code_expires_utc_ms), CHECK(bootstrap=0 OR code_digest IS NULL), FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

Statement 3 (T3, recovery set):

```sql
CREATE TABLE subathon_identity_recovery_sets(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,account_ref), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_accounts(installation_ref,account_ref))
```

Statement 4 (T4, recovery code):

```sql
CREATE TABLE subathon_identity_recovery_codes(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), selector BLOB NOT NULL CHECK(typeof(selector)='blob' AND length(selector)=6 AND instr(selector,X'00')=0 AND CAST(selector AS TEXT) NOT GLOB '*[^0-9A-HJKMNP-TV-Z]*'), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1), verifier BLOB NOT NULL CHECK(typeof(verifier)='blob' AND length(verifier) BETWEEN 1 AND 127), status INTEGER NOT NULL CHECK(typeof(status)='integer' AND status IN (0,1)), PRIMARY KEY(installation_ref,selector), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_identity_recovery_sets(installation_ref,account_ref))
```

Statement 5 (T5, security audit):

```sql
CREATE TABLE subathon_identity_security_audit(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal>=1), category TEXT NOT NULL CHECK(typeof(category)='text' AND length(category) BETWEEN 1 AND 64), operation_ref BLOB NOT NULL CHECK(typeof(operation_ref)='blob' AND length(operation_ref) BETWEEN 1 AND 4096), actor_ref BLOB CHECK(actor_ref IS NULL OR (typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND 256)), target_ref BLOB CHECK(target_ref IS NULL OR (typeof(target_ref)='blob' AND length(target_ref) BETWEEN 1 AND 256)), subject_ref BLOB CHECK(subject_ref IS NULL OR (typeof(subject_ref)='blob' AND length(subject_ref) BETWEEN 1 AND 4096)), utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'), PRIMARY KEY(installation_ref,ordinal), FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

The statement byte lengths are 973, 985, 584, 826 and 956 (UTF-8, all ASCII).

## 4. Mapping to the logical relations

| Row | Relation | Physical rule and its source |
| --- | --- | --- |
| D1 | T1 | Primary key (installation, username key): one key names one account. `UNIQUE(installation_ref,account_ref)`: one account has at most one key. The key CHECK restates U1 on the folded bytes of U2: 3–32 bytes, no NUL, first byte `a`–`z` or `0`–`9`, every byte `a`–`z`, `0`–`9`, `.`, `_` or `-`. `normalization` is 1 (U2). The account must exist in `subathon_accounts` (foreign key). |
| D2 | T2 | One row per installation (primary key). The code is all three of digest, issued and expiry or none of them; a present code has issued < expiry; a closed record (`bootstrap` 1) holds no code. The digest is 32 bytes, the unkeyed BLAKE2b-256 of V2. The installation must exist in `subathon_account_installation`. |
| D3 | T3 | One set per (installation, account) (primary key); `generation` ≥ 1. The account must exist in `subathon_accounts`. |
| D4 | T4 | The selector is unique per installation (primary key) and is 6 symbols of alphabet A (V3: `0`–`9` and the Crockford letters without I, L, O and U). The verifier is 1–127 bytes (V3, GE L0). The code's (installation, account) must have a T3 set (foreign key). |
| D5 | T5 | Primary key (installation, ordinal), ordinal ≥ 1. The columns are exactly T5's: no code, password, verifier or digest column. `actor_ref` is an account reference or NULL. For `setup_code_issued`, `initial_owner_enrolled` and `owner_permissions_provisioned` (described in [combined_permissions.hpp](../../server/include/subathon/server/combined_permissions.hpp)), `target_ref` is an account reference or NULL and `subject_ref` is an opaque reference or NULL. For the other categories both are what their contract says: [overlay-grants-v1](overlay-grants-v1.md) §5, [http-api-streamelements-setup-v1](http-api-streamelements-setup-v1.md) §5 and [rate_sync.hpp](../../server/src/rate_sync.hpp) for the rate settings. |
| D6 | All | References are non-empty BLOBs. Installation references are non-empty; account references are 1–256 bytes, the account cap of the local credential table (`sqlite-account-sessions-v1.md:79`); revision, binding, operation and subject references are 1–4,096 bytes, the store's reference cap (`sqlite-account-sessions-v1.md:163`). UTC values are INTEGER milliseconds. Every CHECK tests `typeof` on the stored value: a BLOB column refuses TEXT, and an INTEGER column refuses REAL and non-numeric TEXT (SQLite stores numeric TEXT as INTEGER first). |

The physical form decides no producer behaviour. Which outcome a producer returns when a CHECK
or a key refuses a write belongs to the producer's own contract (#1401).

Stored values that the #1401 producers generate (revision 1, advisor 1401.3 Q4):

| Row | Relation | Stored value |
| --- | --- | --- |
| D7 | Accounts, T1 | A new M1/M2 account's reference is P15's candidate: 64 lowercase hex characters (`0`–`9`, `a`–`f`) of 32 bytes from the system random source. |
| D8 | T1 | P7 generates `binding_ref` and `revision_ref` for each row it inserts, each in D7's format and drawn separately. |
| D9 | T2, T3, T5 | #1409: P9 draws a new T2 `revision_ref` at each transition and P13 one T3 `revision_ref`; P14 draws one `operation_ref` per bound execution (one stage body), shared by its appends. Each is in D7's format. |
| D10 | T5 | #1409: `ordinal` is the installation's highest ordinal + 1 (1 for the first row); `utc_ms` is the stage UTC that the seam binds (1401.3 Q2); an empty actor, target or subject is stored as NULL. |

## 5. Schema objects and identity

The step adds 11 objects to the v26 projection (346 objects), so the v27 projection has 357.
Each autoindex has NULL SQL.

| Type | Name | Table |
| --- | --- | --- |
| table | `subathon_identity_directory` | same |
| index | `sqlite_autoindex_subathon_identity_directory_1` | `subathon_identity_directory` |
| index | `sqlite_autoindex_subathon_identity_directory_2` | `subathon_identity_directory` |
| table | `subathon_identity_enrollment_control` | same |
| index | `sqlite_autoindex_subathon_identity_enrollment_control_1` | `subathon_identity_enrollment_control` |
| table | `subathon_identity_recovery_sets` | same |
| index | `sqlite_autoindex_subathon_identity_recovery_sets_1` | `subathon_identity_recovery_sets` |
| table | `subathon_identity_recovery_codes` | same |
| index | `sqlite_autoindex_subathon_identity_recovery_codes_1` | `subathon_identity_recovery_codes` |
| table | `subathon_identity_security_audit` | same |
| index | `sqlite_autoindex_subathon_identity_security_audit_1` | `subathon_identity_security_audit` |

| Row | Value |
| --- | --- |
| I1 | Identity `access001a_v27_identity{27, "identity-enrollment-storage-v1", <I2>}` next to the other identities (`sqlite_successor_catalog.hpp`). The name is a routine choice. |
| I2 | Step digest (`migration_content_sha256` over the version, the ID, the five statements and the v27 projection): `1dc0fef2b6428899c71bfa37d56135b22858591fb18581cb300bde62e851e61e`. |
| I3 | Prefix (SHA-256 of the raw step digests v1–v26, then I2): `4755fcaba7a47bada4c0735f3ddb8ae8a930602ea5b09bc204cc7918fbf9d0c0`. |
| I4 | `MigrationLimits` at N = 27 (§4): {27, 55, 357, 2,801,882}. |
| I5 | Allowance at N = 27 (§5): statements 48, width 3,564, rows 2,045, value bytes 2,323,928; all maxima at h = 23, within the caps 256/65,536/4,096/4,194,304. |
| I6 | Fresh-store allowance (FS6): statements 213 = 4 + 3 + (173 + 27) + 6, width 8,804, rows 389 = 2 + (357 + 27 + 3), value bytes 417,615. The v1–v27 schedule has 173 statements. |
| I7 | Recognition (L6): at head 27 the charge stays within the unchanged caps {12, 1,322, 634, 7,334, 693,858}. Its row field is 391: E27's 324 at head 23 plus 63 schema rows and 4 history rows, as storage_021 R1 derives v24's. |

Each value is re-derived by L3 at first use, and E01 checks them in required CI (L7). The
author derived I2–I6 with a script that first reproduced the shipped v26 digest, prefix and
seals exactly; a reviewer re-derives them from §3, not from that script.

## 6. Witness and exact-head gates

> **2 January 2027 (#738):** the v27 witness, W1 to W4 and the rows on format 1 are history. K25 of [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md) says what holds now.

| Row | Rule |
| --- | --- |
| W1 | `CatalogWriterAccess::verified_v27` on the `verified_entry` pattern (`sqlite_writer.cpp:1706`): true only at head 27 with the I1 ID and the I2 digest; false at 26, at 28 and for any other identity at 27. |
| W2 | Every exact set on main that holds at v26 gains `verified_v27`, never a range or `>=` (L5): `routed_successor` (`sqlite_successor_readers.hpp:19`); `rate_sync_relation` (`:30`); the two plan gates (`sqlite_application_plans.cpp:451`, `:483`); the bundle audit gate (`sqlite_application_bundle_access.cpp:309`); `settlement_carriers` (`sqlite_row_values.cpp:252`), because the v26 side tables exist at exactly {26, 27}. |
| W3 | The RULES-007 host's `current_head` (`rule_chain_host.cpp:56–68`): the verified head is in the exact set `verified_rules007 ∨ verified_v26 ∨ verified_v27` and is the list's last entry. Under the v27 list a store at v26 is no longer current and is refused as v25 was under the v26 list (1046.14). |
| W4 | `verified_v22` to `verified_v26` and `verified_rules007` stay exact and unchanged. |

## 7. Migration paths

| Row | Path and result |
| --- | --- |
| M1 | A store at v26 advances to 27: one statement batch, one history row 27 (I1 ID, I2 digest), report head 27, applied 1. Reopened through the shipped writer it is at 27, and its catalog equals the fresh store's at 27. |
| M2 | Stores at 23, 24 and 25 advance through every entry above their head in version order, now ending at 27; applied grows by one. |
| M3 | Fresh install (FS1–FS9): the empty file reaches 27 directly with 27 history rows. |
| M4 | Recognition (catalog §7.6): a forged row 27 (the I1 ID with another digest) is `catalog_mismatch`; a head 28 is `unsupported_version`. |
| M5 | Every pre-existing row and object keeps its bytes; the step adds only the §5 objects and history row 27. |

## 8. Pinned-head moves (1046.15 Q4)

Existing rows that pin the production head move with it, and only these kinds of move are made:

- the production head N 26 → 27 and its derived values: the list size 3 → 4, the
  statement count 168 → 173, the FS6 seal {207, 8,804, 377, 405,862} → I6, history row 27,
  the head reported or read back, and the latest entry's literals;
- a fixed older head (RULES-007's v25, ACCT-012's v26) is kept by building it on a stopped store
  outside the writer (776.95 pattern); the row's assertions stay as they were.

Each moved assertion is recorded with file, line, old token and new token in the tests stage's
evidence. Any other change to an existing assertion is out of scope.

## 9. Migration rows (tests stage)

New suite `access-001a` on real SQL; expected values come from §3–§7, never from the code.

| Row | Case | Expected |
| --- | --- | --- |
| A1 | The production list's last entry | Version 27, ID, digest and prefix equal I1–I3 as whole tokens; probes: versions 26 and 28, the ID with a suffix, upper case and empty, each refused by one assertion |
| A2 | Fresh store | Head 27, history rows 1–27 with row 27 = (27, ID, digest), no row 28; each table's stored SQL equals its §3 statement; the six autoindexes exist with NULL SQL; name probes as in A1 |
| A3 | Built v26 store, advanced | Report head 27, applied 1; reopened at 27; history and catalog equal A2's |
| A4 | Shapes | Columns (name, declared type, not null, primary-key position), indexes and foreign keys of the five tables, as in §3 |
| A5 | Constraints on a stopped copy | One accepted row per table; each CHECK and each foreign key of §4 refuses its violating row |
| A6 | Exact-head gates | `routed_successor`, `rate_sync_relation` and `settlement_carriers` hold at 27 and at a built 26 (W2); `verified_v27` is true at 27 and false at a built 26 (W1) |
| A7 | RULES-007 host | `start()` on an empty store at a built 26 under the v27 list answers `unsupported_version`; at 27 it answers `none` (W3) |
| A8 | Recognition | Head 27 is recognized; the charge is within the caps and its row field is 391 (I7) |
