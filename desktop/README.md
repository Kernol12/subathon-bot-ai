# Desktop module

Qt Quick/QML Windows/Linux x86-64 management, full scene editor and native capturable output. No shared browser renderer or service credentials. English/German and Light/Dark/System. Wayland/KDE reference; other environments retain documented support policy.

DESKTOP-001A (#1154) provides the first slice, exercised only against an in-process fake
server (the handshake is simulated, not live):

- `include/subathon/desktop/`: the api.v1 negotiate client, the connection, appearance and
  language models (Qt Core only).
- `qml/`: the `Subathon.Desktop` Qt Quick shell module (window, connection status,
  appearance choice), labelled through `qsTrId` from `localization/messages.json`.
- The catalogs are compiled at build time from `localization/generated/qt/*.ts` and
  embedded under `:/i18n`.

DESKTOP-001 (#412) adds a Qt Network client and local sign-in when the server advertises
`api.login.v1`. The address and session stay in memory. Build `subathon_desktop` in the
`sqlite-reference-capture-debug` test tree with `-DSUBATHON_ACCEPTANCE_SUITES=desktop-client`.

DESKTOP-001B (#1187) adds initial-owner setup next to sign-in when the server advertises
`api.owner-setup.v1`. The client never asks whether an owner exists. The setup code and the
password are wiped once the request is sent, and the recovery codes once the owner confirms
them or the connection is lost.
