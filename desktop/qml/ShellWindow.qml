// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Main desktop window: binds the connection, appearance and language models supplied by the
// application. `color` and `textColor` follow AppearanceModel.dark.
Window {
    id: window
    required property var connection
    required property var appearance

    readonly property bool dark: appearance !== null && appearance.dark
    readonly property color textColor: dark ? "#ececec" : "#1c1c1c"
    readonly property string statusLabel: status.label

    color: dark ? "#1e1e1e" : "#f6f6f6"
    width: 640
    height: 400

    Column {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 16

        ConnectionStatus {
            id: status
            connectionState: window.connection ? window.connection.state : Connection.Connecting
            textColor: window.textColor
        }
        AppearanceSelector {
            appearance: window.appearance
            textColor: window.textColor
        }
    }
}
