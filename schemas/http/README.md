# HTTP schemas

[Reference v1](reference-v1/manifest.json) defines only public negotiation and a
protected committed timer snapshot. Its [HTTP contract](../../docs/contracts/reference-http-v1.md)
and [review/validation evidence](https://github.com/Kernol12/subathon-bot-ai/blob/evidence-archive-2026-11/docs/evidence/contract-013-handoff.md) distinguish
artifact acceptance from the required runtime/authentication/HTTP/SQLite gates.
Later contracts import this reviewed package unchanged.

[API v1](api-v1/manifest.json) is the release HTTP API (CONTRACT-006). Its
[contract](../../docs/contracts/http-api-v1.md) defines the shared envelope, the
`api.v1` negotiation and the endpoint-family map. Endpoint families add routes in
later revisions. No runtime capability is announced by these files.
