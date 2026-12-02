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

**Correction 3 (API-039, #1034; 158.7, 996.6, 996.7, 1029.1, 1029.2, 1034.1, 1034.2).**
For the same cause, disclose_application and disclose_holds map exactly as
check_reference_execution. The mapped region runs from the historical command's
preflight and encode (everything captured_binding does) through resolve and consume; the
caller-limit checks, the history decode and its operation/principal check before it are
unchanged. In that region a missing retained SRX1 or SRA1 document, or a
ReferenceUnavailable rule evaluation, is Unknown (996.7), not invalid_data. Disclosure's
existing captured_binding checks are otherwise unchanged; it gains none of execution's
configuration-document or time-add amount checks (1034.2). Disclosure does not read the
retained configuration document: that execution-only cause (missing, or present and
mismatched) has no disclosure counterpart, and disclosure is unchanged for it (1034.1).
The configuration that disclosure resolves (revision 3, l.98-99) is the complete
configuration from ReferenceConfigurationSource::load of the execution row's
configuration reference. A missing or unavailable configuration surfacing through that
load or through evaluate_reference_rule (a returned refusal, ReferenceUnavailable, or a
thrown missing/unavailable) is Unknown, as in execution. A failure thrown in the region
maps as execution's whole catch does: ReferenceAuthorityInputFailure denied -> Denied,
missing/unavailable -> Unknown, invalid_data/stale/collision ->
ReferenceExecutionFailure(invalid_data); EffectivePermissionFailure facts_unavailable ->
Unknown, its invalid_* and contradictory_individual codes ->
ReferenceExecutionFailure(invalid_data); every non-limit ReferenceInputFailure and
ApplicationServiceInputFailure -> ReferenceExecutionFailure(invalid_data). Denied and
Unknown make the read false where a returned refusal does; nothing partial commits.
Inability escapes unchanged and rolls back (503, 996.6). This replaces Correction 2's
"Other thrown codes are unchanged". captured_binding in the policy and action ports,
SqliteWorkFailure, RetentionFailure and view failures are unchanged.
