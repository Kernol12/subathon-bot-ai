# Guarded enrollment and recovery host — proposal v1, revision 2

APICONTRACT-003; identity `subathon.guarded-enrollment-recovery.v1`.
Authority: specification v0.45 §10, AUTH-01/02/08/10, SERVER-01, TEST-04/05.
Source base main `3af39aa4beac805a8311fe8ba7360ef9a9a31a89` (#603 rebase; revision 1: `55913bc4`, claim `2b58197`).
DOCUMENT ONLY: additive internal port obligations and independent examples. No executable API,
schema, route, policy producer, tests or runtime approval follows. Revision 2 is a rebase, a trim
(advisor 603.1) and corrections C603-1–4 (advisor 603.2); cite row IDs (A, P, M, G, S, F, O, T, W, L, D, K, X, ER, Z), not line numbers.

## 1. Imports and actual operation audit

Import the COMPLETE [host lifecycle](api-host-lifecycle-v1.md) with its corrections ([1](api-host-lifecycle-v1-corrections.md), [2](api-host-lifecycle-v1-corrections-2.md)),
[host boundary](api-host-lifecycle-boundary-v1.md),
[host-auth continuations](host-auth-continuations-v1.md) with its Correction AK, its [rebase](host-auth-continuations-v1-rebase.md) and rebase corrections ([1](host-auth-continuations-v1-rebase-corrections.md), [2](host-auth-continuations-v1-rebase-corrections-2.md), [3](host-auth-continuations-v1-rebase-corrections-3.md)),
[account ingress R2](account-ingress-v1.md), [transport R2](session-transport-v1.md),
[writer](sqlite-writer-v1.md), [writer work](writer-transactions-v1.md),
[account store](sqlite-account-sessions-v1.md),
[password logical](password-hashing-v1.md), [password API](password-hashing-api-v1.md),
[session supplier](session-resolution-v1.md), [session lifecycle](session-lifecycle-v1.md),
[clock](session-clock-v1.md) and [local-login authority](local-login-authority-v1.md) unchanged.
Their failure, secret/resource, revocation, real-outcome and platform limits remain mandatory.
API-014 extends API-013; it does not extend the lifetime of an API-001 execution.

Host reference update: the COMPLETE host import above points to
[consumer boundary revision 2](api-host-lifecycle-boundary-v1.md), §1 for
activation/epoch checks and §2 for prepared units and host reply eligibility.
API-013's rebase onto revision 2 has merged: host-auth rebase R0–R8 with RC1–RC20
(#600, PRs #1131 and #1151). API-014 adopts its stage model (C603-1–4): G9 stages, F5
installation read, G8 clock, T3 publication and G2 admission. No host generation, pre-COMMIT
reread, installation truth or publication facade remains. Other imported contracts retain their own rules.

The following observations are from actual source at the source base `3af39aa4`:

| Source | Actual surface / missing capability |
| --- | --- |
| `server/include/subathon/server/api_host.hpp`, `server/src/api_host.cpp`; API-013 `server/src/api_host_auth.hpp`, `server/src/api_host_auth.cpp`, `server/src/api_host_auth_state.hpp` | The host is implemented on boundary revision 2: `CommandHandle` input/forward/finish (`api_host.hpp:226–290`) replaces the historical Execution/Transaction/AccountSessions facades (`api-host-lifecycle-boundary-v1.md` l.63–65); elapsed is one Linux `CLOCK_MONOTONIC` source (`api_host_elapsed_linux.cpp:23`). API-013 adds `AuthHost::try_begin_auth` (`api_host_auth.hpp:244`), purposes `sign_in`/`reauthentication` only (`:59`), six stage kinds (`:61–68`), `AuthExecution` with `directory()`/`credentials()`/`clock()` only (`:112–121`), `read_bound_local_credential` plus `replace_bound_password_upgrade` as its only mutation (`:94–105`), the abstract `DirectoryPort` (`:78–82`), a job holding one password (`:168–184`; `ProducedInput{selection,password}`, `api_host_auth_state.hpp:33–35`), one permit (`api_host_auth_state.hpp:157`; acquired `api_host_auth.cpp:752–770`) and `AuthLimits` (`api_host.hpp:107–113`). Production has no password producer and refuses `unavailable` (`api_host_auth.cpp:889–890`; #1129); no production composition constructs `AuthHost`. No enrollment or recovery port, purpose, code/token input or console entry exists. |
| `server/include/subathon/server/sqlite_account_sessions.hpp`, `server/src/sqlite_account_sessions.cpp`, `server/src/sqlite_v22_catalog.cpp`; ACCESS-010 `server/include/subathon/server/sqlite_permission_graph.hpp` | `SqliteAccountSessionUnit` (`sqlite_account_sessions.hpp:85–128`) has installation/account/local-credential reads (`:93–96`), account insert/full replacement/four-argument local-credential replacement (`:107–112`) and the login-only `replace_password_upgrade` (`:113`), besides installation and session operations; one borrowed writer session, no commit (`:84`). The compiled head (22 steps, `sqlite_v22_catalog.hpp:26`) has no username/directory, invitation, setup/reset, recovery-code or security-audit relation; `subathon_app_audit` (`sqlite_v22_catalog.cpp:428–429`) is the application operation audit. ACCESS-010 (#646) persists the permission graph: `subathon_permission_head` with `owner_ref`, roles and accounts (`sqlite_v22_catalog.cpp:961–966`), `SqlitePermissionGraphUnit::load`/`bootstrap` (`sqlite_permission_graph.hpp:116–130`); it holds no bootstrap/registration control, setup code or invitation. |
| `server/include/subathon/server/password_hashing.hpp`, `server/src/password_hashing.cpp` | Exactly three synchronous raw primitives (`password_hashing.hpp:114`, `:116`, `:120`); create/verify each has one expensive call, upgrade can have two. Protected helper copy/lock/wipe exists (`password_hashing.cpp:192–218`). Neither permit acquisition nor workflow authorization exists there; the one permit is API-013's (row above). |
| `server/`, `core/` producer inventory and ACCESS-001/005 issues #245/#253 | No actual indexed directory (API-013's `DirectoryPort` is abstract; unbound answers `unavailable`, `api_host_auth.cpp:587–588`), bootstrap/owner control, invitation/recovery record, console entitlement or current workflow authorization producer is present. ACCESS-003 (#249) ships the pure delegation evaluator; a helper-reset proposal targeting the owner is denied (`core/include/subathon/core/delegated_permissions.hpp:66–70`). A reference, enum or absent registration cannot supply a producer. |

| Row | Producer ownership |
| --- | --- |
| A1 | ACCESS-001 owns actual directory, owner/bootstrap/invitation and initial access facts plus INITIAL recovery-set/control creation and separately reviewed logical/physical extensions. ACCESS-005 owns SUBSEQUENT recovery policy, code/reset/set lifecycle facts and console/helper entitlement. |
| A2 | The same abstract recovery-control ports bind ACCESS-001's initial producer for enrollment, ACCESS-005's for later recovery; enrollment must not depend on ACCESS-005. Their integrations must supply the named ports of §2. |
| A3 | `read_bound_access` uses ACCESS-001's owner/role storage and ACCESS-003's actual current delegation evaluator; ACCESS-005 composes them for recovery. ACCESS-001/005 each own their same-transaction security-audit adapter and must split any substantial physical prerequisite before implementation. These are required named producers, not capabilities already supplied by STORAGE-020. |
| A4 | API-014 owns abstract port types, guards and bounded forwarding only; it compiles/tests with unavailable production bindings or explicitly simulated producers. No reverse dependency on ACCESS-001/005 or SESSION-002/003 is introduced. No physical schema extension is implicit. Substantial storage prerequisites must be split/reviewed before consumer implementation. |

## 2. Interface: draft header and port obligations

All names are PROPOSED internal declarations, not existing code: additive to the server-private
`api_host_auth.hpp`, reusing its `AuthResult`, `BoundRead` and `DirectoryAnswer`.

```cpp
// Compiled purposes (G1): registered by composition before serving, never client data.
enum class GuardedPurpose : std::uint8_t {
    initial_owner, invitation_registration, recovery_code_reset, helper_reset,
    console_owner_reset, issue_setup, issue_invitation, issue_helper_reset, issue_console_reset,
    replace_recovery_codes, revoke_invitation, revoke_helper_reset, revoke_console_reset };
// Finite stages (G6): each purpose has exactly one select/final pair; select is READ ONLY.
enum class GuardedStage : std::uint8_t {
    select_enrollment, commit_enrollment, select_recovery, commit_reset,
    select_issue, commit_issue, select_recovery_set, commit_recovery_set };
// Opaque port shapes owned with the ACCESS-001/005 producers; PortWrite carries a CAS result.
struct BindingFacts; struct EnrollmentControl; struct ControlTransition; struct AccessFacts;
struct AccessAbsence; struct InitialAccess; struct RecoveryControl; struct RecoveryTransition;
struct AuditEvent; struct PortWrite;
template <class T> using PortRead = std::variant<T, AccountSessionReadFailure>;
// R1 stage body scope (G9): built per stage over its own unit, revoked before F5 and COMMIT.
// Host-only construction; noncopyable synchronous borrow; every call binds the original's keys.
class EnrollmentExecution {
  public:
    virtual AuthResult<PortRead<StoredAccountFacts>> read_bound_account() = 0;          // P1 a
    virtual AuthResult<BoundRead> read_bound_local_credential() = 0;                    // P2 c
    virtual AuthResult<LifecycleWriteResult> insert_bound_account(
        const StoredAccountFacts &new_account) = 0;                                     // P3 I
    virtual AuthResult<LifecycleWriteResult> replace_bound_account(
        const StoredAccountFacts &expected, const StoredAccountFacts &replacement) = 0; // P4 A
    virtual AuthResult<LifecycleWriteResult> replace_bound_local_credential(
        const std::optional<StoredLocalCredential> &expected, const StoredLocalCredential &next,
        const StoredAccountFacts &account, const StoredInstallationFacts &installation) = 0; // P5 C
    virtual AuthResult<DirectoryAnswer> read_original_binding() = 0;                   // P6 d
    virtual AuthResult<PortWrite> compare_exchange_original_binding(
        const std::optional<BindingFacts> &expected, const BindingFacts &replacement) = 0; // P7 D
    virtual AuthResult<PortRead<EnrollmentControl>> read_enrollment_control() = 0;      // P8 e
    virtual AuthResult<PortWrite> compare_exchange_enrollment_control(
        const EnrollmentControl &expected, const ControlTransition &) = 0;              // P9 E
    virtual AuthResult<PortRead<AccessFacts>> read_bound_access() = 0;                  // P10 p
    virtual AuthResult<PortWrite> install_enrollment_access(
        const AccessAbsence &expected, const InitialAccess &) = 0;                      // P11 P
    virtual AuthResult<PortRead<RecoveryControl>> read_recovery_control() = 0;          // P12 r
    virtual AuthResult<PortWrite> compare_exchange_recovery_control(
        const RecoveryControl &expected, const RecoveryTransition &) = 0;               // P13 R
    virtual AuthResult<PortWrite> append_security_audit(const AuditEvent &) = 0;       // P14 L
  protected:
    ~EnrollmentExecution() = default;
};
// G3: created only by the trusted server-console adapter; borrowed for ONE synchronous
// admission call and revoked on its return.
class ConsoleIssuerScope;
```

| Row | Port | Exact obligation |
| --- | --- | --- |
| P1 a | `read_bound_account()` | Forward `read_account(installation, account)` (`sqlite_account_sessions.hpp:94`) unchanged after original target is privately resolved. Preserve healthy absence versus invalid/resource/unavailable; no directory lookup is inferred. |
| P2 c | `read_bound_local_credential()` | Forward API-013's existing bound full credential read (`api_host_auth.hpp:97`) unchanged, including complete account/install closure, metadata-first preflight, exact verifier and full expected facts. Known missing credential is distinct from missing producer or corrupt closure. |
| P3 I | `insert_bound_account(new_account)` | Forward STORAGE-020 `insert_account(const StoredAccountFacts&)` (`sqlite_account_sessions.hpp:107`) unchanged; only current enrollment authority, newly reserved original identity and same transaction. Collision never adopts an existing account. |
| P4 A | `replace_bound_account(expected, replacement)` | Forward `replace_account(expected,replacement)` (`sqlite_account_sessions.hpp:108`) unchanged: immutable installation/account keys, full access/epoch/revision CAS and new revision. Reset preserves enabled/access facts, changes account epoch/revision, and cannot rewrite permissions/owner. |
| P5 C | `replace_bound_local_credential(expected_optional,new_local,expected_account,expected_installation)` | Forward `replace_local_credential` (`sqlite_account_sessions.hpp:109–112`) unchanged with all FOUR actual arguments. Compare full old revision/verifier and current account/install fences; absence may insert only if still absent. New credential revision differs. If account changed earlier in the same transaction, supply its exact newly staged facts, not a stale pre-write account. No replacement can create accepted login or rehash lineage. |
| P6 d | `read_original_binding()` | Forward API-013 `resolve_original_username()` (`api_host_auth.hpp:89`; answer `DirectoryEntry` or `AccountSessionReadFailure`, `:74–77`) unchanged for the privately bound original username, returning exact key/binding/account/revision or known absence. The compiled ACCESS-001 producer must establish actual indexed absence; unbound producer returns unavailable before lookup. No account-keyed reverse lookup is implied. |
| P7 D | `compare_exchange_original_binding(expected_optional,replacement)` | New bounded directory port: compare ALL original key/normalization-version/binding/account/revision facts and uniqueness in this transaction; insert only on healthy absence, replace only on exact current match/new revision. Preserve installation/key and permitted enrollment semantics; no arbitrary username reassignment. |
| P8 e | `read_enrollment_control()` | New ACCESS-001 port: one exact installation-scoped bootstrap/protected-owner/registration control record, current setup-code selection or invitation record, full revisions/status/deadline/digest/roles/delegation source and original target. Healthy no-owner is an actual singleton fact, not an empty account lookup. Return complete closure or typed absence/invalid/resource/unavailable. |
| P9 E | `compare_exchange_enrollment_control(expected,transition)` | Named transitions only: issue/replace setup code while no owner; issue/revoke invitation under current delegation; consume original live code/invitation; atomically install the initial protected owner AND close bootstrap. Full singleton/code/invitation CAS; setup replacement invalidates old code in same commit. No generic owner-transfer or ordinary role edit operation. |
| P10 p | `read_bound_access()` | New consumer-owned port: full current protected-owner binding, target permission/role facts and their revisions, and actor/delegation/fresh-auth source where applicable. Missing producer refuses. This port supplies facts, not permission merely by returning them. |
| P11 P | `install_enrollment_access(expected_absence,new_access)` | New ACCESS-001 port: initial owner or invitation's currently authorized initial access only, full expected absence/control/delegation CAS. No merge with unknown existing roles and no rights beyond current inviter delegation. Initial owner status is established through the SAME enrollment control transition. |
| P12 r | `read_recovery_control()` | New purpose-bound abstract port: ACCESS-001 supplies initial-set/control absence for enrollment; ACCESS-005 supplies subsequent lifecycle facts. For recovery, return exact original reset offer OR selected recovery-code record plus current recovery-set generation/revision, original account, expiry/status/digest/verifier and current permission/owner closure. One indexed candidate only; no enumeration of all account codes. Also supports current set metadata for authorized replacement/issuance. |
| P13 R | `compare_exchange_recovery_control(expected,transition)` | Same purpose-bound producers: ACCESS-001 installs initial finite set only against actual absence; ACCESS-005 issues/replaces/revokes bound reset offers, consumes selected code/reset offer, replaces a finite recovery set and invalidates ALL former generation codes/offers for the target. Full original record AND set-generation CAS. Set replacement is bounded generation fencing, not an unbounded row walk. Physical implementation must prove old codes cannot be reused. No target/ownership/permission change. |
| P14 L | `append_security_audit(event)` | New bounded compiled audit port: same-commit fixed category, original operation identity, actor/target opaque references and revisions/outcome; no raw code/password/hash/token or arbitrary exception text. Missing/full/failing required audit prevents successful domain commit. Exact schema/retention producer remains consumer/storage-owned. |

**Allowlist (closed).** Absent operations/transition kinds REFUSE before port access. Letters are
the P-row letters above. F5's installation read is host-only, never a consumer escape.

| Row | Compiled purpose | Selection reads (also reread at final stage) | Final-stage mutations ONLY |
| --- | --- | --- | --- |
| M1 | initial_owner | a,c,d,e,p,r | I,C,D,E(initial-owner consume+close),P,R(initial set),L |
| M2 | invitation_registration | a,c,d,e,p,r | I,C,D,E(consume invitation),P,R(initial set),L |
| M3 | recovery_code_reset / helper_reset / console_owner_reset | a,c,p,r; d ONLY if original selection includes username | A,C,R(consume selected code/offer+replace set/invalidate old),L |
| M4 | issue_setup | e,p | E(issue/replace setup while no owner),L |
| M5 | issue_invitation | e,p | E(issue invitation),L |
| M6 | revoke_invitation | e,p | E(revoke original invitation),L |
| M7 | issue_helper_reset / issue_console_reset | a,p,r | R(issue/replace same-purpose original offer),L |
| M8 | revoke_helper_reset / revoke_console_reset | a,p,r | R(revoke same-purpose original offer),L |
| M9 | replace_recovery_codes | a,p,r | R(replace own set/invalidate old generation),L |
| M10 | Every row | Only its G6 select/final stage pair; selection stages are READ ONLY. Within a shared row the original purpose remains exact: helper cannot target owner, console reset cannot target helper, and a code consumer cannot consume a reset offer. | The bound original record determines each transition; no arbitrary transition enum can expand this matrix. In particular issuers/revokers cannot change credentials, and resets cannot insert accounts, write directory/access or alter ownership. |

## 3. Originals, stages and guards

| Row | Rule |
| --- | --- |
| G1 | Composition, before serving, registers one compiled dispatcher per `GuardedPurpose`. The two reset issuer purposes include explicit replacement of their original target's offer; they cannot change helper/owner purpose or target. Each registers exact phase transitions, permitted named operations, complete bounded payload/result shapes, source/mutation checker, producer bindings and response emitter. Duplicate, unknown or incomplete registration refuses before listening/secret ownership; there is no runtime script, arbitrary callback/SQL registration or client-selected purpose. A dispatcher/producer is trusted compiled application composition, not client data. |
| G2 | Network originals use the SAME actual guarded RequestIngressScope, immutable policy producer/snapshot, route-specific browser/native guard and typed secret admission as host-auth §§2/3/6 (rebased: host-auth rebase R4–R5 and its interim S1). Interim, exactly as rebase R4: production network admission answers `unavailable` and reserves nothing; only a simulated producer in the `testing` namespace, linked only into test targets (symbol and link check in the test review), fills the password and the code/token, and every row using it has evidence level "simulated". The real code/token producer is #1266. Neither a setup code nor an old cookie bypasses the route guard. Actual AUTH budget/edge admission remains SESSION-012 and DEPLOYMENT-007/008; unknown route grammar, producer or budget refuses. Setup/reset code syntax, username normalization, invitation roles, recovery entropy/format and abuse limits remain consumer contracts before enablement, not inferred from the engineering bounds here. |
| G3 | Console issuance has a distinct compiled, host-only `ConsoleIssuerScope`: created only by the actual trusted server-console adapter after current OS/installation entitlement, bound to this running host/installation/one invocation. During ONE synchronous admission call the host validates it and creates the same bounded original record with inert privately matched console provenance. The borrowed scope revokes on admission return; it is NEVER retained through either queued stage. The scope is not constructible from an account ID, client flag or IPC payload. No actual console source means unavailable, not initial-owner entitlement. Interim, as G2: no production console adapter exists (ACCESS-001/005, #245/#253); production console admission answers `unavailable` and reserves nothing. Only a simulated console adapter in the `testing` namespace, linked only into test targets (same symbol and link check), creates a `ConsoleIssuerScope`, and every row using it (ER04, ER05, ER12, ER16, ER26, ER34) has evidence level "simulated". |
| G4 | That return does not end the separately owned console invocation/sink lease. The actual adapter keeps a bounded invocation record alive to final response/drain, exposes current entitlement/liveness through its registered producer, and cancels the original on actual invocation end, sink loss, entitlement revocation or stop. No retained scope/facade supplies later authority: each stage/completion checks the inert original against that actual current producer and lease. Refused admission transfers nothing and retains no invocation credit. ACCESS-001/005 must supply the actual console provenance and bounded private output adapter. An external CLI may request issuance through that reviewed adapter, but neither accepts a password nor invokes crypto in its own process. The host reserves the same original/stage/control/secret/permit capacities and nonrenewing local deadlines for console issuance; no network budget is fabricated for this local scope; it has no peer and takes no association (ER34). Console output has its own actual bounded sink lease. |
| G5 | Every original privately binds purpose, installation, immutable original selection (username/workflow/code selector/target), policy or console source, cancellation, nonwrapping job/stage/native ordinals and exact expected source lineage. Public IDs, digests and DTOs are equality data after membership, never constructors or authority. A later request cannot adopt an old worker result or rebind a reset to another account. |

**G6 Stage table.** The reference stage registration is finite:

| Purpose | Legal ordered stages / native work between stages |
| --- | --- |
| Initial owner / invitation | `select_enrollment` committed positive code/token/status/UTC/entitlement read; password creation + bounded recovery-code batch; `commit_enrollment`; final response. |
| Recovery-code reset | `select_recovery` committed read; verify ONE selected recovery code, create new password and replacement code batch; `commit_reset`; final response. No scan/try-every-code verification. |
| Helper / console-owner reset redemption | `select_recovery` committed positive token/status/UTC/entitlement read; create new password + replacement code batch; `commit_reset`; final response. The single-use reset token is checked by its registered bounded format/digest mechanism, not treated as an accepted login. |
| Issuers | `select_issue` committed read; bounded token/code candidate preparation; `commit_issue`; final response. Invitation/helper issuance additionally requires current actor/delegation authorization; console/setup requires actual console scope. |
| Revocations | `select_issue` committed current entitlement/original-record read; ZERO candidate/native work; `commit_issue` conditionally revokes only the selected invitation or same-purpose reset offer; final nonsecret response. |
| Replace own recovery codes | `select_recovery_set` committed read; bounded replacement batch; `commit_recovery_set`; final response. Actual current account/required fresh authentication and policy remain consumer-owned. |

| Row | Rule |
| --- | --- |
| G7 | Only ONE writer stage is outstanding per original. At most TWO accepted stages or admission attempts per original, each using the inherited16-credit ceiling (`AuthLimits::stage_attempts`, `api_host.hpp:108`) without expanding it. ANY refusal/failure, including known rollback, terminally ends this original and wipes its candidates after actual drain. No same-original resubmission, repeated native work or candidate replay; retry requires a fresh guarded request and newly checked current facts. This consumer profile is stricter than the host's generic ceiling. |
| G8 | Stages never wait for crypto/IO; no BEGIN, transaction, ticket, facade, proof or source borrow crosses a yield. Workers retain only inert handles and owned bounded values. The same host elapsed source is retainable read-only scheduling input; UTC is `HostClock::bind` of the running stage body (host-auth rebase R2), expiring at body exit and never retained as authority. A completion has no clock; a completion that needs UTC refuses. |
| G9 | Each stage is ONE host-internal Engine record that forwards exactly ONE unit through the shipped wrapper (host-auth rebase R1). Its API-014 unit body begins and commits the one transaction, builds `SqliteAccountSessionUnit` and the private producer adapters on that unit's session and passes the consumer only `EnrollmentExecution`; the facades revoke when the consumer body returns or throws, before F5's read and COMMIT. Before every port call check owner/thread/nonreentrancy, actual invocation/original/job/purpose/phase, policy/console membership (network: `Policy::is_current(pin)`, rebase R4; console: G4's current producer and lease), readiness (`storage_active`, else `unavailable`), elapsed and stop; there is no host generation. Operations bind original keys; a caller cannot replace them with another selection. Every port read is bounded/indexed and on the SAME active writer transaction; no scan, cached success, separate connection or network/worker call is allowed. |
| G10 | Current permission/delegation and workflow policy checks are compiled CONSUMER operations using these current facts. The registration supplies `check_current` within the live synchronous body, immediately before each permitted mutation and again after staging before finalization; its inputs are actual fresh source reads and private job/candidate provenance. It cannot accept a caller boolean, old verified enum, public capability DTO or stale selection. Required fresh authentication uses the actual current supplier/owner path and UTC, not the reset token's creation time. Initial enrollment/reset may be entitled without an existing session/accepted login. Helper reset must refuse the protected owner; console owner recovery targets the actual existing owner only. Missing authority source refuses before disclosure/write. |
| G11 | Abstract producer construction/binding is private trusted composition: the host binds actual concrete adapters to its SAME private writer session for one execution. The consumer sees ONLY these named guards, never SqliteWorkContext/Session, SqliteAccountSessionUnit, raw SQL/query/transaction callback or a commit escape. Producers are independently reviewed trusted storage adapters, cannot begin/commit, and obey cumulative writer SQL/row/payload budgets. API-014 cannot fabricate their physical implementation. Missing registration/binding is unavailable BEFORE port access; known missing is emitted only by a successfully bound healthy producer. Exceptions retain actual sticky writer errors; no catch converts corruption or SQL failure into absence/stale or subsequent successful work. |

| Row | Input at selection (selection gate) | Expected outcome |
| --- | --- | --- |
| S0 | Any selection | BEFORE any expensive password primitive or candidate generation the selection body checks S1, the token match using the owning reviewed bounded mechanism; S2–S10 bound the rest. Only its actual normal committed matching positive completion, with fresh host and consumer guards, releases worker work. All checks repeat at final mutation; selection is not a durable reservation or future grant. |
| S1 | Current entitlement, complete original source/control closure, trusted UTC expiry, live/unconsumed/unrevoked status and setup/invitation/reset-token format+digest match | Its committed matching positive completion may release worker work. |
| S2 | Wrong/expired/replaced setup, invitation or reset token | ZERO expensive calls and ZERO output candidates. |
| S3 | Recovery-code redemption | First validates the ONE indexed selector/status/expiry/set/entitlement; its secret match necessarily costs ONE permitted native verification. |
| S4 | Recovery-code verification negative | No password or replacement-code creation. |
| S5 | Scan, batch of verification attempts or caller-provided verified flag | None substitutes for these checks. |
| S6 | Setup/invitation/reset-token redemption, before posting selection | The SAME permitted job/worker computes at most ONE bounded original-input format/digest projection. The registered mechanism and all input/output/scratch capacities must be admitted before that computation. |
| S7 | Projection result | Only its privately matched digest/format provenance enters the typed stage metadata, never the raw token/password; raw bytes stay in their guarded job owner until their real last borrower drains. |
| S8 | Record comparisons | The selection body compares that digest against the current record; the final body repeats the comparison against fresh current facts using the SAME digest, without recomputation or native rehash. At most TWO such record comparisons, one per stage. |
| S9 | Projection credits | This bounded preprocessing is separate from expensive password primitives and code generation. It uses existing stage/cell/notification credits, no extra executor/channel or caller-asserted check flag. |
| S10 | Unknown mechanism | Refuses before this work, never implies a supported check. |

## 4. Atomic compositions and actual settlement

| Row | Rule |
| --- | --- |
| F1 | Each initial selection is a read transaction and grants no durable reservation or success. Only its normal actual COMMITTED, privately matching completion plus fresh original/policy/phase/elapsed guards can release positive metadata to the worker. |
| F2 | Final mutation rereads FULL source/control/binding/account/install/access/recovery facts and current authority; exact original selection/revision/verifier comparison prevents ABA-by-revision-only, account rebinding and adoption of replacement codes. |
| F3 | Expiry uses the same actual revocable trusted UTC: `now >= expires` is expired. A read sample cannot authorize the later commit. Failed/unknown clock refuses; no elapsed/UTC fallback, cached trust, persisted anchor or clearance of other holds. |
| F4 | The final no-yield transaction stages one complete operation, O1, O2 or O3. Any stale/collision/refusal/required port failure prevents the complete domain mutation commit; rollback every staged change. One caller owns BEGIN/COMMIT/cleanup. |
| F5 | After the consumer body returns, with its facades already revoked (G9) and before COMMIT, every stage body, selection and final, makes ONE bounded host-only `read_installation` (`sqlite_account_sessions.hpp:93`) in the same transaction within the reserved SQL/read budget. The original's first stage stores the complete `StoredInstallationFacts` exactly once (host-auth rebase RC17 form); every later stage compares its read with them. A mismatch or a failed read rolls back and the original ends `unavailable` (as R600C-2). A transaction's outcome is actual writer truth, not domain intent. |
| O1 | Enrollment: verify current no-owner/setup code OR live original invitation and current delegation; prove original directory key absent; insert account; conditionally insert local credential against actual staged account/install; insert directory and access facts; install finite recovery set; consume code/invitation; initial setup installs protected owner/closes bootstrap; append required audit. |
| O2 | Reset (ACCESS-005 recovery policy, guarded here): verify selected live code/offer, original target and current entitlement; preserve exact existing permissions/protected owner and account access; replace account epoch/revision and local credential with full CAS; consume code/offer and invalidate old recovery-set/reset generations, stage offered replacement codes; append audit. Directory remains byte-for-byte unchanged. If the original selected a username, freshly compare that binding through `read_original_binding`; token/console/account-selected reset instead compares its original target/control/full account closure, without inventing an account-keyed directory read. |
| O2s | Reset sessions: new account epoch revokes ALL existing application sessions for that account via their unchanged captured-epoch supplier fence, without an unbounded session scan or a false claim that physical session rows were rewritten. Other accounts remain unchanged. Actual authentication owners invalidate outstanding old acceptance/password jobs; every later use also reads the new full source/epoch. No reset is the local-login owner's rehash lineage handoff. |
| O3 | Issuance/set replacement: current console/actor/account/delegation/fresh-auth checks; exact bound control/set CAS and required audit. Issuing a reset link does not itself replace a password, grant a session, change permissions/ownership or claim completed recovery. Setup/reset links are copied/shared manually only. |

| Row | Actual outcome | Settlement and response |
| --- | --- | --- |
| T1 | Writer admission refused | No body/completion/result exists; release unaccepted resources only. No consumption, returned code batch or hidden retry. |
| T2 | not_started / known rolled_back | No new state/success is claimed. Prior current code/offer may remain usable only under a fresh request/current checks; no same-request retry or second hash is automatic. Wipe abandoned generated secrets. |
| T3 | normal committed with matching private final envelope | Settle source invalidation from actual committed facts. A stage whose F5 read matched and that committed normally is a comparing stage; only then may the final comparing stage's supplied completion publish the nonsecret result, once, through `finish_auth` inside the consumer's `complete` (host-auth rebase R1, RC4). A code batch or issued token never passes `finish_auth`; it leaves only through §5's typed output owner (network) or the console sink lease (console), both gated by Z2. Expiry/freshness were checked with the stage-body UTC (G8); consumer current-source checks in `complete` still apply. |
| T4 | committed with later exception, missing/wrong envelope, timeout or lost output | Preserve ALL committed changes/consumption/session fences; suppress positive response and erase unpublished codes. No rollback claim, old verifier restoration, automatic reissue, secret-response cache or bearer recovery. User can invoke a separately authorized NEW issuance/recovery operation. |
| T5 | outcome_unknown / cleanup uncertainty / impossible completion | Fence affected protected sources and secret output, poison candidates/old attempts, retain actual writer fail-closed/drain behavior. No guessed rollback/consumption result, retry or plausible later read clearing uncertainty; owning recovery/reconciliation is required. |
| T6 | Every accepted stage, even when cancelled | One actual settlement callback. It matches host/original/job/stage/purpose/phase and the writer's actual body/completion pair; duplicate/foreign completions cannot settle another job. |
| T7 | Settlement after domain cancellation | No host installation truth exists to update; an unknown outcome sets `storage_active = false` and later stage entries refuse (host-auth rebase R3). Independent account/directory/workflow source owners settle/invalidate their own affected facts before new use, even after domain cancellation. |
| T8 | Notification and emission | Positive worker notification and public emission are separate once-only latches. Cancellation never turns committed into rolled_back or releases a native borrow early. |

## 5. Finite work, deadlines and secret copies

| Row | Purpose or case | Maximum expensive native calls / other candidate work per original, or rule |
| --- | --- | --- |
| W1 | Permit | Use the SAME single installation-wide PasswordWorkPermit from API-013 (the `AuthHost` permit, `api_host_auth_state.hpp:157`), including setup, invitation, code/reset issuance/redemption and code replacement. Zero waiting password jobs; no extra worker/permit per consumer and no out-of-process password path. No expensive call runs on Qt/IO. Creation/verification use unchanged primitives, not the login-only upgrade API or invented accepted-login proofs. |
| W2 | Permit for zero-Argon issuers/revokers | Taking this permit is a conservative additional profile choice: one secret workflow/drain at a time, including console issuance. It provides no fairness or availability guarantee; an active login may refuse console issuance. ACCESS-001/005's abuse/admission gates must assess this before enablement; any reserved/fair issuance path requires separate review, never a second executor or password bypass. Revocation likewise cannot claim success on a busy refusal. |
| L0 | Reference profile | One recovery set has exactly8 codes; each raw generated code is at most256 bytes and each encoded verifier at most127. Eight is a finite engineering profile, not a new public recovery policy; another batch size needs a separately reviewed profile preserving every limit before enablement. Consumer formats/entropy/selector/digest rules remain to be reviewed; unknown format is unavailable. All input passwords retain exact0..1024 bytes and unchanged password API cost/preflight rules. |
| L1 | Initial owner / invitation |1 password create +8 sequential recovery-code creates =9; separately ONE original-input token digest projection and at most TWO current-record comparisons. |
| L2 | Recovery-code reset |1 verify of ONE indexed code +1 password create +8 code creates =10. |
| L3 | Helper / console reset redemption |1 password create +8 code creates =9; separately ONE original-input token digest projection and at most TWO current-record comparisons. |
| L4 | Replace recovery set |8 code creates. |
| L5 | Setup/invitation/reset issuer / revoker | ZERO password primitives; issuer at most one bounded token candidate generation/digest, revoker ZERO candidates. Same permit prevents a second code/password pipeline. |
| L6 | Candidate generation | Generate each candidate once with the owning reviewed selected random primitive; no collision redraw/retry loop. At most8 raw code candidates plus one issuer token, no more than10 expensive calls, checked nonwrapping ordinals. |
| L7 | Before generation/copy | Preflight a whole batch and reserve ALL capacities. |
| L8 | Recovery-code selector | Locates one record; verification failure does not try another. |
| L9 | Any helper error, failed candidate/hash/entropy, malformed output, mismatch, timeout/cancellation or over-budget result | Ends the pipeline, erases all candidates and admits no further native call. |
| L10 | Staging replacement codes | All8 replacement records must be valid before atomic staging; no partial code set. |
| L11 | Native concurrency and memory | At most one expensive call at a time, max268435456 admitted Argon bytes per unchanged helper rules, never a product of10. Scalar admitted_memory_bytes is not the permit. |
| D1 | Network deadlines | Import ALL host-auth deadlines unchanged (`AuthLimits`, `api_host.hpp:107–113`; Correction AK for the bundled edge) for network originals: remaining edge budget must be actually known; original lease is `min(admission+12000ms, transport_deadline-2000ms)`; pipeline cutoff is `min(admission+10000ms, original_lease)`; queue-entry bound5000ms clipped to both; response handoff5000ms clipped to original/transport/stop/peer. A5000ms entry bound is not a new mid-body timeout. |
| D2 | Console deadlines and renewal | Console uses the same12000/10000/5000ms local caps clipped to its actual sink/stop lease. No stage/native call/code batch renews them. Budget check precedes EACH new call; equality expires. |
| D3 | Practical completion | Two stages and ten calls are MAXIMA, not guarantees that they can finish before any edge deadline. Supported hardware/profile benchmark plus admitted bundled AND alternative AUTH-edge budget must prove practical completion before public enablement, or keep this route unavailable/pursue a separately reviewed profile; never silently extend frozen caps. |
| D4 | Time sources | Use EXACTLY the host's API-001/native ElapsedSource instance (API-013 `AuthElapsed`, `api_host_auth.hpp:185–206`) for these scheduling checks and the stage-body UTC (G8) for expiry/freshness; publication makes no UTC check. Missing/regressing/overflow elapsed cancels/closes affected IO; failed UTC refuses operation-specific authority. Neither source replaces the other. |
| D5 | Code lifetimes | A code lifetime is900000ms from trusted issuance for setup/reset, invitations default172800000ms with authorized configured expiry. Checked arithmetic, no saturation/wrap. Consuming at equality is expired. Local pipeline cancellation never extends/shortens the persisted code's specification lifetime or implies code consumption without commit. |

Complete typed-owner secret profile, overlapping imported job/helper caps and charged to the SAME
host input/response pools (no independent pool per profile):

| Owner | Maximum live semantic capacity / last-use obligation |
| --- | --- |
| Earlier network receive/capture/body/decoder | EXACT host-auth §6 owners/caps/whole-capacity wipes (IO-side raw owners: #1127, host-auth rebase R8 G5) and zero generic host copies. The route's4096 raw-body reference cap includes code/password and needs actual grammar/complete-request admission; it is not automatically inherited from another route. Console has no raw-password input. |
| Job input | ONE checked guarded/locked password allocation<=1024 plus ONE checked guarded/locked code/token allocation<=256; lock BEFORE direct decode/copy. Only G2's producer fills them. No ordinary string/DOM, raw secret in queue payload or decoded intermediate. Empty password uses one-byte allocation, length0. Keep through final synchronous borrower return. |
| Generated recovery/issuer output | ONE guarded/locked fixed4096-byte arena, at most8*256=2048 raw recovery bytes or one<=256 issuer token plus fixed lengths/offsets. No growing vector/string/secret lambda; no duplicate batch while preparing verifiers. Wipe entire arena on rejection/error or after actual output borrow drains. |
| Password helper | ONE additional guarded allocation<=1024 per call, unchanged helper whole-allocation wipe; code-hash calls borrow one<=256 slice from arena. Record/native/decode scratch retains upstream separate cleanup. |
| Stage commands/replies/cells | ZERO plaintext. Only bounded sensitive verifier/digest/selection/provenance metadata, complete command/reply each<=65536; imported aggregate retained stage copies<=8388608 and original control caps apply, never one pool per purpose. Imported string/driver verifier copies have no complete-erasure claim. |
| Final typed output and IO | ONE separate guarded/locked fixed4096-byte serialized output owner (whole response incl framing must fit) plus at most ONE bounded4096-byte project plaintext IO owner while handing off. Reserve BOTH before copying. No generic OwnedReply/QByteArray/framework response clones, cache, log, password echo, automatic delivery/email or repeat emission. Adapter with unbounded/unknown copies is unavailable. Final output/IO buffers wipe on suppression, exception, disconnect, stop, timeout and real final borrower return/destruction. |
| Total (K1) | Conservative live capacity for these typed owners is1024+256+4096+1024+4096+4096=14592 bytes at these job/helper/output owners, besides imported raw/native scratch and sensitive nonplaintext stage payloads. The1024 job and1024 helper owners are the SAME owners already counted in host-auth §6, not two new allocations or an additive14592 on top of those owners. |
| Credit (K2) | One active pipeline; retained output from a finished pipeline remains charged until drained. Reserve one installation-wide14592 secret credit across that entire lifecycle, so a still-live output cannot overlap another pipeline under an uncounted budget. Password permit additionally lasts through all native/cell/stage/secret drains, as upstream; neither credit releases at network close alone. Overflow/capacity/lock failure refuses before any new copy/native work. |
| Outside (K3) | OS/kernel/TLS/Go/Caddy/library/register/swap/dump copies remain the imported limits; these capacity sums are not whole-process RSS or whole-edge heap-erasure proof. |

| Row | Stop and drain rule |
| --- | --- |
| X1 | Stop/disconnect/policy/source revocation first cancels membership, forbids new stages/calls and abandons waiting cells. Drain actual accepted writer completions and raw/IO callbacks on their owners. |
| X2 | A running synchronous native call may continue past10s/12s/network shutdown and can never be force-freed, detached, preempted or replaced by another worker. Keep permit, buffers and stable inert dependencies until return and final settlement/wipe; then join without Qt waiting on a worker that may need Qt. |
| X3 | `stopped` requires ALL inherited plus new barriers. A never-returning native call leaves graceful shutdown incomplete; a supervisor process kill has no destructor/erasure/rollback/response guarantee. A restart recreates no original/permit/job from records and cannot clear durable unknown-outcome or independent restore/clock holds. |

## 6. Independent literal examples

| ID | Direct setup / order | Literal expected observation |
| --- | --- | --- |
| ER00 | Reading of every ER row | These specification/import-derived oracles are authored document examples, not tests or observed behavior. IDs name separate future test scenarios; real SQL/source/secret/thread/edge instrumentation is required, not a mock's success flag. The sole permit serializes these workflows through actual drain. Source/CAS fault injections below test refusal with deliberately changed simulated producer/storage facts; they do NOT demonstrate two concurrently admitted password/issuer pipelines. Other authorized non-password state operations may independently change access/installation facts while the permit is held; those retain their own gates. The native-call counters in these examples count EXPENSIVE password primitives; the separately bounded original-token preprocessing/comparisons (S6–S9) are not Argon calls and may run even when token selection subsequently refuses. |
| ER01 | Healthy bootstrap has no owner, setup c1 expires900000; now899999, original c1; native succeeds; final facts unchanged | Atomic account/credential/directory/access/recovery-set/owner+closed-bootstrap/consume/audit commit; one post-commit response. No session inferred. |
| ER02 | Same c1 at now900000; alternatively UTC unavailable | Expired / unavailable respectively, zero native calls/candidates/mutation/public success; no elapsed fallback. |
| ER03 | Two raw initial-owner contenders; first holds permit through commit/drain, second attempts admission | Second refuses busy before selection/native. Fresh second request after drain reads existing owner and refuses setup; no second owner/account adoption/partial directory. In a separate injected control-CAS race, competing owner installation makes final enrollment roll back atomically. |
| ER04 | c1 redemption holds permit; console replacement attempts; then redemption cancels and fully drains without commit; fresh console issuance replaces c1→c2 | First console attempt busy, no replacement. Fresh committed replacement invalidates c1; later original c1 refuses before native. Separately inject c2 or same revision/different bytes after selection: final full comparison loses, never adopts/overwrites c2. |
| ER05 | Owner a already exists; actual console requests initial setup | Refuse initial-owner entitlement; no code/account/ownership rewrite. Console owner-reset may separately target a only. |
| ER06 | Actual directory producer absent vs bound healthy original username absent | Unavailable versus known absence; former performs no account lookup/crypto, latter alone may proceed under enrollment authority. |
| ER07 | Invitation i expires172800000; now172799999; inviter delegated Observer originally but current grant revoked before final stage | Current delegation refusal; no account/roles/code consumption. A still-authorized unexpired invitation can consume once; replay loses. |
| ER08 | Invitation redemption holds permit; revocation attempts; separately inject consumed/revoked invitation or directory a→b after selection | Real revoker busy before selection; fresh authorized revocation after cancel/drain makes later redemption refuse before native. Injected full-source mismatch refuses final mutation with no adoption of b or credential overwrite. |
| ER09 | Reset holds permit with a/r/H0; competing reset attempts; separately inject z/H1 or same r/different verifier before final stage | Real competitor busy before selection/native; fresh reset only after drain/current checks. Injected full-CAS mismatch retains H1 with zero partial epoch/recovery change; no simultaneous accepted reset claimed. |
| ER10 | Actual separately authorized non-password access/install/permission change; separately inject owner binding/account epoch/recovery-set generation change during crypto | Fresh current comparison refuses; no cached selection/entitlement authorizes mutation. Fault-injected cases establish mismatch handling only, not producer concurrency or an extra permit. |
| ER11 | Valid helper reset of helper h with permissions P; sessions capture epoch e; code set G1 | One ACCESS-005 policy commit keeps P/access/identity, epoch e→f, replaces credential, consumes offer and G1→G2; all old-epoch sessions and G1 codes refuse. Other account b unchanged. |
| ER12 | Administrator attempts helper reset targeting protected owner a | Denied before secret disclosure/mutation. Actual console reset of existing a preserves SAME owner binding/permissions, never transfers to a new account. |
| ER13 | Code selector k identifies one recovery record; verify not_successful | No other code tried, no password/code creation, no mutation. It is not definitive wrong-password proof or accepted login. |
| ER14 | Recovery reset selected8 replacement codes; all operations succeed | Exactly1+1+8=10 maximum expensive calls; one sequential native call at any instant, one permit. Failure on code4 discards whole batch; no partial commit. |
| ER15 | Set size9 under reference8, password1025, response4097, projected stage65537 or exhausted retained pool | Refuse before respective ownership/native/mutation; no truncation, spill allocation or lowered crypto cost. |
| ER16 | Login holds permit; initial setup/reset/console issuance arrives, or output buffer from previous job still drains | Refuse busy/resource before new secret copy/post; no extra executor/permit or waiting password job. |
| ER17 | Admission at elapsed1000; registered transport deadline16000 (best-effort, host-auth Correction AK-2) | Original lease13000, pipeline11000;5000ms queue-entry clipped accordingly. At11000 no new native call/stage under live pipeline; no batch deadline renewal. |
| ER18 | Actual edge closes7000 while pipeline cutoff11000, password primitive still executing | Cancel output/new calls immediately; keep permit/input/helper until return and cleanup. This original's earlier selection was read-only; no workflow mutation has occurred. Final-stage commit/lost-output truth is separately ER22. |
| ER19 | Elapsed read fails/regresses or arithmetic overflows; separate UTC failure at final source check | Cancel unavailable/close affected network on that IO turn; no scheduled-time trust or prior UTC reuse. Existing actual outcome still settles. |
| ER20 | Writer enqueue of a stage's one unit refuses queue_full; alternatively the writer accepts that unit and the original is cancelled before its body enters | First: no body, completion or settle (host-auth rebase R1 refused admission); the original ends (G7). Second: the body returns before BEGIN, actual not_started; its completion settles once with not_started and envelope `absent`, `complete` does not run and no F5 read happens. Neither consumes workflow or emits codes. |
| ER21 | Final transaction writes account then directory/audit CAS or SQL fails, known rollback | ALL staged changes undone; old current code/epoch/credential remain. New candidate bytes wiped; no automatic retry/hash. |
| ER22 | Reset final stage's F5 read matches and actual COMMIT succeeds, then its envelope is `absent`/`abnormal`, or `complete` throws, or the reply handoff deadline expires | Settle runs once with committed and the actual envelope; a non-normal envelope runs neither `complete` nor `finish_auth`, and a throwing `complete` loses its publication. Keep reset/session/code invalidation; suppress/erase unpublished replacements, never restore H0 or claim rollback/delivery. |
| ER23 | Cleanup/outcome unknown despite proposed successful reset | Source/output fenced; no guessed consumption/rollback, duplicate issuance, retry or later-read clearance. Reconciliation remains owning gate. |
| ER24 | Duplicate/foreign old job result after cancellation and new original admitted | Cannot settle/mutate/respond for new original; old actual outcome drains once; no double permit release. |
| ER25 | Canaries in malformed body/target/header, partial decode, allocation/lock failure, stop during native/output | Inspect each real owner before release/reuse: full required raw/job/helper/arena/output wipe after final borrower; zero generic queue/response clones. No whole-edge erasure claim. |
| ER26 | Console adapter missing/current source revoked; console client supplies password or trusted=true | Unavailable/invalid route; no direct primitive invocation or synthetic issuer scope. Genuine console issuance returns only specified setup/reset code with900000ms lifetime. |
| ER27 | Normal unchanged restart vs known restore/unknown earlier outcome | No in-memory job/original/code plaintext resurrects; ordinary epochs unchanged. Restore/unknown holds remain; this contract supplies no startup acknowledgment or clock binding. |
| ER28 | Setup c issued UTC1000; network original expires elapsed12000 before redemption commits | c's stored expiry901000 is unchanged/unconsumed absent commit; a NEW actual request may use current c before expiry. Old continuation is terminal and cannot replay. |
| ER29 | Wrong setup/invitation/reset-token digest, revoked token, or expiry before selection; separately positive selection result with rolled-back/mismatched completion | ZERO native calls/candidates; no workflow consumption. Positive DTO/domain intent cannot release work without actual matching committed selection. |
| ER30 | Original indexed live recovery-code record selected; first verify fails; separately selector absent or expired | First: exactly ONE verification, ZERO password/code creates. Second: ZERO native calls. Neither searches another code or mutates state. |
| ER31 | Authorized revoke_invitation commits; alternatively issue_helper_reset explicitly replaces offer x with y | Revoked invitation refuses redemption; x refuses and y retains its own15-minute lifetime. Each uses only its allowlisted control CAS+audit, ZERO password primitives. |
| ER32 | Issuer calls credential replacement, reset calls account insert/access install, or selection calls any mutation | Guard refuses BEFORE producer access/SQL. No generic transition enum widens the compiled allowlist. |
| ER33 | Known rollback on final stage, then repeat same original | Original terminally invalidated; candidates erased after drain; repeat refuses with no native restart/third stage. A fresh original is required even if the old code remains current. |
| ER34 | Console `issue_setup` original admitted while no auth request is live and ordinary requests hold 3 host associations | It takes one `AuthLimits::requests` slot (0→1), one stage record (0→1) and the permit, as a network original does, and NO association: a console original has no peer, and the association room check is per peer. Associations stay 3. |

## 7. Remaining gates and dependency direction

| Row | Gate or scope rule |
| --- | --- |
| Z1 | APITEST-014 must first refine minimal additive types and independently reviewed literal tests on working API-013 foundations; intended red must be missing behavior, not compilation/dependency/skip failure. API-014 gets a fresh implementer and complete separate review/check/CI/normal-merge cycle, preserving ALL frozen assertions. |
| Z2 | Port simulations establish only host guard/forwarding behavior. Actual source/schema/policy/atomicity/current authorization/console/randomness and typed-output adapters require their owning ACCESS-001/005 and session/ingress/edge gates before enablement. |
| Z3 | Twitch-only invitation registration (AUTH-01) and ownership transfer (AUTH-09/ACCESS-006) remain preserved outside this local-password host surface; neither is removed from release scope. No ownership transfer, provider method, route/OpenAPI/JSON, auto-login/session mint, password strength or email delivery is selected here. Full initial-owner/invitation/recovery/permissions and both deployment-edge release scope remains intact. |
| Z4 | Task graph direction stays APICONTRACT-003 → APITEST-014/API-014 → consumer baselines/implementations; API-014 also depends on API-013. There is no dependency from this host contract/extension back to its future consumers. API-001 implementation and actual session-clock binding remain unauthorized by this task. |
| Z5 | Review is tier A of "Review tiers" in [the workflow](../AGENT_WORKFLOW.md): independent Claude initial, separate Codex verification and Claude closing review; authored examples/source observations alone satisfy none of those gates. |
