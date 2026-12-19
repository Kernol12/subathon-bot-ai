# Release compatibility

Each desktop release with the protocol versions and capabilities it requires, and the
server releases it was checked against ([http-api-v1](contracts/http-api-v1.md) §6
"Supported combinations"). Release numbers are `project(... VERSION)` of the top-level
`CMakeLists.txt`. The MVP lists one pair (#284); the full matrix follows with #1339.

| Desktop release | Server release | Protocol | Capabilities the desktop requires | Checked by |
| --- | --- | --- | --- | --- |
| 0.1.0 | 0.1.0 | api.v1 | none required; uses `api.timer-editorial.v1`, `api.login.v1` and `api.owner-setup.v1` when advertised | api-004 host rows H01 and H04 and the desktop-client rows (simulated); the live check is #537 |
