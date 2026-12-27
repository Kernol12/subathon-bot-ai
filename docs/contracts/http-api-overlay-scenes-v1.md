# HTTP API — overlay scenes v1, revision 1

[#1849](https://github.com/Kernol12/subathon-bot-ai/issues/1849), the scene reads of
[#1521](https://github.com/Kernol12/subathon-bot-ai/issues/1521) and the scene grants of
[#1517](https://github.com/Kernol12/subathon-bot-ai/issues/1517). Specification v0.45 §§2, 8, 11
and 13, VIEW-04, decisions 1395.7, 1395.8 and 1395.11 to 1395.13. Identity
`subathon.http-api.overlay-scenes.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). [Scenes](http-api-scenes-v1.md) defines
how a scene is saved and published.

## 1. Routes

| Route | Extra request field | Complete 200 body |
| --- | --- | --- |
| GET `/api/v1/overlay/scene-state` | None | [SceneState](../../schemas/http/api-v1/examples/scene-state.json), UTF-8 JSON |
| GET `/api/v1/overlay/scene-part` | One `X-Subathon-Part` | One part of the frozen text or of one file, original bytes |
| GET `/api/v1/scene-links` | One `X-Subathon-Scene` | [SceneLinks](../../schemas/http/api-v1/examples/scene-links.json), the state of the link of one scene |
| POST `/api/v1/scene-links/issue` | None | [SceneLinkIssued](../../schemas/http/api-v1/examples/scene-link-issued.json) |
| POST `/api/v1/scene-links/revoke` | None | [SceneLinkRevoked](../../schemas/http/api-v1/examples/scene-link-revoked.json) |

The release serves its own public `/overlay/scene` HTML with no-store and nosniff. Without a
verified HTTPS origin only the public page is available. Neither overlay read advertises a
capability. The state path and the spelling and meaning of `page` stay fixed across releases. The
rest of the answers may change with the matching page.

## 2. Link and authority

One current link per installation and saved scene follows only that scene's live publication,
including later publishes and restores. It survives restarts. A link grants neither history,
drafts, other scenes, arbitrary files, viewer or account access nor commands.

### 2.1 Link routes

The three link routes are a separate owner family with the access, forms, failure order and
recovery of [overlay links](http-api-overlay-links-v1.md) §§1–5. The timer and progress protocols
and stores stay unchanged. The capability `api.scene-links.v1` is its own. It is advertised only
with the verified edge, when enabled and when the page `/overlay/scene` is built into the same
release. Otherwise the owner would get a link that shows nothing.

- GET reads the link state of one scene. Commands and replies have `scene_ref` in place of
  `overlay`, and the state has one entry in `overlays`. The header field and `scene_ref` carry the
  1 to 256 bytes of the SceneId as lowercase hex, two digits per byte. Both POSTs take the same
  closed [SceneLinkCommand](../../schemas/http/api-v1/examples/scene-link-command.json).
- Only the current owner acts. Policy, session, owner and expected generation are checked for a
  change in one writer unit. Each change advances the generation and the audit once. A redundant
  revoke writes nothing. Replacement and revocation take effect at commit. After a conflict, a 503
  or a lost reply the client reads the state and never repeats a command by itself. After a 409 it
  reads the links and the [heads](http-api-scenes-v1.md) before it offers the action again.
- A scene is **saved** when it has at least one committed draft or publication. For a scene that was
  never saved:
  - GET gives the same 200 as for a saved scene whose link was never made, with `state` `none`,
    `generation` "0" and `changed_utc_ms` null. It does not say whether the scene exists. GET
    `/api/v1/scenes/heads` shows the live entry and the draft that the client names.
  - Issue with "0" gives 409 `conflict` without detail and writes no link, generation or audit row.
    This check stands directly after the one of the generation (overlay links §3, step 4). Publishing
    gives the same answer for a missing target. A 409 to a repeated issue therefore does not show
    that the first one was committed.
  - Revoke with "0" gives `unchanged`, as for any link that was never made. Another generation gives
    409.
- A scene that is saved but not yet published may get a link. Until the first publication its page
  gets 503 and shows nothing (§6).
- Only the acknowledged issue success returns the link, once. It is the verified origin plus
  `/overlay/scene#credential=<token>`. Links have no expiry. A configurable expiry remains in #1517
  and will use the same 403.
- The token and the digest bound to the installation are those of [overlay grants](overlay-grants-v1.md)
  §2 with projection byte 3. A separate table keeps one row per installation and scene with a
  unique active digest. A revoked row has no active digest. Generation and audit consistency are
  kept and checked per scene.

### 2.2 Overlay reads

The page accepts only the single credential fragment of the fixed pages. Without a usable fragment
it shows unavailable and sends nothing. When the fragment changes it goes silent, cancels all work,
discards its data and reloads before it reads again.

Both overlay GETs apply [HTTP API v1](http-api-v1.md) §§1–6 and
[overlay reads](http-api-overlay-reads-v1.md) §§1–2 for limits, correlation, failure priority and
guard. Only the success of a part has another representation (§4). The request has no body,
Content-Type, query, conditional or Range, and there is no redirect or CORS. The limits of 4,096
bytes for the request and 65,536 bytes for a success body stay.

- The page uses a same-origin GET with one `Authorization: Bearer <token>`, no cookies, referrer or
  cache. Token and grant digest stay out of targets, read bodies, replies, diagnostics and logs. Raw
  credentials are never queued.
- After the representation checks the server requires trusted `overlay_read` ingress and the
  matching policy and guard revision. It rejects account cookies. An optional Origin and CSRF marker
  must pass the checks of the fixed pages. It prepares the digest synchronously and discards it on
  refusal.
- The Qt owner checks the current grant through the writer before any protected lookup and again
  immediately before it hands off each complete answer, also after a wait. Both checks require the
  same installation, scene, generation and digest. A selector grants nothing. No permit is cached.
- **State:** the last check is about the link only. The live selection is taken once, in the turn of
  the owner thread (§3), and not compared again. An answer that is a few milliseconds old is right,
  and the next one shows the new revision.
- **Part:** the last check also requires that the requested revision is still the live selection. An
  older revision gives 503.
- Each request settles once, even on inline completion. Late work is discarded on disconnection. No
  read writes, advances the timeline or releases an action, and no partial observation is sent. All
  replies are uncompressed, no-store and nosniff.

## 3. SceneState

A closed object, every member required once. The page reads `page` first, before it interprets the
version or any other member. Hex is lowercase throughout. New lengths, indices and times are
unsigned decimal strings without leading zeros except "0". Imported types keep their own rules.

| Member | Value |
| --- | --- |
| `version` | `subathon.overlay-scene-state.v1` |
| `page` | Build identifier of the matching page, 1 to 64 ASCII characters from `[a-z0-9.-]`. It changes with the page or its protocol |
| `revision` | SHA-256 of the exact frozen scene text, 64 hex digits |
| `scene_bytes` | Length of that text in bytes, "1" to "8388608" |
| `timer` | The whole [TimerLifecycleState](http-api-timer-lifecycle-v1.md#2-get-apiv1timer-timerlifecyclestate), or null when unused |
| `progress` | The whole [MilestoneProgress](http-api-milestone-progress-v1.md#2-response-body), or null when unused |
| `presentation` | Null when unused or no milestone is current, otherwise exactly `{id, milestone_ref, duration_ms, elapsed_ms}` |

The presentation `id` is 16 opaque bytes in hex, stable for the occurrence and fresh for each new
one, also after a restart. `milestone_ref` is the exact 1 to 256 bytes of the milestone in hex.
Duration and age are nonnegative Signed64 milliseconds with 0 ≤ age < duration.

At publication the server determines from all bindings, conditions and tracks which projections the
scene needs. A state read then has this order:

1. The first check of the link.
2. The timer.
3. In the turn of the Qt owner that receives the timer, outside any open writer unit: the committed
   live publication, then the needed progress and the current presentation.
4. The last check of the link.

Each needed observation keeps its own readiness checks, and an unavailable one fails the whole
read. A projection that the scene does not use is null and its readiness does not matter. A credit
committed between the two observations can show in progress and presentation now and in the timer one
answer later. The page never combines separate polls.

A binding that is known not to apply uses its inert fallback or stays empty. Only true conditions
activate. A static scene can load before the Start. Needed progress before the Start gives 503.
Actual progress is used throughout a sequence. Only a currently presented milestone selects an
announcement or motion. Achievement alone, pending groups, skips and gaps select none.

The presentation follows the
[timeline](scene-bindings-conditions-timeline-v1.md#5-presentation-and-clock-observations) on
[start, start + duration). The default duration is 10,000 ms, followed by a gap of 1,000 ms. Pausing
the queue gates new starts. OBS never gates it. Until #294 delivers milestone actions, after a
credit commits, its newly reached milestones are enqueued in threshold order in `MilestoneTimeline`
without actions, with those defaults. This presentation lives only in memory, replays nothing after
a restart and never releases, holds or pays anything.

## 4. Frozen scene and parts

Every publish or restore checks permission, expected heads, the immutable target, complete
dependencies, the actual required features and compatibility with each intended output. It makes a
fresh publication, also for restored content. The server validates once, at publication.

It refuses a SceneId over 256 bytes, autoplay, motion tied to the scene start, unsupported
requirements and operands that these projections do not have. Milestone motions use the current
presentation. For a browser scene the actual use is the publish or restore: each file's actual bytes,
profile, rights and notices are checked then, and expired or revoked evidence is refused. The rights
and notices are not checked again for each part. If a right ends later, the owner publishes another
version.

The server freezes one closed UTF-8 JSON object without BOM, with each name written once, the
[SceneFrozen](../../schemas/http/api-v1/examples/scene-frozen.json). It stores its bytes, length and
SHA-256 together. A text over 8,388,608 bytes, without the bytes of the files, is refused with 413.
The client names the limit, and draft and live head stay unchanged.

The text keeps the limits of the [scene document](scene-document-v1.md) and the
[bindings](scene-bindings-conditions-timeline-v1.md) and uses the types of `schemas/scene/v1/`. It
includes only the exact transitive dependencies, once per typed identity. It has no private
evidence, no paths, no package and no encoding of a stored draft.

| Member | Value |
| --- | --- |
| `version` | `subathon.overlay-scene.v1` |
| `publication` | Publication of `revision.schema.json` |
| `content` | SceneContent of `document.schema.json` for the same scene and target revision, with `browser` among its outputs |
| `bindings` | The root of `bindings.schema.json`. An announcement needs `subathon.scene-announcement-binding.v2` with `contentKind` `milestone` and the feature `scene.announcement-binding-r2` |
| `assets` | `version` `subathon.scene-assets-packages.v1` and `revisions`, up to 32,768 files in frozen order |

Each file has only `kind`, `resourceId`, `revisionId`, `byteLength`, `sha256` and `declared` of its
AssetRevision in `assets.schema.json`. Length and SHA-256 cover the complete original bytes. Equal
hashes never merge identities or access.

The part route takes `X-Subathon-Part: <revision>/<item>/<part>`. Outer HTTP whitespace is trimmed.
`<revision>` is the exact digest. `<item>` is the literal `scene` or the index of a file in
`revisions`, 0 to 32767. `<part>` is 0 to 2⁴⁸ − 1, the last possible part of an unsigned 64-bit
length. Indices count from 0 and are ASCII decimals without padding. There is no other separator or
space.

For an item of length L, part n needs 65,536 × n < L. The answer is exactly the bytes
[65,536 × n, min(L, 65,536 × (n + 1))) as `application/octet-stream` with the exact Content-Length.
There is no extra empty last part. Only this success is not JSON. `Accept` may be absent or `*/*` on
this route, anything else gives 406.

The page fetches the text first, then its files in order, one part request at a time alongside the
poll. It checks bounds before growth, the length of each part, and the exact length and SHA-256 of
each assembled item before it parses or decodes it. It checks indices and sizes before it allocates
and never joins bytes from different loads. It checks exact versions, supported features, required
shapes, identities, the needed projections,
[asset limits](scene-assets-packages-v1.md#6-product-budgets-and-authorized-changes), profiles and
successful decode. The full validation stays with the publisher. Text is shown as text. The page
never follows external references and never shows a partial scene.

## 5. Display and recovery

- **Poll.** The page starts blank and silent. It polls at once and every 1,000 ms, also while it
  loads or is unavailable, and aborts an outstanding poll before the next. It ignores superseded
  results, also late decode and sound callbacks. The delay never grows.
- **Page change.** On a different valid `page` it stops and reloads the same URL once with its
  fragment intact. It sets a nonsecret session flag first and clears it only after a matching
  successful load. It stores no link. A missing identifier, an unsafe guard or a repeated mismatch
  leaves the page unavailable until a manual refresh.
- **Load.** One load runs for an unchanged revision. A change cancels the pending load and starts the
  newest. Pending work is bound to this page, credential, revision and load attempt. The old picture
  stays with the latest usable observations until all new items pass. Then the entire scene is
  swapped on one frame with the latest good matching state, and old resources are released.
- **30 seconds.** If the timer or progress that the old scene needs is now null, or 30 seconds pass
  from the first change without a complete replacement, the page hides and is silent until the new
  scene is ready. It goes on loading. A newer change cannot extend the deadline of the old picture. A
  normal gap removes the presentation without hiding the rest of the scene.
- **A 503 to a part ends only that request.** The visible scene stays. The next good state decides.
  With the same revision the page asks for the same part again. With another one it discards the load
  and starts the new one. The 30 seconds from the first change stay the limit.
- **Lost part.** The page ends a part request that has no complete answer after 5,000 ms. An answer
  that breaks off before its Content-Length counts as lost, not as a wrong reply. After a lost part
  the page goes on as after a 503 to a part, and it ignores a late answer.
- **Refusal.** A 403 to a part, every refusal of the state read, any other wrong reply, unsupported
  data and a failed check or decode hide and silence at once. Failed work is discarded. The page
  rejoins from a fresh state, without a backlog.
- **No connection.** After a transport loss the last good picture stays for at most 3 seconds from
  the last good state. Parts cannot renew it. After that the page shows nothing new, also no completed
  scene, before a fresh good state.
- **Timer.** The page uses the monotonic anchor of the timer page at the first receipt of each
  distinct timer observation. It counts down only the running slot, while active and not paused, and
  stops at zero. Transitions belong to the server.
- **Presentation.** From receipt the age advances by local monotonic elapsed time. For the same id
  the page uses the greater of projected and reported age and never moves back. At the duration, on
  null or on a different id it removes the overrides and stops the sound at once, at the duration
  also between polls. On null it keeps the id, whose age goes on, because the scene may just not use
  it. If a later scene shows the same id again, it continues at the greater of both ages. An occurrence
  has ended for the page only when its duration has passed there or when a different id was reported.
  An ended id never comes back.
- **Join.** A page that joins or reconnects continues at the current age. It seeks the matching
  authored motion there and never replays a missed start. Loading or publishing alone starts nothing.
  A milestone [sound](scene-media-playback-v1.md) needs a saved draft that assigns it before
  publication, and this version has no such assignment.

A change or a sound may start about one second late. Network or loading may add delay, and a short
window can pass between two polls. The live connection of #159 and #282 stays in the release scope.

## 6. Refusals

Refusals use the shared closed JSON body (at most 1,024 bytes), also on the part route. The transport
and representation errors of the fixed pages come first.

| Condition of an overlay read | Reply |
| --- | --- |
| A missing, repeated, misplaced or malformed `X-Subathon-Part` | 400 `invalid_primitive` |
| Denied guard or grant: a missing, replaced, revoked or wrong-projection token, before a stale selection is disclosed | 403 `not_authorized` without challenge or detail |
| Unknown authority, changed policy, unavailable store, no live publication for a valid grant, a failed needed observation | 503 `unavailable` |
| Part only: a revision that is not live, an absent file or part | 503 `unavailable` |

All requested data is withheld. The listener limits of overlay reads §1 still apply (#1339, #1455).

## 7. Examples

The state example belongs to the frozen example: its `revision` is the SHA-256 of those exact 826
bytes. The scene uses no projection, so the last three members are null.

| ID | Given | Expected by hand |
| --- | --- | --- |
| OS01 | Scene text of 70,000 bytes, running timer 60,000 ms, previous target 1,000 points, score 1,500 and next target 2,000 | Parts 0 and 1 have 65,536 and 70,000 − 65,536 = 4,464 bytes. After 250 ms show 60,000 − 250 = 59,750 ms and (1,500 − 1,000) / (2,000 − 1,000) = 50% |
| OS02 | Late join. A starts at 0, B at 10,000 + 1,000 = 11,000 ms. Join at 11,500 with B current | B is 500 ms old. After 250 ms a linear move from 0 to 100 over 1,000 ms is at 100 × (500 + 250) / 1,000 = 75. No replay of A |
| OS03 | Revision A visible. B needs 131,073 bytes. After two parts C replaces B with 65,536 bytes | B still lacks 131,073 − 2 × 65,536 = 1 byte. Ignore its late last part. C takes one part. If all checks pass at 4 s < 30 s and A still has its values, swap A directly to C |
| OS04 | End. Receive age 9,950 of 10,000 ms at local 2,000. No next answer | Stop at 2,000 + (10,000 − 9,950) = 2,050 ms. Even a later report of 9,990 for that id cannot restart it |
| OS05 | Replacement. File length 80,000, part 1 admitted under generation 7. The replacement commits before handoff | The generation becomes 7 + 1 = 8. The last check returns 403 and withholds all 80,000 − 65,536 = 14,464 requested bytes. Hide and silence at once |
| OS06 | A visible, B of OS03 loading since 0 ms with parts 0 and 1 received. C, 65,536 bytes, is published before the request for part 2 at 900 ms | Part 2 gets 503 and A stays. The state at 1,000 ms shows C. The page discards the 131,072 bytes of B, loads the one part of C and replaces A directly, at the latest at 0 + 30,000 ms |
| OS07 | Scene `99…99` (16 bytes) was never saved. GET with it, then issue and revoke, each with `expected_revision` "0" | GET 200 with the one entry `none`, "0", null. Issue 409 `{"code":"conflict","correlation_id":null}`. Revoke 200 with `generation` "0" and `unchanged`. No link or audit row is written, so a second GET gives the same body |
| OS08 | Lost part. A visible. The state shows B of OS03 first at 0 ms, then unchanged every 1,000 ms. Part 0 arrives. The request for part 1 at 400 ms gets no answer | End it at 400 + 5,000 = 5,400 ms. A stays. After the state at 6,000 ms ask for part 1 again and ignore a late first answer. If B is not complete at 0 + 30,000 ms, hide A and go on loading. Show B when it is complete |
| OS09 | A, B and C are shown one after another. P lasts 10,000 ms. The state at 1,000 ms reports P for A at age 1,000. At 2,000 ms B, which uses no presentation, reports null. At 3,000 ms C reports P at 2,990 and is complete at 3,200 ms | At 2,000 ms remove the overrides and stop the sound. At 3,000 ms P has max(1,000 + 2,000, 2,990) = 3,000. C shows it at 3,000 + 200 = 3,200. If C is complete only after 1,000 + (10,000 − 1,000) = 10,000 ms, P has ended and does not come back |
