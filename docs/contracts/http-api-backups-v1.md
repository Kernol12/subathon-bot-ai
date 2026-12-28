# HTTP API — backup status v1

[#1874](https://github.com/Kernol12/subathon-bot-ai/issues/1874), specification v0.45 §§2, 10 and
16, decisions 1874.1 and 1874.2. Identity `subathon.http-api.backups.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json).

## 1. Route and access

GET `/api/v1/backups/status` imports [HTTP API v1](http-api-v1.md) §§1–6 and
[setup status](http-api-setup-status-v1.md) §1: representation, security schemes, listener
limitations, and only the current enrolled owner, without fresh authentication or a permission key.
No body, Content-Type, query, conditional header or Range. A request has at most 4,096 bytes, a 200
at most 65,536 and a CommonFailure at most 1,024. Append `api.backup-status.v1` last to the
implemented registry and advertise it only with the verified edge. No older client needs it.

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
| W01 | Offer with and without the capability, with the edge; then without the edge | Selected with it last; then `[]`, and 422 `unsupported_capability` with the upgrade header when required |
| W02 | Before the first check with each key state, then the package example | 200 with `unknown` facts and `last_check`, then exactly the example |
| W02 | No schedule or no key reader, unreadable authority, stale pin, output unavailable | 503 `unavailable` |
| W03 | Session missing, expired or revoked | 401 `not_authorized` with the Bearer challenge |
| W03 | Another account or a refused Origin | 403 `not_authorized` |
| W04 | The writer refuses the unit; its commit outcome is unknown | 503 at once; closed at once without a reply |
