// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A state in one word. The word always stands beside the colour.
Row {
    id: dot
    property string kind: "good" // good, warn, bad, idle
    property string text
    property real size: 14
    readonly property color tint: ({good: Mock.good, warn: Mock.warn, bad: Mock.bad, idle: Mock.soft})[kind]
    spacing: 8
    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 8
        height: 8
        radius: 4
        color: dot.kind === "idle" ? "transparent" : dot.tint
        border.width: dot.kind === "idle" ? 1.5 : 0
        border.color: dot.tint
    }
    Text {
        text: dot.text
        textFormat: Text.PlainText
        color: dot.tint
        font.pixelSize: dot.size
        font.weight: Font.DemiBold
    }
}
