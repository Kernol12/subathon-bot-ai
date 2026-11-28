# SPIKE-002 — Validate independent Twitch authorization

Module: Integrations. Kind: feasibility.

Specification references: AUTH-15, INTEGRATION-01.

## Goal

Check installation credentials, public device flow suitability, token types and optional sign-in without a project service.

## Assignment preparation

Read root and scoped AGENTS.md, the specification references and contracts. Confirm
all dependencies are done before starting. Record branch/contract revision and shared
file ownership. Link test cases to the required behavior and independently derived results.

## Acceptance and handoff

- Refine this task's bounded acceptance criteria before editing dependent production code.
- For a feasibility task, identify protocol/platform questions, reproduce the experiment and record limitations.
- For a contract task, define versioned examples and error cases before downstream implementation.
- For scaffolding/environment, distinguish successful checks from feature correctness.
- Use the applicable template, record exact evidence and leave a durable handoff.

Run relevant checks and record actual results in the PR and canonical proof.

## Documentation feasibility findings

The documented reference route uses an installation-owned confidential Twitch
application. The server keeps the client secret and obtains user grants through
the authorization-code flow for the broadcaster and bot identities. Where an
operation requires an app access token, the installation obtains one separately
through client credentials. Registration and user consent are distinct steps.
This design can operate directly between the installation and Twitch.
[Twitch app registration](https://dev.twitch.tv/docs/authentication/register-app/) ·
[Twitch token flows](https://dev.twitch.tv/docs/authentication/getting-tokens-oauth/)

Twitch documents Device Code Grant for both confidential and public clients.
A registered public client can obtain a user token through that flow without
holding a secret. It cannot obtain an app token through client
credentials. A public refresh token is single-use and expires 30 days after
issuance. Public Device Code Grant is therefore a candidate for user-token
operations only. Registration-free onboarding, refresh recovery after a lost
response, and operation-by-operation compatibility remain open.
[Twitch token flows](https://dev.twitch.tv/docs/authentication/getting-tokens-oauth/#device-code-grant-flow) ·
[Twitch refresh tokens](https://dev.twitch.tv/docs/authentication/refresh-tokens/)

EventSub WebSocket subscriptions use a user token. Webhook subscriptions use
an app token. Chat operations depend on the token type, actor, and scopes for
the specific operation. Optional Twitch sign-in is separate from connector
consent. An OIDC ID token can convey identity. Helix requires an OAuth access token,
and optional sign-in establishes no connector grant.
[EventSub](https://dev.twitch.tv/docs/eventsub/) ·
[Chat authorization](https://dev.twitch.tv/docs/chat/authenticating/) ·
[Twitch OIDC](https://dev.twitch.tv/docs/authentication/getting-tokens-oidc/)

## Proposed offline qualification cases

These fake-adapter cases describe expected behavior for follow-on qualification.
They have not been implemented or run. Twitch documents a polling interval
and pending consent. Denial, device-code expiry, throttling, and whether a lost
refresh response consumed the token have unverified wire behavior. Fakes leave
these provider results unclassified until verified.

| Simulated provider result | Expected installation result |
| --- | --- |
| Device consent pending, then approved | Respect the polling interval and install the grant after validating the client, actor and required scopes |
| Local consent deadline expires | Stop polling, preserve any existing connection and report the timeout |
| Validation returns an unexpected client, actor or scope set | Refuse the requested binding |
| Concurrent refresh requests for one public grant | Serialize ownership of the current single-use token |
| Refresh returns a replacement token | Durably retain the new generation before publishing the refreshed grant |
| Refresh response is lost after possible token consumption | Treat the grant as uncertain and require reconnection if recovery cannot be proved |
| Optional sign-in returns only an ID token | Use it for the sign-in purpose and install no connector grant |

[Twitch token validation](https://dev.twitch.tv/docs/authentication/validate-tokens/)

## Observed public-client feasibility

On 28 November 2026, one owner-authorized run used an installation-owned,
registered public Twitch app and a dedicated test account. The harness requested
no scopes and used no client secret. It waited for confirmed consent before
polling. The installation talked directly to Twitch throughout.

| Operation | Observed result |
| --- | --- |
| Device-code request and token exchange | HTTP 200 for each. |
| Initial token validation | HTTP 200. Client and account matched, no scopes, 15,356 seconds until expiry. |
| Helix Get Users | HTTP 200. The returned account matched the validated identity. |
| Single refresh and replacement validation | HTTP 200 for each. Same client and account, no scopes, 15,121 seconds until expiry. |
| EventSub WebSocket | Welcome received. One no-scope `channel.update` v2 subscription returned HTTP 202 and was enabled. The socket closed. |
| Access-token revocation | HTTP 200 for both access tokens. The owner then disconnected the app and deleted its registration. |

The result establishes feasibility for this registered public client and these
user-token operations. Registration-free onboarding, confidential-client
authorization, broadcaster and bot grants, chat, webhook/app-token operations,
separate OIDC sign-in, and restart or lost-response refresh recovery still
need their own evidence. The proposed offline cases above have yet to be run
as connector tests. Any further live experiment requires a new registration
and separate owner approval.

[Redacted live result](https://github.com/Kernol12/subathon-bot-ai/issues/166#issuecomment-7245804182) ·
[Cleanup confirmation](https://github.com/Kernol12/subathon-bot-ai/issues/166#issuecomment-7245853179)
