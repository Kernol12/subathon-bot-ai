# Reference authority registry v1: corrections

Corrects `reference-authority-v1.md` (ACCESS-011, contract revision3, Correction 1).
Correction 1 stays in that file. Correction 2 and every later numbered correction to
this contract go here, in order (advisor 1029.1).

**Correction 2 (API-038, #1029; 158.7, 996.6, 996.7, 996.10).** In disclose_application
and disclose_holds, the authority step (resolve, then consume) maps a THROWN
ReferenceAuthorityInputFailure missing/unavailable or EffectivePermissionFailure
facts_unavailable to Unknown, as execution does: disclose_denied (403) or a
details-free active_hold. It is caught in that step, before any write, and returns
where a returned refusal does; nothing partial commits. Inability escapes and rolls
back (503, 996.6). Other thrown codes are unchanged.

**Correction 3 (API-039, #1034; 158.7, 996.6, 996.7, 1029.1, 1029.2).** For the same
cause, disclose_application and disclose_holds map exactly as check_reference_execution.
After the caller-limit checks, the history decode and its operation/principal check
(unchanged), disclosure runs execution's capture step on the historical command: the
same SRX1, SRA1 and retained configuration reads, decodes, binding checks and rule
evaluation. A missing retained execution, arrival or configuration document, or a
ReferenceUnavailable evaluation, is Unknown (996.7), not invalid_data; a present but
mismatched one is invalid_data. From that step through resolve and consume, a thrown
failure maps as execution's whole catch does: ReferenceAuthorityInputFailure denied ->
Denied, missing/unavailable -> Unknown, invalid_data/stale/collision ->
ReferenceExecutionFailure(invalid_data); EffectivePermissionFailure facts_unavailable ->
Unknown, its invalid_* and contradictory_individual codes ->
ReferenceExecutionFailure(invalid_data); every non-limit ReferenceInputFailure and
ApplicationServiceInputFailure -> ReferenceExecutionFailure(invalid_data). Denied and
Unknown make the read false where a returned refusal does; nothing partial commits.
Inability escapes unchanged and rolls back (503, 996.6). This replaces Correction 2's
"Other thrown codes are unchanged". captured_binding in the policy and action ports,
the history decode, SqliteWorkFailure, RetentionFailure and view failures are unchanged.
