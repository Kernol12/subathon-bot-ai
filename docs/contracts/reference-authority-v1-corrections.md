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
