# Authentication-route transport budget, bundled-proxy edge — proposal v1

SESSIONCONTRACT-007 (#604, mvp part), contract stage C1; identity
`subathon.auth-route-transport-budget.v1`. Authority: specification v0.45 §10, §16,
AUTH-01/08/10/11/12, SERVER-01, DEP-04/05/06, TEST-04/05; owner decision **AK = D**
(#604 comment 7476664138, on advisor 604.3, comment 7474884844). Base main
`cb3496fe22662caacbf531783308e6dda8f3840c`; `C:<line>` cites
[host-auth-continuations-v1.md](host-auth-continuations-v1.md) (lines as at blob `03803460`),
`R:<line>` its [rebase](host-auth-continuations-v1-rebase.md). DOCUMENT ONLY: no header,
test, runtime, route, deployment change or capability is supplied. SESSION-012 (#606)
implements it after its own tests stage. Scope: the **bundled-proxy edge only** (pinned
Caddy 2.10.2 with the admitted `deploy/caddy/caddy.json` profile, spec §16 l.526, l.538).
The alternative-proxy edge is #1068; direct TLS stays unavailable (C:124).

## 1. Imports, unchanged

Imported complete and, apart from Correction AK (§7), unchanged, including their failure,
resource, trust and release limits: host-auth-continuations v1 with its rebase, whose three
parts hold the folded rebase corrections RC1–RC20 (C, R; #598, #600); [account ingress v1 r2](account-ingress-v1.md) (AI);
[session transport v1 R2](session-transport-v1.md) (ST);
[host lifecycle v1](api-host-lifecycle-v1.md) with corrections and
[boundary](api-host-lifecycle-boundary-v1.md) (HL);
[host listeners v1](api-host-listeners-v1.md) (LS); [session clock v1](session-clock-v1.md);
[bounded-HTTP foundation v1](bounded-http-foundation-v1.md) (BH).
Delivered prerequisites: #598 (the continuation contract, document only); #593 (bundled
edge admission, PR #1171, merge `eb2187bc`: `launch`, `ready`, `caddy.json`, template
sha256 `fe400a33…` pinned at `edge_admission.py:35`); #588 (umbrella of SESSION-010
slices #891–#894: policy, ingress binding, composition). This file reassigns no obligation
of those contracts or tasks and changes none of their edges. The one amendment this task
makes is Correction AK, which the owner ordered (AK): it is the final section of
host-auth-continuations-v1.md (§7), whose existing lines keep their numbers.

## 2. The best-effort budget producer (AK = D)

**What it is.** One host-owned `AuthBudget` producer per host. For one admitted AUTH
request Q it yields one absolute deadline `D` in checked U64 nanoseconds of the host
elapsed domain, or *unknown*. `D` is the edge part of the transport deadline `T` (§4); `T`
is the "admitted transport response deadline" of C:81 and the transport term of C:458.
`D` is the production counterpart of the test seam `SimulatedBudget` ("Absolute edge
deadline in elapsed nanoseconds, or nullopt when unknown",
`tests/qt/api_013/auth_access.hpp:13–14`), which stays test-only (R:286–288).

**The budget is best effort.** `D = A + E`, where:

- `A` (anchor) is the host's own first byte of Q: the elapsed observation the bounded-HTTP
  foundation takes on IO0 at the positive receive read that started Q, the sample of
  `Core::request_started` that also anchors its request deadline
  (`bounded_http_sdk_adapter.cpp:332–343`, sampled by `sample_now`, `:206–216`; BH l.1006;
  fence comment `session_ingress_fence.hpp:12–14`). Every buffered or pipelined successor,
  started at `before_parse` after its bytes arrived in an earlier read (`:445–453`), has
  `A` unknown: the earlier read cannot be attributed to it, and a later sample never
  stands in for it.
- `E` is the edge's response budget, 15000 ms: Caddy's server `write_timeout` 15 s
  (`caddy.json:12`; ST l.254), which starts after the edge has read the request headers
  (C:108–110). `E` is a fact of the admitted edge identity (§3), never read from a request.

The edge's configured write deadline is `T_hdr + 15000 ms` (K1); when Go enforces it on a downstream
write is unknown ([bundled edge upstream v1](bundled-edge-upstream-v1.md) U12, U20). The edge can end
earlier: the effect of the server `read_timeout` after the body (K10) and Caddy's cancellation (K8) are
unknown. `T_hdr` lies in Caddy's process before `A`. The delay from `T_hdr` to `A` (Caddy routing, the
wait behind `max_conns_per_host`, the Caddy-to-application path, kernel queueing) is **not measured and
not bounded**, so `D` can be later than the edge's real deadline. **`D` is not a proven remaining edge
budget.** Under AK every earlier edge end is accepted; the protection is unchanged: early actual edge
closure cancels and committed truth is retained (C:130–131, C:459–461), with the §6 table.

**Delays it measures on the host.** Because `D` and `T` are absolute, every delay after `A`
is measured by the host and charged against `T` without extra arithmetic: body receipt and
scans on IO, the SESSION-010 release, the post to Qt and Qt queueing before
`try_begin_auth` (admission delay), and every later stage, worker and handoff wait. At each
check the host uses `T − now` against its own fresh observation (C:436–438).

**Finite response margin.** Unchanged 2000 ms (C:81, R:268–269): lease
`min(admission + 12000, T − 2000)`, pipeline `min(admission + 10000, lease)`, refusal when
`T − admission <= 2000` (C:126–129), where `T` is the transport deadline of §4.

**Requests and policies it applies to.** Only a request whose route index maps, in the trusted
compiled route table, to an `AuthPurpose` (`sign_in`, `reauthentication`;
`api_host_auth.hpp:59`; R:250–253) and whose SESSION-010 snapshot (`Provenance.pin`,
`session_ingress.hpp:32–38`) is the bundled edge of §3. Setup, reset, invitation and recovery
routes join only through API-014 (#603); the login-method and recovery-setting changes of §6
join through API-014 or their own reviewed integration gate. This producer stays unchanged.
Every other route keeps its API-001 deadlines (C:90–92); the producer is never read for it.

**Never an input.** A client header or body field (including `Date` or any start-time
field), a cookie, a copied `Facts`/`Snapshot`/policy DTO, a configured timeout alone
(C:111), Caddy's clock or any cross-process clock equality, a guessed maximum delay
(C:120), a persisted or previous-process instant (HL l.170–171, l.192–193).

**Unknown keeps authentication unavailable.** AK settles only that an edge end before `D` (the
pre-`A` delay, K8, K10) is not bounded. K9 and K11 are not inputs to `D` (advisor 604.12): a K9
replay is a new request under the same anchor rule (its own `A` only if a positive read starts
it, else `A` unknown); K11 transit or buffering before `A` is pre-`A` delay, after `A` (a later
body segment, say) the host measures it against `T`, and on the answer's way out it can only
delay or lose the answer (§6); a K11 close the host observes late or never is an edge end AK
accepts, which cancels Q only once observed (C:130–131).
Admission still requires the exact loaded edge profile and channel isolation (AI l.331–332;
§3). Every other unknown makes `D` unknown and `try_begin_auth` refuses `unavailable` with
nothing reserved (R:240–243; "Missing trustworthy transport budget refuses admission", C:81):
no registered producer; unknown `A` (every buffered successor; the foundation read of §3 not
admitted); elapsed failure, regression or overflow of `A + E` (HL l.174–187, no saturation); a
provenance or identity mismatch (§3).

## 3. Additive binding

- **Edge identity.** Host composition registers the producer cold, before listener
  registration, with exactly one admitted bundled edge pair: `Facts::edge_artifact`
  (the pinned binary, `edge_admission.py:34`) and `Facts::edge_config` (an admitted template)
  (`session_policy.hpp:35–39`), mapped to `E = 15000`. `E` applies only when the pin's
  `Facts::mode == proxied`, its `forwarding_grammar` is the #888 stock Caddy grammar that
  SESSION-010 implements (`session_ingress.hpp:56–59`), and both ids equal the registered
  pair. Any other mode (`direct_tls`, `direct_plain`, `unspecified`), grammar or pair is
  unknown. The pair is selected by identity, never by a copied value.
- **Dependency on #1206.** The template admitted at the base (`fe400a33…`) has Finding 2:
  a pooled upstream connection's per-read deadline can end Q's first response byte before
  `T_hdr + 15 s` (research-f2 `findings.md`, sha256 `f6bc0f9a…`). The producer may be
  registered only with an `edge_config` whose admission under #1206 records that no
  upstream read deadline armed before Q is written can end Q's first response byte earlier
  than the server `write_timeout`. Either #1206 option may satisfy this; neither is assumed.
  Status: #1206 is open (`mvp`); its admission is planned and unknown until merged. Before
  then, production has no registered producer and auth stays unavailable.
- **SESSION-010 scope and policy source.** The anchor is keyed by the foundation's
  (listener, connection, sequence). It is read on IO0 in the same request callback as
  SESSION-010 `release` (R:255–256), before that callback returns, and must equal the
  handoff's `Provenance{listener, connection, sequence}` exactly. It travels to Qt only
  inside host-private admission state with the `AuthPeer` and is consumed once by
  `try_begin_auth` inside its one synchronized step (`api_host_auth.hpp:242–244`, R:237–243,
  RC15). `Handoff`, `Provenance`, `AuthHandoffSink`, the Fence and every SESSION-010
  signature stay unchanged. Policy currency stays `is_current(pin) && acquire() == pin`
  (R:161–170); the producer adds no second policy check and no policy authority.
- **Host lease and pipeline.** `try_begin_auth` copies `D` and `R` (§4) into Q's private record
  as absolute deadlines (C:52–53) and fixes `T` there once (§4). The lease, pipeline,
  stage-entry and handoff formulas of C:80–83, C:226–229 and C:457–458 are unchanged; only
  their transport term is now defined, as `T` (§4). No renewal, re-derivation or second budget
  exists for Q.
- **Ownership of the change.** SESSION-012 (#606) owns the producer and its registration on
  `AuthHost` (additive; the absent case is the existing G4 refusal). The foundation keeps
  no per-request first-read sample today (`sample_now` overwrites it, `:206–216`; only
  `request_deadline` is kept). Status: dependency on the API-016 foundation, added by #606
  (SESSION-012); unknown until admitted; without it all bundled-edge auth is unavailable
  (advisor 604.7). No other contract is reopened.

## 4. Deadline reconciliation

`T` (transport deadline) = `min(D, H, R)`, fixed once by `try_begin_auth` at Qt admission from
`D`, `R` and the `H` exposed then, and never re-derived (advisor 604.12). An `H` not exposed
then, or a later shorter one, is enforced only by its IO owner, which ends Q as a disconnect at
its first sample at or after that deadline (equality expires; a timer only wakes the owner, HL
l.188–191, BH l.997–1000); it never lengthens or re-derives `T`, the lease or the pipeline.
Correction AK-2's "remaining 15000 ms" is `T − admission`, and its "Recheck … at every delayed
IO handoff" checks against this fixed `T`.
- `R = A + request_ms` is the foundation's request deadline. It has the same anchor as `A`
  (`:332–343`), stays active until reply commit (`:360–366`, expiry at equality `:370`; BH
  l.1006), and its IO owner ends Q as a disconnect at its first sample at or after `R` (as
  for `H`). `request_ms` is **observed** as 5000
  in the shipped composition (`api_host_drogon.cpp:545–548`, the third duration in `Limits`
  order, `bounded_http.hpp:79`); it is not a constant of this contract. With 5000 and no
  earlier exposed `H` (true in the shipped composition), `R` precedes `D` by 10000 ms, so
  `T = R`, and the existing clip rule (C:126–129) gives lease `min(admission + 12000, A + 3000)`, a
  pipeline within it, and refusal for an admission at or after `A + 3000` (TB22). Whether auth
  gets a longer request profile is not decided here (advisor 604.7).
- `H` is the earliest other host network deadline that the peer's IO owner applies to Q's
  response and exposes at Qt admission (foundation `Limits`, `bounded_http.hpp:79`; TB23).

| Deadline | Owner | Relation to `D` and the host lease/pipeline |
| --- | --- | --- |
| Edge `read_header_timeout` 10 s, `idle_timeout` 30 s | Caddy server (`caddy.json:12`) | `read_header_timeout` applies to reading request headers. `idle_timeout` applies while waiting for the next request. Neither is an input to `D`. |
| Edge `read_timeout` 15 s | Caddy server | Effect after the body is read is unknown (§5 K10); may end the edge earlier, with the §6 consequence; not relied on. |
| Edge `write_timeout` 15 s from `T_hdr` | Caddy server | Source of `E`; Caddy's configured write deadline is `T_hdr + 15 s` in Caddy's own clock (K1), and when Go enforces it is unknown (bundled-edge-upstream-v1 U12, U20); its position against `D`, the actual connection closure and when the host observes it are unknown (K8, K15, K16; §6). |
| Upstream `dial_timeout` 3 s; slot wait at `max_conns_per_host` 64 | Caddy transport (`:46–48`) | Before `A`; unmeasured (§5 K5, K7). |
| Upstream per-read `read_timeout` 15 s on pooled connections | Caddy transport (`:48`) | Finding 2; the producer is unregistered until #1206 (§3). |
| Upstream `response_header_timeout` 15 s | Caddy transport (`:46`) | Go arms the 15 s timer after receiving the successful upstream write notification (§5 K4). Its expiry is due no earlier than `T_hdr + 15 s`. |
| Upstream `write_timeout` 15 s per write | Caddy transport (`:48`) | Caddy sets a 15 s deadline per upstream socket write. When Go enforces it is unknown. What follows a failed write and what the host observes are untraced here (K6 traces only a pooled read failure). The host does not rely on this deadline. |
| Foundation request deadline `R`, `request_ms` observed 5000 | Host IO owner (LS l.271–277; BH l.1006) | Unchanged; same anchor as `A`; in `T`; Q expired from `R` and ended at its IO owner's first sample at or after `R`, unless the reply is committed earlier. |
| Foundation accept, idle, output deadlines | Host IO owner (LS l.271–277) | Unchanged; accept and idle end before `A`; output starts at reply commit (`:1440`), after the final handoff; an earlier one exposed at admission is `H`. |
| Original lease, pipeline | Host (C:80–81) | Unchanged formulas with `T`. |
| Stage queue entry 5000 ms | Host (C:82, C:226–227) | Unchanged; clipped to the lease, and to the pipeline only while the password pipeline is live (C:82; after plaintext drain a downstream stage keeps the lease, C:92–94, HC04). |
| Final handoff | Host (C:83, C:457–458; RC14) | `min(original deadline, completion + 5000, T − 2000, stop/peer)` with the fixed `T`, rechecked at every delayed IO continuation; no callback renews it. |
| Stop network drain 5000 ms | Host (HL l.235–252) | Unchanged; `D` never extends it. |
| Ordinary API-001 deadlines | Host (C:90–92) | Unchanged; no budget applies. |

**Preserved rules.** The producer reads no field, body or target, adds no header, counts no
field occurrence and changes no cardinality or framing (AI l.223–253; ST §1.2). It adds no log
or diagnostic site; edge logging stays discarded (`caddy.json:3`) and host output stays fixed
codes and counts (AI l.284–293). It owns no secret, so no erasure duty is added or removed
(C:477–489 unchanged). Reload follows AI l.320–339 and `deploy/caddy/README.md` l.101–103
unchanged: an edge configuration change is a stop and a new launch, a new admission, fresh
readiness and a new policy generation; old requests keep old facts and end by the existing
currency checks or by the observed close of their drained or closed channel (AI l.321–323);
`D` and `T` are never re-derived or carried across generations.

## 5. Ownership and lifetime

| Item | Owner and lifetime |
| --- | --- |
| Current source | The API-001 shared `native_ws::ElapsedSource` the foundation already samples (`bounded_http_sdk_adapter.cpp:96`, HL l.163–168); no new clock, factory or UTC (session clock v1 untouched). |
| Producer object | Host composition creates it cold before listener registration; inert from the first consumed stop (no value for a new admission); destroyed on Qt after the host's network and callback barriers (C:559–570). |
| Per-request anchor | Fixed storage per foundation peer slot (`slots()`, `session_ingress_fence.hpp:18–19`); one U64 plus its key. Written only at the positive read that started Q (a buffered successor writes nothing, §2), so at most one value is live per slot; read and cleared in Q's SESSION-010 release callback, or cleared at Q's or the peer's earlier end; never allocated per request, persisted or restored. |
| `D`, `R`, `T` in Q | Three U64 in Q's private record until Q's terminal state (C:461–463). |
| Secret copies | None: `A`, `E`, `D`, `H`, `R`, `T` and the keys are nonsecret; no password, token or header byte passes through the producer. |
| Logs, resources, transport | No log site; no allocation after composition; no socket read, write or timer of its own; no message to the client or edge. |

**Dependency capabilities** (AGENT_WORKFLOW "Contracts"; unknown is never a supported
capability: no rule here depends on an unknown row for safety, only for the budget's use).

| # | Behaviour relied on or excluded | Status and source |
| --- | --- | --- |
| K1 | Caddy server `write_timeout` 15 s, anchored at the time Go samples to arm the server write deadline when `readRequest` returns | Contracted: C:108–110; ST l.254; `caddy.json:12` |
| K2 | Caddy runs the handler, hence forwards Q, only after reading Q's headers (`T_hdr` before `A`) | Observed: Go `server.go` readRequest at `6e676ab2`, quoted in `build/evidence/604/c1-author/README.md` Finding 1 |
| K3 | Pooled upstream connection keeps a read pending whose deadline was armed at idle start | Observed: research-f2 `findings.md` §1–§2 (Caddy `551f7937`, Go `6e676ab2`); fix #1206 |
| K4 | `response_header_timeout` starts after the upstream write | Observed: `findings.md` §2, "Bounds that follow" |
| K5 | Go's wait behind `max_conns_per_host` has no timer besides the request context | Observed: `findings.md` §3 |
| K6 | An upstream read failure closes the upstream connection (`pc.close`) | Observed: `findings.md` §2 step 3 |
| K7 | End-to-end bound of the Caddy slot wait and routing before forwarding | Unknown: `findings.md` §3 (reverseproxy.go tail unread) |
| K8 | Caddy closes or cancels the upstream exchange when the client side ends early | Unknown: `findings.md` §3, last bullet |
| K9 | Edge retry of a forwarded login POST (Go replay, Caddy `tryAgain`) | Unknown: `findings.md` §2 steps 4–5; a replay would reach the host as an independent request |
| K10 | Effect of server `read_timeout` after the body is complete | Unknown: not traced |
| K11 | Rootless Podman path (Caddy host service, application container): transit, buffering, close propagation | Unknown: spec l.538; `deploy/podman/README.md:3` |
| K12 | Rootful Podman and Docker Compose paths with containerized Caddy | Unknown: spec l.538, l.957 (DEP-06), l.958 (DEP-07); no admission |
| K13 | Host elapsed source: Linux `CLOCK_MONOTONIC`, read-only, suspend excluded | Contracted: HL l.163–168; R:35 |
| K14 | The foundation samples that source at request start and anchors the request deadline | Observed: `bounded_http_sdk_adapter.cpp:206–224, 332–343` |
| K15 | Equality or suspend behaviour of Caddy's timers versus the host clock | Unknown: never an input |
| K16 | Kernel queueing between Caddy's write and the host's read | Unknown: part of the unmeasured pre-`A` delay |
| K17 | No edge reload path: admin closed, nothing persists; a change is a new launch | Contracted: `caddy.json:2`; `deploy/caddy/README.md:101–103` |

Totals: 3 contracted (K1, K13, K17), 6 observed (K2–K6, K14), 8 unknown (K7–K12, K15, K16).

## 6. Lost-answer table (AK)

Moved verbatim to the companion [auth-route-lost-answers-v1.md](auth-route-lost-answers-v1.md)
(advisor 604.15) and corrected there under advisors 604.17 and 604.20 and owner AP (604.25). Every §6
reference in this file points to the table there.

## 7. Correction entry for host-auth-continuations-v1 l.107–130 (owner AK = D)

Applies to the **bundled-proxy edge**. For the alternative edge the old text stands until
#1068 decides. The entry (AK-1, AK-2 and the reading of C:81) is the final section
"Correction AK (owner decision AK = D, 7 Dec 2026)" of
[host-auth-continuations-v1.md](host-auth-continuations-v1.md), moved there unchanged
(advisor 604.5); C:8 points to it.

## 8. Examples

Independent document oracles, not tests. **Defaults for every row:** milliseconds of the
host elapsed domain (×1000000 for stored ns); snapshot `g1` with `mode = proxied`, stock
Caddy grammar and the registered post-#1206 edge pair, so `E = 15000`; route `sign_in`;
producer registered; Q's first byte read at `A = 1000` by a positive read; SESSION-010
release on IO at 1300; `try_begin_auth` on Qt at 1500 with every other gate passing there and
at every later check; no earlier host network deadline, exposed or not, than `D` (so
`request_ms` ≥ 15000; the shipped 5000 is TB22); no stop, peer end or final completion of Q
other than one the row states or its `R` or `H` forces at its IO owner's first sample at or
after it (§4). Hence `D = 16000`, `T = 16000`, lease `min(13500, 14000) = 13500`, pipeline
`min(11500, 13500) = 11500`, first-stage entry deadline `min(6500, 11500, 13500) = 6500` (the
password pipeline is live from admission, C:80, C:329, so its clip applies, C:82).

| ID | Deltas from the defaults | Required oracle |
| --- | --- | --- |
| TB01 Defaults (actual earlier anchor) | none | Admitted; `A` is the read at 1000, not release (1300) or admission (1500); `D` 16000, `T` 16000, lease 13500, pipeline 11500. The anchor slot is cleared in Q's release callback; Q holds `D`, `R` and `T` only. |
| TB02 Buffered successor | Q's bytes arrived in a read at 1000 while the predecessor held the slot; `request_started` runs at `before_parse` at 1400; Q's release on IO at 1450 | `A` unknown: unavailable at admission (1500), nothing reserved. Never `A` 1000 by attribution, never `A` 1400 / `D` 16400. |
| TB03 Unmeasured delay | Simulated edge: it waits 4000 ms behind its slot limit before forwarding Q. Event order on the fixture's host timeline: Q's final completion at 9000; the simulated edge ends its response write at 11000 (a supplied simulated event, not derived from `E`, the slot wait or Caddy's clock, K15); at the final handoff at 12500 the host has observed no peer end | Host still computes `D` 16000 (best effort); handoff deadline `min(13500, 14000, 14000, stop/peer)` = 13500 (no stop; the peer term, `R` or any `H`, is ≥ 16000), so the handoff at 12500 is eligible and proceeds. The answer is lost at the edge (its write ended at 11000, before the handoff); committed truth kept; no retry or delivery claim; §6 applies. |
| TB04 Anchor sample failure | The elapsed read at Q's first positive read is unavailable or below the prior IO observation | Foundation ends the peer `elapsed_failed`; no anchor, no Q, nothing reserved. |
| TB05 Overflow | `request_ms` 5000; `A` an instant with `A + 5000 ms` ≤ `2^64 − 1` ns < `A + 15000 ms`; release at `A + 300`, `try_begin_auth` at `A + 500` | The foundation deadline `A + 5000` is representable and the peer stays open; `A + E` overflows, so `D` unknown: unavailable, nothing reserved; no saturation or wrap. |
| TB06 Cross-thread order and regression | (a) An explicitly simulated Qt elapsed sample reads 999 at admission, after the IO release at 1300 on the shared clock. (b) Later the same Qt owner reads 1500, then 1499 | (a) Not a regression: `D` 16000, lease `min(12999, 14000)` = 12999, pipeline 10999, entry deadline `min(5999, 10999, 12999)` = 5999. (b) Elapsed failure: no next stage, queued work cancelled (C:438–440). |
| TB07 Missing producer | No producer registered on a simulated composition that compiles an AUTH route (the G4 case, R:286–288); stock composition compiles none (R:253) and never reaches `try_begin_auth` | `try_begin_auth` refuses unavailable; permit free; no record, lease or job (R:240–243, G4). |
| TB08 Foreign key | The anchor record is (L, C, 7); the handoff names L′, C′ or sequence 8 | Unavailable, nothing reserved; no fallback to another slot's anchor. |
| TB09 Wrong edge identity | Separate cases: (i) the pin's `edge_config` is the admitted base template `fe400a33…`; (ii) simulated producer input: its `edge_artifact` is not the pinned binary (`edge_admission.py:34`); (iii) simulated producer input: mode `direct_tls`, `direct_plain` or `unspecified`; (iv) simulated producer input: another grammar; (v) a copied `Facts` with the registered ids under a pin that an explicitly simulated publication made not current | (i)–(iv) The producer gives unknown: unavailable. On a real policy (iii) and (iv) fail at an earlier boundary, before auth admission: the ingress binding hands off only `ingress_unavailable` for every mode but `proxied` (`session_ingress.hpp:56–57`, `session_ingress.cpp:94`, `:229–237`), `unspecified` also fails policy validation (`session_policy.cpp:35–47`), and another grammar fails publication (`session_host.cpp:45–47`). (v) Refuses by the existing currency check (R:161–170). |
| TB10 Not an AUTH route | A reference request on the same edge | Producer not read; ordinary API-001 deadlines unchanged; anchor cleared unread in its release callback. |
| TB11 Client time input | Q carries `Date`, a start-time header or a cookie naming a time | No effect: `D` 16000. |
| TB12 Pre-admission delay | `try_begin_auth` at 13999 | Remaining 2001: admitted; lease `min(25999, 14000)` = 14000; pipeline 14000; entry deadline 14000. |
| TB13 Equality | (a) `try_begin_auth` at 14000. (b) Final completion at 9000; in two independent trials, the final handoff at 13499 and at 13500 (one completion has one once-only handoff, C:454–455) | (a) Remaining 2000: refuses, nothing reserved. (b) Handoff deadline `min(13500, 14000, 14000, stop/peer)` = 13500 (no stop; the peer term, `R` or any `H`, is ≥ 16000): 13499 eligible; 13500 expired (equality expires, C:81). |
| TB14 Shorter transport deadline | (a) The peer's request deadline `R` is 9000 (`request_ms` 8000). (b) `R` is 3500 (`request_ms` 2500) | (a) `T` 9000; lease `min(13500, 7000)` = 7000; pipeline 7000. (b) Remaining 2000: refuses. |
| TB15 Early edge closure | Acceptance commits at 6000 (`accept_verified`); the upgrade helper call that follows it starts at 6200 and returns at 9000; simulated edge: it closes the upstream connection, and Q's IO owner observes that close at 7000, while that call is running | Q cancelled at 7000; results suppressed; permit and buffers held until the call returns (9000) and drains; the committed acceptance stays; no retry or new issuance. |
| TB16 Policy reload | Same running host and registered edge pair; Q's (`g1`) first stage enters before its 6500 entry deadline and commits before 2000; its verify helper call then runs on the worker (off the writer, C:591) from 2000 to 7000; an explicitly simulated policy change that leaves the edge pair, its loaded configuration and Q's channel admitted and compatible (no edge relaunch, `deploy/caddy/README.md` l.101–103; no channel drained or closed, AI l.321–323) publishes `g2` (AI l.309) on Qt at 5000, while that call runs; Q's connection stays open; Q's next check is at 7000, when that call returns, before its next stage is posted (current policy checked, C:223–225), inside pipeline 11500 and lease 13500 | Q ends unavailable at that check (`g1` not current, R:161–170), not `disconnected`; `D` and `T` are not re-derived or carried. A fresh request under `g2` that starts on a new positive read gets a new anchor and `D` from the same registered pair. |
| TB17 Stop | Stop consumed at 6000 | Q cancelled; no new admission; `D` does not extend the 5000 ms stop drain; the producer is inert and destroyed after the barriers. |
| TB18 Native work outlives deadlines | A helper call starts at 11000 and returns at 60000 | Pipeline 11500, lease 13500 and `D` 16000 all pass; result suppressed; permit and buffers held until 60000 and drain; no renewal; no delivery claim. |
| TB19 Refusal before admission | An AUTH request refused by its sign-in guard (Origin) at release | No Q; nothing of the producer retained after the callback; a later request on the slot gets an anchor only if it starts on a new positive read (TB02). |
| TB20 Handoff clip | Final completion at 9000 | Handoff deadline `min(13500, 14000, 14000, stop/peer)` = 13500 (no stop; the peer term, `R` or any `H`, is ≥ 16000). |
| TB21 Disconnect before admission | Simulated edge: it closes the connection, and Q's IO owner observes that close at 1400, after release | `try_begin_auth` refuses `disconnected`; `D` discarded; nothing reserved. |
| TB22 Shipped request deadline | (a) `request_ms` 5000 (observed), so `R` 6000; (b) separately `try_begin_auth` at 4000 | (a) `T` = `R` = 6000; admitted; lease `min(13500, 4000)` = 4000; pipeline `min(11500, 4000)` = 4000; entry deadline 4000. (b) Remaining 2000: refuses, nothing reserved. |
| TB23 Exposed earlier `H` | (a) `request_ms` 10000, so `R` 11000; a simulated IO owner exposes `H` 9000 at admission. (b) Then, at 4000, the same IO owner applies a shorter 6000; its next sample of Q is at 6000 | (a) `T` = `H` = 9000, fixed at admission; lease `min(13500, 7000)` = 7000; pipeline 7000; entry deadline `min(6500, 7000, 7000)` = 6500. (b) The 6000 re-derives nothing (lease and pipeline stay 7000); Q is expired from 6000, and the IO owner ends it as a disconnect at its sample at 6000 (equality expires, HL l.189–191). |
| TB24 First-read observation not admitted | Otherwise the defaults, with the producer registration simulated (an isolated seam: production registration needs #606 implemented, §9); the foundation exposes no first-read observation (#606's API-016 commit not admitted) | `A` unknown: unavailable at admission, nothing reserved; no fallback to release (1300) or admission (1500) time. |

## 9. Review and downstream gates

Tier A: independent Claude initial review, Codex verification and a fresh Claude closing
review of the exact revision; the author records no approval. Then SESSIONTEST-012/
SESSION-012 (#606) author its tests from §8 under "Case tables" (state and event rows,
refusal precedence), with simulated foundation samples labelled simulated. Registration of
a production producer needs #1206 merged and #606 implemented; ACCESS-008 (#585) and the
#412 chain keep their own gates. All seven integrations, three exchange-rate providers,
the alternative proxy (#1068) and the full release scope stay required.
