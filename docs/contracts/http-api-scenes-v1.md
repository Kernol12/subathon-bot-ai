# HTTP API — scenes v1, revision 1

[#1849](https://github.com/Kernol12/subathon-bot-ai/issues/1849): the scene drafts, files and live
publications of [#983](https://github.com/Kernol12/subathon-bot-ai/issues/983) and
[#1185](https://github.com/Kernol12/subathon-bot-ai/issues/1185) with the PNG checks of
[#441](https://github.com/Kernol12/subathon-bot-ai/issues/441). Specification v0.45 §11, decisions
1395.8, 1395.10, 1395.11 and 1395.13. Identity `subathon.http-api.scenes.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). The matching
[overlay reads](http-api-overlay-scenes-v1.md) define the published scene.

## 1. Routes and access

Import [HTTP API v1](http-api-v1.md) §§1–6, [reference HTTP](reference-http-v1.md) §§1 and 4 and the
[account transport](session-transport-v1.md). `api.scenes.v1` is advertised only with the verified
edge, when enabled and when scenes with PNG work. A later file profile gets its own capability.

Use DesktopAccountSession or BrowserAccountSession. Only the current enrolled owner acts, without
fresh authentication, until user management supplies finer permissions. The pinned policy, the
installation, the current session and the owner are checked before protected access in each writer
unit, also for a retry, and again at the final commit. An upload is bound to its installation,
account and scene. Neither an upload id nor a link authorizes a request. No body holds a credential,
and no log line holds a body, a selector or an id.

The paths below follow `/api/v1/scenes`. There is no query, range or conditional. A GET has no body or
Content-Type. A POST takes one closed UTF-8 JSON object without BOM as `application/json`, with every
member once. Every POST except `/part` also needs `operation_id`.

| Method and path | Fields of the GET, or the body of the POST without `operation_id` | Complete 200 body |
| --- | --- | --- |
| GET `/heads` | One `X-Subathon-Scene`, optionally one `X-Subathon-Draft` | `{live,draft}`: the live entry and the draft record, each null on proved absence. `draft` is also null when none was asked for |
| GET `/publications` | One `X-Subathon-Scene`, optionally one `X-Subathon-Before` with a publication id | `{live,entries,next}`: the live entry or proved null, up to 16 entries of this scene's publications, newest first and strictly before that id in commit order, and the last returned id if there are more, else null |
| POST `/begin` | `{scene_ref,scene_bytes,scene_sha256,file_count,file_bytes}` | `{upload,item,part}`: the handle and the next position, at first `"scene","0"` |
| POST `/part` | One `X-Subathon-Part: <upload>/<item>/<part>`, body `{"data":"…"}` | `{item,part}`: the position after this part, both null at completion |
| POST `/cancel` | `{upload}` | `{}`, also when it is already gone. Ends only the named unfinished upload of this account |
| POST `/save` | `{scene_ref,draft_ref,upload,expected_revision,base,confirm_usage}` | The draft record |
| POST `/publish` | `{scene_ref,draft_ref,revision_ref,expected_revision}` | A fresh live entry that selects exactly this saved draft head |
| POST `/restore` | `{scene_ref,publication_ref,revision_ref,expected_revision}` | A fresh live entry that selects exactly this historical pair |

- References are lowercase hex, two digits per byte, 1 to 256 bytes. A new one has 16 random bytes:
  the scene, draft, revision and operation ids from the client, the publication and upload ids from
  the server. A stored id is never shortened. A SHA-256 has 64 hex digits. New counts, lengths and
  indices are unsigned decimal strings without leading zeros except "0". Imported types keep their
  own rules.
- A live entry is `{publication_ref,revision_ref}` within the scene. The draft record is
  `{draft_ref,revision_ref,base,usage_confirmed}`. `revision_ref` names immutable scene content, not
  a publication and not the digest of the browser. `base` is the publication id observed when the
  draft was made, or null for proved absence. `usage_confirmed` is true when every file of this
  revision has a statement (§3), also when it has no file.
- No route here lists all scenes or returns the content of a draft.

## 2. Transfer and lifetime

`begin` declares the exact length of the scene text (1 to 8,388,608 bytes) and its digest, 0 to 256
new files and their exact combined length. Scene and files together have at most 268,435,456 bytes
and are reserved. No files need "0" file bytes, and each file has at least one byte. A canonical
number over one of these limits gives 413, another wrong form 400. At least 1,073,741,824 bytes must
stay free afterwards, counting outstanding reservations, storage overhead and pending cleanup.

- **One unfinished upload per account.** An accepted new `begin` replaces it, also for another scene.
  An identical `begin` returns the handle of the active upload and its present next position. A lost
  connection keeps that position.
- **The server remembers only the last accepted `begin` of each account.** Once that upload is
  retired, the same id gives 409, and the client starts again with a fresh id and handle at zero. An
  older id is a new `begin`.
- **Retirement.** An upload ends on replacement, cancel, successful save or server start. Each
  authorized `begin` also retires uploads that got no new part for at least 15 minutes since they
  were made or since the last new one. A repeated part never extends this time, and there is no
  separate timer. A fully transferred upload stays active until then, with both next fields null also
  on a repeated `begin`. Committed rows stay and a handle is never used again. Unreferenced rows are
  removed in small steps. After a restart the client resolves a lost save before it starts over.

Selectors lose outer HTTP whitespace. A repeated, misplaced or malformed one is refused. The three
fields of a part stand between literal slashes without spaces. `<item>` is the literal `scene`, then
the index of a file from 0 to 255 in declaration order. For each item of length L the parts start at
0 and advance by one. Part n needs 65,536 × n < L and has exactly min(65,536, L − 65,536 × n) bytes.
There is no empty tail. Bounds are checked before multiplication or growth.

The client sends one part at a time as one unescaped, canonical, padded standard Base64 string without
whitespace or nonzero pad bits. A full part has 87,384 characters and a compact body of 87,395 bytes.
That leaves 90,112 − 87,395 = 2,717 bytes for method, target, framing and all fields, also those that
the proxy adds.

Only POST `/part` admits 90,112 bytes in the complete application request, and at most four requests
at the same time. All others keep 4,096 bytes. A whole part must arrive within 5 seconds, which needs
about 145 kbit/s upstream at the limit. No answer means that the outcome is unknown, and the client
sends the identical part again. After three such failures in a row at the same part it stops and
reports "The connection is too slow or broken."

While the upload is active, (upload, item, part) identifies the write. Position and length are checked
before a part is appended. A repeat is compared with the stored bytes, also after further progress.
Equal bytes give the original answer and append nothing. Different bytes at that position, or a gap,
give 409. The client resumes from `begin` only after it has matched the handle.

SQLite holds the scene text and the original files in immutable part rows. A save commits references
and copies no payload again. A database backup includes the pictures. The overlay reads the same file
rows and the separate frozen scene text. There are no paths, archives or external fetches.

## 3. Checks and effects

The scene item is one closed UTF-8 JSON object without BOM, the
[SceneUpload](../../schemas/http/api-v1/examples/scene-upload.json) `{version,content,bindings,files}`
with version `subathon.scene-upload.v1`. `content` is the SceneContent of `document.schema.json` and
`bindings` the root of `bindings.schema.json` ([scene schemas](http-api-v1.md#8-endpoint-family-map)).
`files` lists only new dependencies, once each, as `{asset,notices}`: an AssetRevision of
`assets.schema.json` and an ordered list of notice Texts, empty if there are none. A notice has at most
1,048,576 UTF-8 bytes, metadata and notices together at most 16,777,216, within the input limit.

A new file has uploaded provenance, `{"kind":"unknown"}` for each right and no inspection or
compatibility evidence from the client. Stored dependencies are only typed references. The file profile
of this version is `VisualAsset` with `subathon.asset.png.v1`. It assigns no sound.

**Before the last part of an item is acknowledged,** its entire length and SHA-256 are checked, and
for a file every `png.v1` check is complete. Earlier rows are read in bounded units (33,554,432 bytes
per direction and writer unit, including charges). A malformed last part is not stored. The same bytes
again, while the upload is active, give the same 400. The client cancels.

- **Scene.** The text is checked against `begin`, then decoded under
  [scene document](scene-document-v1.md) §8 and the limits of bindings and assets, with sizes checked
  before allocation. Duplicate keys, malformed content, another scene, a duplicate or unused new
  identity, wrong counts, lengths that are not positive, and inconsistent totals or declarations are
  refused. Only then are file parts accepted.
- **File.** Its bytes are checked against its descriptor under
  [assets](scene-assets-packages-v1.md) §§1–2: one static image, exact signature, complete framing,
  order and CRC of the critical chunks, valid palette, samples, indices, filters and complete inflate
  and decode. Dimensions, the pair of color type and depth, interlace, transparency with channel and
  tRNS rules, orientation, and sRGB or untagged sRGB are checked. acTL, fcTL and fdAT, unsupported
  gAMA, cHRM, iCCP, cICP or other color extensions, hidden tracks, encryption, external data and
  executable metadata are refused.
- The present trusted limits of assets §6 apply at admission and at publication: at first 33,554,432
  bytes per image, 8,192 pixels per edge and 32,000,000 pixels in total. Inspection bounds are
  separate. An incomplete inspection never passes. Declaration, inspection and compatibility with a
  renderer stay distinct. A matching digest alone establishes neither identity nor access.

**Save** needs every item of an upload for the named scene complete. For a new draft
`expected_revision` is null and `base` must match the live selection, also proved absence. For an edit
the client expects the present draft revision and keeps the original base. The checks of
[SQLite drafts](sqlite-scene-drafts-v1.md) §5 for replay, existence, stale head and revision reuse run
in that order. A replay keeps the exact draft, content, parent, fixed base and dependency identities,
also after later edits. One commit stores the fresh immutable revision, bindings, file references,
evidence, draft head and result. A save never publishes. Precise unresolved references or unsupported
requirements may stay as editing issues only.

**The statement.** `confirm_usage` true records "I may show these files in my stream" for every file of
the saved revision that has no statement yet. False adds none. The record holds the account, the UTC
time and the SHA-256 of each file and supplies the `usage` evidence. It is added to the typed file
identity. It changes no immutable metadata and is never inferred from an equal hash. Neither the upload
nor the ownership is evidence. `redistribution` stays `unknown`, so these files never go into a shared
theme. An owner who first said no saves once more, with a fresh operation, revision and an upload of the
scene text alone that refers to the stored files.

**Publish and restore.** The client first shows unsupported requirements and asks for an explicit
target. `expected_revision` is the observed live publication id or proved null. The live selection and
the named target are checked again at commit, and a conflict needs an explicit new choice. Each publish
and restore applies §4 of the [overlay reads](http-api-overlay-scenes-v1.md): complete typed
dependencies, actual features and support on every intended output, and for each file the actual bytes,
profile, present usage evidence, conditions and notices, with expiry and revocation. A file without a
statement, or with one that is known to be expired or revoked, gives 409. If it is not known whether
the statement still holds, the answer is 503. Private evidence stays out of delivery.

The frozen text has at most 8,388,608 bytes without the bytes of the files and at most 32,768 file
entries. The writer checks changeable facts and pinned dependencies again. Bytes, length, SHA-256,
needed projections, the fresh publication, history, live head, audit and result are committed together.
History is never rewritten. No draft moves, no clock is reset and no action is replayed.

## 4. Repeats and refusals

A repeated GET observes the present state. Operation ids are scoped by installation, account and route.
An authorized repeat is recognized before a missing upload or a head is checked. Intent and result of an
accepted save, publish or restore stay with the immutable entry: the same fields return the original
result, also after a restart, and another intent under a retained id gives 409. A replayed save returns
`usage_confirmed` as it was then, `heads` shows the present value. A repeated cancel never affects a
replacement.

Success is reported only on a confirmed commit or a known replay. After a 503 or a lost reply the client
keeps the same id and fields, or for a part the same selector and bytes. A changed correlation is
allowed. The server never retries, and the client retries by itself only after a lost reply to a part.
HTTP API §5 and SQLite drafts §6 apply, also the closed connection after a possible partial write and the
recovery after uncertainty. Silence or a 503 never proves a rollback.

Failures use the closed body of HTTP API §4 (at most 1,024 bytes), successes have at most 65,536.
Reference phases 1–3 come first, then the bounded scan and the closed outer shape, before credentials.
Then come the access of §1, before protected facts, and the checks above. The shared challenge,
correlation, listener limits (#1339, #1455) and failure priority stay. There are no new codes.

| Condition | Status and code |
| --- | --- |
| Head or transport bound, or the whole request over its limit after the body check | 431 `resource_limit` |
| Body, scan, item, upload or configured budget exceeded, including the frozen text | 413 `resource_limit` |
| Unknown route, wrong method, unacceptable response type, wrong request media or encoding | 404, 405, 406, 415 `invalid_primitive` |
| Invalid UTF-8, BOM or lone surrogate | 400 `invalid_encoding` |
| JSON syntax or a duplicate name | 400 `invalid_json` |
| Invalid shape, selector, Base64, length of a new part, digest, malformed item, or an `X-Subathon-Before` that this scene does not have | 400 `invalid_primitive` |
| Missing or invalid session | 401 `not_authorized` |
| Guard refusal, or not the owner | 403 `not_authorized` |
| Changed intent under a retained id, changed repeat bytes, a gap, the last `begin` after its upload is retired, a gone (except for cancel) or incomplete upload, a missing target, a reused identity, a stale selection, or a publish or restore without a needed statement or with one that is known to be expired or revoked | 409 `conflict` |
| A required capability or output profile that is known to be unsupported | 422 `unsupported_capability` |
| Unknown facts or inspection, a statement that may no longer hold, damaged store, changed policy, too little disk space, full queue, a fifth part at the same time, or an unavailable result | 503 `unavailable` |
| The outcome of the commit is unknown | 503 `outcome_unknown` |

A 413 has no detail. The client shows both size limits, 8,388,608 bytes for the scene text as sent and
as published, and 268,435,456 bytes for one upload. It never guesses from the code which one failed.
A refused change leaves both heads as they are.

## 5. Examples

The linked files are the exact compact bodies without a final newline. Every request below is a POST
under §1 without a correlation. H is the SHA-256 of the scene text of SC01.

| ID | Request | Result |
| --- | --- | --- |
| SC01 | No files and no live publication. [The scene text](../../schemas/http/api-v1/examples/scene-upload.json) has 533 bytes, H = `1eb3ee04b7b993e61bd7f4f4190c81f31e03fa7e587969865a6e001c51cd507d`, Base64 of 4 × ⌈533 / 3⌉ = 712 characters. `/begin` with [this body](../../schemas/http/api-v1/examples/scene-begin.json) | 200 [upload `33…33`](../../schemas/http/api-v1/examples/scene-begun.json), `"scene","0"` |
| | `/part`, `X-Subathon-Part: 33333333333333333333333333333333/scene/0`, [723 bytes](../../schemas/http/api-v1/examples/scene-part-scene.json) | 200 [complete](../../schemas/http/api-v1/examples/scene-part-complete.json) `{"item":null,"part":null}` |
| | `/save` with [`confirm_usage` false](../../schemas/http/api-v1/examples/scene-save.json) | 200 [draft](../../schemas/http/api-v1/examples/scene-draft.json) with `"base":null,"usage_confirmed":true`, because it has no file |
| | `/publish` with [this body](../../schemas/http/api-v1/examples/scene-publish.json) | 200 [live entry](../../schemas/http/api-v1/examples/scene-live.json) `55…55` |
| SC02 | A PNG of 65,538 bytes: standard signature, IHDR 1×1 grayscale depth 8 with compression, filter and interlace 0, tEXt with `Note`, NUL and 65,454 ASCII x bytes, IDAT `789c6360000000020001`, IEND, each chunk with its length and CRC. SHA-256 `25f5f4d711d1d3c64e2eed9d98a1e6112d0136be072a082d8c6b11ed4aabba3e`. `/part` `66666666666666666666666666666666/0/0` with [its first 65,536 bytes](../../schemas/http/api-v1/examples/scene-part-png-0.json) | 200 [next](../../schemas/http/api-v1/examples/scene-part-next.json) `{"item":"0","part":"1"}` |
| | `/part` `66666666666666666666666666666666/0/1` with [the last](../../schemas/http/api-v1/examples/scene-part-png-1.json) 65,538 − 65,536 = 2 bytes `60 82`, `{"data":"YII="}` | 200 `{"item":null,"part":null}` |
| SC03 | The same selector and `{"data":"YII="}` again | 200 `{"item":null,"part":null}` |
| | The same selector with [`{"data":"YIM="}`](../../schemas/http/api-v1/examples/scene-part-changed.json), the bytes `60 83` | 409 [`{"code":"conflict","correlation_id":null}`](../../schemas/http/api-v1/examples/scene-conflict.json). The last byte stays `82` |
| SC04 | Before SC02 is saved, `/begin` with [a fresh id](../../schemas/http/api-v1/examples/scene-begin-replace.json) and the text of SC01 | 200 [upload `77…77`](../../schemas/http/api-v1/examples/scene-begun-replace.json), `"scene","0"` |
| | The last part of SC02 again | 409 `{"code":"conflict","correlation_id":null}` |
| SC05 | A separate upload `88…88` declares the PNG of SC02 with the last byte `83` and its SHA-256 `acf04a612f4509fe010d756a0e0c7fe6951f29b789936c1910f689a33dc310d8`. The first part is accepted. `/part` `88888888888888888888888888888888/0/1` with `{"data":"YIM="}`, twice | 400 [`{"code":"invalid_primitive","correlation_id":null}`](../../schemas/http/api-v1/examples/scene-invalid.json) both times, because the CRC of IEND is wrong. No last row, draft or evidence |
| | `/cancel` with [this body](../../schemas/http/api-v1/examples/scene-cancel.json) | 200 [`{}`](../../schemas/http/api-v1/examples/scene-cancelled.json) |

The package also has the [heads](../../schemas/http/api-v1/examples/scene-heads.json) and the
[publications](../../schemas/http/api-v1/examples/scene-publications.json) after SC01 and
[a restore](../../schemas/http/api-v1/examples/scene-restore.json) of its publication.
