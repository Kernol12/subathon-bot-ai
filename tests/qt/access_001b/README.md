# ACCESS-001b identity producer tests

Rows R01–R12, R34 and R35 of the
[#1401](https://github.com/Kernol12/subathon-bot-ai/issues/1401) case table (Part 1, advisor
decisions 1401.3 and 1401.5) and rows R13–R33 and R36p of
[#1409](https://github.com/Kernol12/subathon-bot-ai/issues/1409) (ACCESS-001c, advisor 1409.1;
R36h is #1306). One QtTest method per row, one process each. Expected values come from
guarded-enrollment-recovery-v1.md, identity-enrollment-v1.md and identity-storage-v1.md (D7–D10),
never from a run. Text answers are compared whole, with near-miss probes.

| Rows | What they check |
| --- | --- |
| R01–R05 | P6: a stored key is found; case folds; near misses are missing; a U1 refusal is `invalid_data` (also unbound to SQL, and at the host's M1 select); keys are per installation |
| R06 | Below v27 (sealed v26 head): P6 and P7 answer `unavailable`; at the host's head-10 store too |
| R07 | Unbound or revoked: P6, P7 and P8 answer `unavailable` |
| R08–R10 | P7: insert on absence (folded key, normalization 1, two 64-hex refs); a present key or a keyed account is a collision; an expected image, revision or detail is `unavailable`; no write on refusal |
| R11–R12 | P15: two draws are 64 lowercase hex and differ; a colliding candidate commits nothing |
| R13–R17 | P8: owner exists from the permission head or a closed T2; a corrupt head is `invalid_data`; the current code; P8–P14 below v27 answer `unavailable` |
| R18–R25 | P9: issue and replace a code with a new revision; a stale image, an owner, a replay, a replaced code or an issue after closure is refused with T2 unchanged |
| R26–R27 | P10's M1 witness while no head exists; P11 bootstraps the owner with no roles |
| R28–R30 | P12's set facts; P13 inserts the set and eight codes; a selector used twice is a collision with nothing written |
| R31–R33 | P14: ordinals, stage UTC and one operation reference per execution; M1's final-stage rows; refused events write nothing |
| R36p | P9 and P14 stage in the bound transaction: visible in-session, gone after the rollback |
| R34–R35 | Both stage bodies bind the producers to their session and stage clock, and revoke them before F5 and COMMIT, also on a throw |

**Stores.** Producer rows use the production fresh-store entry on an empty file (v27), seeded
by plain SQL. R06's v26 head is built as access_001a builds it (`build_v26`, advisor 1401.7).
Host rows run the real API-013/014 host on the API-014 rig (head 10).

**Build and run.** Built with `SUBATHON_BUILD_API_014_STAGE1` in the native job:
`ctest --preset api-host-native-debug -L '^access-001b$'`.
