# HTTP API — backups v1, revision 3

[#1874](https://github.com/Kernol12/subathon-bot-ai/issues/1874), for §4 in revision 2
[#1959](https://github.com/Kernol12/subathon-bot-ai/issues/1959) and for §5 in revision 3
[#1960](https://github.com/Kernol12/subathon-bot-ai/issues/1960), specification v0.45 §§2, 10 and
16, decisions 1874.1, 1874.2, 1959.1 and 1960.1. Identity `subathon.http-api.backups.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json).

## 1. Route and access

GET `/api/v1/backups/status` imports [HTTP API v1](http-api-v1.md) §§1–6 and
[setup status](http-api-setup-status-v1.md) §1: representation, security schemes, listener
limitations, and only the current enrolled owner, without fresh authentication or a permission key.
No body, Content-Type, query, conditional header or Range. A request has at most 4,096 bytes, a 200
at most 65,536 and a CommonFailure at most 1,024. `api.backup-status.v1` was last in
the registry of #1874, and that order stays the prefix of every later one. Advertise it only with the
verified edge. No older client needs it.

Every request is one forwarded writer unit that checks the policy pin, the session and the combined
graph owner again, and reads the public key only for that owner. It writes nothing. On Qt the known
commit, the pin, access and the capability come before the status in memory. The state of the timer
and of the providers does not matter. The read never waits for a backup, starts one, opens an archive
or a record, or changes a folder.

## 2. BackupStatus

The 200 [BackupStatus](../../schemas/http/api-v1/examples/backup-status.json) and its two objects are
closed and every member is required. A time is a UTC second that exists, as `YYYYMMDDThhmmssZ`.

| Member | Value |
| --- | --- |
| `last_complete` | The capture time of the newest recorded complete automatic backup, or `none` |
| `last_failure` | `utc` and `reason` (`failed`, `incomplete` or `pending`) of the newest recorded failure, or `none` |
| `next_due` | When the next automatic backup is due |
| `observed_at` | The end of the check that gave these three. It dates the check, not a backup |
| `public_key` | `present`, `missing`, `unreadable` or `invalid`: the saved public recovery key at this request |
| `running` | Whether a check runs now. It makes a backup only when one is due |
| `last_check` | `utc` and `result` of the newest ended check, or `unknown` before the first end |

The server checks five minutes after it is ready and then every hour. The first three members come
from the records as the command [make-backup](../../server/src/program/backup_make.hpp) reads them.
They say nothing about whether a file is still there or can be opened, and a damaged record is not
counted. A check with readable facts replaces these three and `observed_at` together, also when it
failed. Any other check leaves all four. After a start or restart they are `unknown` together until
a check brings readable facts.

| `result` | The newest check |
| --- | --- |
| `ok` | Ended with exit code 0 and readable facts: a backup was made or none was due |
| `incomplete` | Exit code 2: an incomplete copy was saved |
| `failed` | Every other normal end, also exit code 0 without readable facts, or ended by the stopping server |
| `start_failed`, `crashed` | Did not start, or crashed |
| `timed_out` | Ended by the server because it still ran after one hour |

A result shows also when no record was made. A good check replaces a bad one, and `last_failure`
keeps the recorded failure. `present` means that the file passes its checks. It says neither whose
key it is nor that the secret half exists or that a backup can be sealed. Replies and request logs
hold no key text, fingerprint, path, file name, request id, account, session, system error or output
of the command.

## 3. Failures and examples

| ID | Condition | Result |
| --- | --- | --- |
| W01 | Offer with and without the capability, with the edge; then without the edge | Selected with it last in the order of #1874; then `[]`, and 422 `unsupported_capability` with the upgrade header when required |
| W02 | Before the first check with each key state, then the package example | 200 with `unknown` facts and `last_check`, then exactly the example |
| W02 | No schedule or no key reader, unreadable authority, stale pin, output unavailable | 503 `unavailable` |
| W03 | Session missing, expired or revoked | 401 `not_authorized` with the Bearer challenge |
| W03 | Another account or a refused Origin | 403 `not_authorized` |
| W04 | The writer refuses the unit; its commit outcome is unknown | 503 at once; closed at once without a reply |

## 4. Backup settings

[BackupSettings](../../schemas/http/api-v1/examples/backup-settings.json),
[BackupSettingsSave](../../schemas/http/api-v1/examples/backup-settings-save.json) and
[BackupSettingsSaved](../../schemas/http/api-v1/examples/backup-settings-saved.json) are the three bodies.

Append `api.backup-settings.v1` after `api.backup-status.v1` and advertise it only with the verified
edge. Import §§1–6 of [HTTP API v1](http-api-v1.md), the protected POST envelope and
[setup time](http-api-setup-time-v1.md) §1, including the listener limits. GET has the restrictions of
§1 here. Each settings request uses one writer transaction. Check the current policy pin, session and
enrolled owner again in it, including on retries. No fresh sign-in or permission key is required. Both
routes work before and after Start, also while paused, independently of the public key and of a
running check.

GET `/api/v1/backups/settings` writes nothing and returns 200 with `interval_hours` from 1 to 8760,
`keep` from 1 to 365 and `revision` from 0 to 9223372036854775807. The defaults are 24, 14 and 0. All
numbers are canonical unsigned decimal strings. Every object is closed and every member is required.

POST `/api/v1/backups/settings/save` takes `interval_hours`, `keep`, `expected_revision` in the
revision range and `operation_id` as in setup time §3: 1 to 256 bytes as lowercase hex, checked, but
neither stored nor recognised again. The revision alone refuses an outdated retry.

Apply setup time §4 in order with these changes. Check the four fields and ranges before access. A
wrong shape gives 400 `invalid_primitive` and a string above the scan limit gives 413
`resource_limit`. Missing, expired or revoked sessions give 401 `not_authorized` with the Bearer
challenge. A refused Origin, marker or other account gives 403 `not_authorized`. Unavailable
authority, a changed pin, damage or disagreement with the settings in force gives 503 `unavailable`.

Only a stale revision gives 409 `conflict` without detail, also for an exact repeat of a stored save.
At the current maximum revision or without a valid save time the save gives 503 `unavailable`. A
refused unit or known write failure gives 503 `unavailable`. No refusal before commit changes
anything. An unknown outcome closes without a reply and publishes nothing. A lost reply or 503 never
proves rollback. Read first and never retry automatically.

Each accepted save appends one revision even for identical values. The pair takes effect together on
known commit, before later work or reply, without a restart. Only then can 200 return just the
positive `revision`. Neither settings request reads a backup key, starts a check, changes a folder or
removes a file. No reply or request log contains a key, path, command output, request body, operation
ID or account or session reference.

GET `/api/v1/backups/status` is unchanged. A save leaves the last observation intact. Its `next_due`
belongs to the check dated by `observed_at` and may reflect earlier settings. A running check finishes
with both values it started with, including its deletion limit. The next scheduled check uses the
latest committed pair. The five-minute first wake, hourly checks, timeout and shutdown rules stay the
same.

## 5. Back up now

[BackupNow](../../schemas/http/api-v1/examples/backup-now.json) and
[BackupNowResult](../../schemas/http/api-v1/examples/backup-now-result.json) are the two bodies.

Append `api.backup-now.v1` after `api.backup-settings.v1` and advertise it only with the verified
edge. Import §§1–6 of [HTTP API v1](http-api-v1.md), the protected POST envelope and
[setup time](http-api-setup-time-v1.md) §1. The body, access and pin rules and their order are those
of the save in §4, without its revision: 400 `invalid_encoding`, `invalid_json` or
`invalid_primitive`, 413 `resource_limit`, 401, 403, 503. No fresh sign-in or permission key. Both
forms work before and after Start, also while paused. Session, owner and pin are checked again for
every request, also for a repeat.

POST `/api/v1/backups/now` takes a closed object with exactly one string of 32 lowercase hex digits.
`operation_id` asks for one manual backup. `check_id` only reads the state of that ID and never
starts anything. The client makes a new random ID for each new wish and keeps it until it knows the
result. Nothing else can be chosen: no folder, kind, key or number.

The 200 body is `{"state":…}` with one of these values: `running`; `complete`; `incomplete` (a copy
was saved, but the server file or a credential could not be read); `failed` (the command did not
confirm a copy; a file may exist, and the log of the server names the reason); `unknown` (only for
`check_id`: this ID is not the last one of this run of the server).

A start gives the state of the last ID if it names that ID. Otherwise 409 `conflict` while a check or
another manual backup runs, and else it starts the child and gives its state. Without a schedule, or
once it stops, both forms give 503 `unavailable`. The start happens only after the known commit of
its unit; an unknown outcome closes without a reply and starts nothing. A lost connection does not
end a backup.

The state lives in memory, for the last ID only. After a restart it is `unknown`. Sending the same
`operation_id` again is then safe: `make-backup` gives the recorded result, or makes the backup if
none was recorded. A request that was recorded without a result becomes `failed`. The server never
repeats a request by itself, and after no answer the client reads the state first. After a restore
use new IDs.

A manual copy stays until the owner deletes it. It does not count for the next automatic backup and
removes nothing. A manual backup has one hour. The next automatic check follows five minutes after
its end and then every hour. The members of the status read do not change through a manual backup,
also not `running`. No reply or request log holds a key, path, file name, output, ID, account or
session. The log of the server shows the lines of the command as for the automatic backup.
