# HTTP API — setup rules v1, revision 1

[#1729](https://github.com/Kernol12/subathon-bot-ai/issues/1729), specification v0.45 §§6
and 16, decisions board.315, board.320, board.339 and board.340. Identity
`subathon.http-api.setup-rules.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). This revision has only the read.
A dry run that shows what each rule does follows in revision 2
([#1730](https://github.com/Kernol12/subathon-bot-ai/issues/1730)).

## 1. Route and access

| Route | Result |
| --- | --- |
| GET `/api/v1/setup/rules` | The rules in force |

Import [HTTP API v1](http-api-v1.md) §§1–6. Append `api.setup-rules.v1` last in registry
order and advertise it only with the verified edge. Headers and listener limits are those of
[overlay links](http-api-overlay-links-v1.md) §1.

Access is that of [setup time](http-api-setup-time-v1.md) §1: DesktopAccountSession or
BrowserAccountSession, only the current enrolled owner, no permission key and no fresh
authentication. The request is one writer unit. It checks the pinned policy, the current
session and the owner, then the saved sections, and writes nothing. No log line holds a name
or a reference.

The read takes no time sample. It answers before and after the Start, while the clock stands
and while a recovery review is pending.

## 2. Rules

The 200 [SetupRules](../../schemas/http/api-v1/examples/setup-rules.json) is closed and every
member is required.

| Member | Value |
| --- | --- |
| `configuration_ref` | The version of the settings in force, OpaqueBytes. A client only compares it |
| `maximum_chain_depth`, `maximum_generated_events` | "1" to "4294967295" |
| `definitions` | The rules in the order of the server file, also those that are off. An empty list is valid |

These are the rules that the server uses: before the Start those of the next Start, after it
those that the event began with. They come only from the server file. A save of the
[time settings](http-api-setup-time-v1.md) is visible from its commit on, without a restart,
and changes no rule. `configuration_ref` stands for the exact text of the settings in force,
not only for their values. The first save can change it even with unchanged values, because
the server writes them in its own format. Saving the same values again keeps it.

Every rule has the members, the order and the spellings of the
[server file](../../server/include/subathon/server/server_file_configuration.hpp), section
RULES, with these differences. The types are those of [common wire](wire-primitives-v1.md) §1.

| In the file | In the reply |
| --- | --- |
| Every integer: `priority`, the `value` of `count` and `integer`, a node index in `all`, `any` and `not` | Canonical decimal string |
| Every member whose name ends in `_ref` or `_refs` and holds an identifier | OpaqueBytes: the exact bytes as lowercase hex |
| `fixed` and `amount` | DecimalSource: the unchanged spelling of the file |
| Every other string | Text, unchanged. The field names `connection_ref` and the like in a `text` node and the ids of an `actor` node stay Text |

A member that may be null in the file is null here. The nodes of a condition count from 0 and
node 0 is the root, so no index is "0". An empty condition always holds. Every action has a
`delta`, because the server file refuses every other kind. The read returns
`excluded_rule_refs` as the file has them. It does not check that each of them names a rule in
`definitions`, so a client must not rely on finding it. That the nodes form one tree is an
obligation of the server that the schema does not express.

## 3. Failures

| Condition | Reply |
| --- | --- |
| Steps 2 and 3 of [setup time](http-api-setup-time-v1.md) §4, also a damaged or unknown saved section and a newest saved timer other than the one in force | As there |
| The body would be larger than 65,536 bytes ([reference HTTP](reference-http-v1.md)). A valid server file can reach that | 503 `unavailable`, never a shortened list |
| The server cannot take the request, or the outcome of the unit is unknown | As there |

## 4. Examples

| ID | Given | Result |
| --- | --- | --- |
| Y01 | The sample server file | The package example |
| Y02 | Every trigger kind, node kind, field and operator that the file accepts | Each spelling and the order of the file |
| Y03 | Integers at the ends of their range, decimals of different spelling | Every digit and spelling |
| Y04 | A name with a quote, a backslash, a line break and U+0001, a rule that is off, a group and an exclusion | Valid JSON with the same characters |
| Y05 | No rules | `definitions` is an empty list |
| Y06 | A body of exactly 65,536 bytes, and one byte more | 200 whole, 503 |
| Y07 | A save of the time settings, the same save again, then a changed rule in the file before the Start and a restart | The rules of the file each time. `configuration_ref` changes with the first save and with the changed rule; the repeated save keeps it |
| Y08 | The Start, then a pause | The same reply as before |
| Y09 | No session, another account, an old sign-in of the owner, after logout | 401, 403, 200, 401 |
| Y10 | A saved section with an unknown name, a damaged newest timer, a sound timer other than the one in force | 503 each |
| Y11 | Repeated reads before and after the Start | The store stays byte for byte |
| Y12 | Private names in the server file | In the reply, not in the log |
| Y13 | Negotiation with and without the edge, and a pending review | Last or absent, and 200 |
| Y14 | A full queue, then a lost acknowledgement | 503 at once, then no reply |
