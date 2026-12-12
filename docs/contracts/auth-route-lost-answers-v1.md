# Authentication-route lost answers, bundled-proxy edge — proposal v1

Section 6 of [auth-route-transport-budget-v1.md](auth-route-transport-budget-v1.md) (#604), moved
here verbatim (advisor 604.15) and corrected under advisor 604.17 (R604C-14, R604C-16, R604C-17)
and advisor 604.20 (R604C-20), and in fix round 6 under owner AP (604.25); owner decision AK = D,
#604 comment 7476664138; cites read as there.

## 6. Lost-answer table (AK)

A committed answer can be lost at the edge whenever the edge ends before the answer reaches it
(§2: the pre-`A` delay, K8, K10), and at the host when the final handoff expires (its deadline
clipped to the fixed `T` minus 2000, §4) or the IO owner ends the peer at its first sample at or
after `R`, any `H` of §4 or the output deadline after reply commit. Host truth is kept in
every case: no retry, no new issuance, no raw-token recovery, no delivery claim (C:130–131,
C:459–461, HC39). A refusal answer may follow a committed transparent change (a parameter
upgrade, HC39), which needs nothing from the client; the refusal itself is recovered by a fresh
request. `GE l.` cites [guarded-enrollment-recovery-v1.md](guarded-enrollment-recovery-v1.md) as of 3af39aa4 (revision 1).

| Auth route | Committed truth the client may not learn | Consequence | User recovery | Recoverable |
| --- | --- | --- | --- | --- |
| Local sign-in (`sign_in`; AUTH-01 l.879) | Accepted login and session mint; optional parameter upgrade (AUTH-11 l.966) | A session whose token nobody holds (only its hash is stored, l.359) lives until its lifetime ends (l.347) | Sign in afresh (fresh request, own anchor); revoke the orphan from the own-session list (l.347); the upgrade is transparent | Yes |
| Reauthentication (`reauthentication`; l.347, l.353) | Fresh acceptance; the session's credential replaced at commit, the old one invalid at once (session-lifecycle-v1 l.473–478) | The client's credential no longer works; its replacement is lost | Sign in afresh (session-lifecycle-v1 l.474–475; session-resolution-v1 l.294–298); revoke the orphaned session from the own-session list (l.347) | Yes |
| Initial-owner setup (AUTH-08 l.936, l.351; via API-014) | Owner and local credentials; setup code consumed; registration disabled; initial recovery codes | Codes shown once are lost; retrying the code refuses | Sign in with the chosen credentials; replace the codes after fresh authentication (`replace_recovery_codes`, GE l.122) or by console owner recovery (l.340, l.355; AUTH-10 l.938) | Yes |
| Local invitation registration (l.337; `invitation_registration`, GE l.178) | Account, local credentials and initial codes; invitation consumed | Codes lost; retrying the link refuses | Sign in with the chosen credentials; replace the codes (GE l.122) or by a helper reset (l.355) | Yes |
| Helper password reset completion (AUTH-10 l.938, l.355; via API-014) | New password; sessions revoked; old codes invalidated; new codes | New codes lost | Sign in with the new password; replace the codes (GE l.122) or through another reset link from an authorized administrator | Yes |
| Console owner recovery completion (l.340, l.355; via API-014) | As helper reset, for the owner | New codes lost | Sign in; replace the codes (GE l.122) or run the console recovery again | Yes |
| Recovery-code reset (l.340; `recovery_code_reset`, GE l.118, l.179) | Selected code consumed; new password; sessions revoked (GE l.268); old set invalidated; replacement set | Replacement codes lost; the old set's remaining codes no longer work | Sign in with the new password; replace the codes (GE l.122); else helper reset or console recovery (l.355) | Yes |
| Login-method change (l.347; local credentials l.339, l.353) | New or changed local credentials or method binding other than the Twitch linking flow (Twitch row) | Client does not know whether the change took | Sign in with the new credentials, else the old; repeat the change after fresh authentication; helper reset or console recovery if neither works (l.340, l.355) | Yes |
| Recovery-setting change (l.347; codes l.340) | New recovery settings; newly issued codes, older ones possibly invalidated | Codes shown once are lost | Authenticate afresh and issue codes again; helper reset or console recovery (l.355) | Yes |
| Invitation or helper-reset issuance (`issue_invitation`, `issue_helper_reset`; GE l.120, l.181, l.183) | A live offer whose raw link the issuer never receives | An unused offer lives until expiry (48 h default, l.338; 15 min, l.355) | A separately authorized new issuance (GE l.293); a helper-reset issuance replaces the target's old offer (GE l.69); revoking the lost invitation needs its selection (GE l.121, l.182), which no source here establishes after the loss, so no revocation is claimed and it lives until expiry | Yes |
| Invitation or reset-offer revocation (`revoke_invitation`, `revoke_helper_reset`, `revoke_console_reset`; GE l.121, l.182–184) | The selected offer revoked; nonsecret reply | The issuer does not know the revocation took | The sought effect stands; a fresh revocation revokes only a still-live selected offer (GE l.121), so it is safe to send | Yes |
| Console setup-code or owner-reset-offer issuance (`issue_setup`, `issue_console_reset`; GE l.180, l.183) | Local console sink, no edge (GE l.104–105, l.349): the edge budget does not apply | Not an edge loss | A fresh console issuance replaces the code (l.351; GE l.69) | Yes; edge budget does not apply |
| Twitch sign-in, linking or Twitch-only invitation registration (l.339; AUTH-01) | Outside this producer (no `AuthPurpose`); the invitation route is also outside API-014 (GE l.461) | Not established here | Recovery not established here; owned by the Twitch sign-in/linking and enrollment contracts (#977 CONTRACT-006e, with #251 ACCESS-004) | Not established here |

Token-only rotation (session-lifecycle-v1 l.466–471, l.479), logout (session-lifecycle-v1 l.483)
and own or administrative session revocation (l.347), and the ownership-transfer offer and
acceptance (l.341, l.353; GE l.461–462) are outside this producer too: none has an `AuthPurpose`
or joins through API-014, and no recovery is claimed for them here.

A K9 replay that reaches the host is a new request under the same anchor rule (§2); what the
client sees of it is not established, and no reply to it is claimed. Every route inside this
producer's scope (an `AuthPurpose` route, one joined through API-014 or, for the login-method
and recovery-setting changes, their own reviewed integration gate; not local console issuance,
which has no edge) has a user recovery, so nothing
returns to the owner; the Twitch row is outside it (advisor 604.12). Recovery relies on the
console and helper procedures (l.340, l.355) and own-code replacement (GE l.122), specified,
not implemented (API-014 #603, ACCESS-005): that reachability is this table's dependency and
places no new obligation on those tasks.
