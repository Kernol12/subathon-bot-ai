# Overlay link grants — revision 1

Issue #484, specification v0.45 §§10, 11 and 13, VIEW-04. One installation
has two independent read grants. A link remains current across restarts
until the operator replaces that projection. There is no expiry, account
authority, viewer management or scene selection in this protocol.

## 1. Local console

Run `subathon-server issue-overlay-link timer --runtime-directory DIR`
or use `progress` in place of `timer`. Wrong arguments (including unsupported
intents) exit nonzero before connecting and write only this stderr line

```text
Expected issue-overlay-link timer|progress --runtime-directory DIR
```

The client never opens the store. It connects to `DIR/overlay.sock`.
As in [setup C1–C4 and C7–C8](identity-enrollment-v1.md#8-console-adapter-and-cli-client-2451-q4),
the directory and socket belong to the server user and exclude others.
Each side requires the peer UID from SO_PEERCRED to equal its effective UID.
Inability to secure the directory or listen refuses startup with
`console.unavailable`. Issuing needs neither an account nor provider keys.
Without a verified deployment origin the server keeps running and refuses
issuance. Never substitute the loopback address.

One connection takes one LF-terminated request of at most 64 bytes.
The only requests are `issue-overlay-link timer` and `issue-overlay-link progress`.
Refuse extra input. Only one invocation can be live. Its sink belongs to
that invocation alone and ends on delivery, disconnect or stop. Use the
setup invocation deadline. Abandoning a sink cannot undo a commit.

The reply is one LF-terminated line. A second invocation gets `busy`.
All other refusals give `unavailable`. Success gives the verified canonical
HTTPS origin followed directly by `/overlay/timer#credential=` or
`/overlay/progress#credential=` and the whole token. Bound the reply for the
longest accepted origin and longer suffix. The client prints one complete
line on stdout and exits zero only after delivering a link. No server,
missing socket or lost reply means unavailable, nonzero. No prompts, logs
or repeated delivery.

## 2. Credential

The complete ASCII token is `ov1.` followed by exactly 64 lowercase hex
digits encoding 32 fresh random bytes. No generation, padding or aliases.
Use libsodium random bytes and unkeyed BLAKE2b with 32-byte output.
Hash the concatenation in this order

1. ASCII `subathon.overlay-grant.v1` with one terminating NUL.
2. The installation byte count as an unsigned big-endian 32-bit integer.
3. Exactly those installation bytes.
4. One byte, 1 for timer or 2 for progress.
5. The 32 raw random bytes.

Use constant-time digest comparison. Keep the token and output in
invocation-owned buffers, wipe on every exit and never include a token,
link or digest in an audit, diagnostic or queued argument. Only the
current row stores a digest. Prepare synchronously on borrowed input.
The bounded presentation carries the projection and derived digest,
never the raw credential.

## 3. Catalog and storage

Append v31 `overlay-grants-v1` under the [successor catalog](sqlite-successor-catalog-v1.md).
Each block below is one exact statement without the final line feed.
Preserve every earlier object, row and history byte. Include the two
implicit primary-key indexes with NULL SQL. Fresh startup creates the
whole prefix or verifies v34 (v31 before #1262, v32 before #1574, v33 before #1616). Production refuses populated earlier heads.
Only the guarded test advance exercises the upgrade here.

```sql
CREATE TABLE subathon_overlay_grants(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 projection INTEGER NOT NULL CHECK(typeof(projection)='integer' AND projection IN (1,2)),
 generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1),
 digest BLOB NOT NULL CHECK(typeof(digest)='blob' AND length(digest)=32),
 PRIMARY KEY(installation_ref,projection),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

```sql
CREATE TABLE subathon_overlay_grant_audit(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 projection INTEGER NOT NULL CHECK(typeof(projection)='integer' AND projection IN (1,2)),
 generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1),
 actor_kind TEXT NOT NULL CHECK(typeof(actor_kind)='text' AND actor_kind='local-console'),
 operation TEXT NOT NULL CHECK(typeof(operation)='text' AND ((generation=1 AND operation='create') OR (generation>1 AND operation='replace'))),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 PRIMARY KEY(installation_ref,projection,generation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref))
```

## 4. Execution and outcomes

On the single writer FIFO, require the exact authenticated v31, v32, v33 or v34 head and
bound installation. Read only the selected current row and latest audit
by key. Both absent means no grant. Otherwise require sound rows with
matching generation. Damage or disagreement is unavailable. Never repair.

Create at generation 1 or update against the current generation, adding
one without overflow. Refuse replacement at 9223372036854775807.
In the same transaction append one audit using the setup clock's UTC
milliseconds. Missing time refuses issuance. Change exactly one grant
and append exactly one event. Leave the other projection untouched.
Replacement revokes the prior token at commit.

Release the link only on matching, normally acknowledged commit to the
same still-connected caller. Known rollback preserves the old state.
Abnormal completion after commit preserves the change without disclosure.
Unknown durability latches the writer path until process restart. Never
retry, replay output or claim rollback on uncertainty or lost delivery.

For each read, check the prepared presentation against current state at
execution in a read-only writer transaction. Permit only a matching
current grant on normal completion. Deny malformed, absent, unknown,
superseded, wrong-installation or wrong-projection credentials. Failure
to establish authority (including crypto, queue, store or completion
failure) is unavailable. Return no refusal detail. Settle exactly once,
including admission refusal. Never cache a permit. After any yield the
consumer must check again before releasing the observation.
