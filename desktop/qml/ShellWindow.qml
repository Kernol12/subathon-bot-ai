// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Main desktop window: binds the connection, appearance and language models supplied by the
// application. `color` and `textColor` follow AppearanceModel.dark.
Window {
    required property var connection
    required property var appearance

    // Tests-stage stubs (DESKTOP-001A): a neutral grey that is neither light nor dark.
    color: "#808080"
    readonly property color textColor: "#808080"
    readonly property string statusLabel: ""
}
