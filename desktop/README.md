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

Login, sessions, the live transport and the application entry point follow in later
tasks; follow GitHub Issues/Projects and the full specification.
