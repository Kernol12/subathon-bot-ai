// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Start, Pause and Resume. Only the step that makes sense now is filled.
Row {
    id: keys
    property real each: 148
    spacing: 12
    Btn {
        width: keys.each
        mark: "play"
        kind: enabled ? "main" : "plain"
        enabled: Mock.canEdit && Mock.timer === "ready"
        text: Mock.t("Start", "Starten")
        onClicked: Mock.timer = "running"
    }
    Btn {
        width: keys.each
        mark: "pause"
        kind: enabled ? "main" : "plain"
        enabled: Mock.canEdit && Mock.timer === "running"
        text: Mock.t("Pause", "Pausieren")
        onClicked: Mock.timer = "paused"
    }
    Btn {
        width: keys.each
        mark: "play"
        kind: enabled ? "main" : "plain"
        enabled: Mock.canEdit && Mock.timer === "paused"
        text: Mock.t("Resume", "Fortsetzen")
        onClicked: Mock.timer = "running"
    }
}
