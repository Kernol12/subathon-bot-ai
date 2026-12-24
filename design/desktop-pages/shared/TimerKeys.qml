// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Start, Pause and Resume. Only the step that makes sense now is filled.
Row {
    id: keys
    property real each: 116
    spacing: 8
    component Key: Btn {
        property string from
        property string to
        width: keys.each
        kind: "main"
        enabled: Mock.canEdit && Mock.timer === from
        onClicked: Mock.timer = to
    }
    Key { mark: "play"; from: "ready"; to: "running"; text: Mock.t("Start", "Starten") }
    Key { mark: "pause"; from: "running"; to: "paused"; text: Mock.t("Pause", "Pausieren") }
    Key { mark: "play"; from: "paused"; to: "running"; text: Mock.t("Resume", "Fortsetzen") }
}
