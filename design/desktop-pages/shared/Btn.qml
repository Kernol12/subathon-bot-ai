// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// A button. kind: "main" carries the gradient, "plain" outlined, "danger" has the alert colour.
// `edits` marks a button that needs the server and the right to change something.
Button {
    id: control
    property string kind: "plain"
    property bool small: false
    property bool edits: false
    property string mark: "" // "play", "pause" or "back"
    enabled: !edits || Mock.canEdit
    readonly property bool filled: kind === "main" && enabled
    readonly property color face: !enabled ? Mock.soft : filled ? Mock.ink : kind === "danger" ? Mock.bad : Mock.ink

    implicitHeight: small ? 28 : 34
    verticalPadding: 0
    horizontalPadding: small ? 10 : 14
    font.pixelSize: small ? 13 : 14
    font.weight: filled ? Font.DemiBold : Font.Medium
    HoverHandler { cursorShape: Qt.PointingHandCursor }

    contentItem: Item {
        implicitWidth: line.implicitWidth
        implicitHeight: line.implicitHeight
        Row {
            id: line
            anchors.centerIn: parent
            spacing: 8
            Glyph {
                visible: control.mark.length > 0
                anchors.verticalCenter: parent.verticalCenter
                width: control.mark === "back" ? 14 : 10
                height: width
                shape: control.mark
                ink: control.face
            }
            Text {
                text: control.text
                textFormat: Text.PlainText
                font: control.font
                color: control.face
            }
        }
    }
    background: Rectangle {
        radius: Mock.corner
        color: control.hovered && control.enabled ? Mock.lift : "transparent"
        border.color: control.visualFocus ? Mock.accent : !control.enabled ? Mock.line : Mock.edge
        border.width: control.visualFocus ? 2 : control.filled ? 0 : 1
        Glow { visible: control.filled; anchors { fill: parent; margins: control.visualFocus ? 3 : 0 } }
    }
}
