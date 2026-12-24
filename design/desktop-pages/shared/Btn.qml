// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// Pill button. kind: "main" is filled, "plain" outlined, "danger" outlined in the alert colour.
// `edits` marks a button that needs the server and the right to change something.
Button {
    id: control
    property string kind: "plain"
    property bool small: false
    property bool edits: false
    property string mark: "" // "play" or "pause"
    enabled: !edits || Mock.canEdit
    readonly property color face: !enabled ? Mock.soft : kind === "main" ? Mock.accentInk : kind === "danger" ? Mock.bad : Mock.ink

    topPadding: small ? 8 : 11
    bottomPadding: topPadding
    leftPadding: small ? 15 : 22
    rightPadding: leftPadding
    font.pixelSize: small ? 14 : 15
    font.weight: Font.DemiBold
    HoverHandler { cursorShape: Qt.PointingHandCursor }

    contentItem: Item {
        opacity: control.enabled ? 1 : 0.6
        implicitWidth: label.implicitWidth + (control.mark ? 20 : 0)
        implicitHeight: label.implicitHeight
        Row {
            anchors.centerIn: parent
            spacing: 9
            Glyph {
                visible: control.mark.length > 0
                anchors.verticalCenter: parent.verticalCenter
                width: 13
                height: 13
                shape: control.mark
                ink: control.face
            }
            Text {
                id: label
                text: control.text
                textFormat: Text.PlainText
                font: control.font
                color: control.face
            }
        }
    }
    background: Rectangle {
        implicitHeight: control.small ? 36 : 44
        radius: height / 2
        color: control.kind === "main" && control.enabled ? Mock.accent : control.hovered && control.enabled ? Mock.lift : Mock.panel
        border.color: control.kind === "danger" && control.enabled ? Mock.bad : control.hovered ? Mock.accent : Mock.line
        border.width: control.kind === "main" && control.enabled ? 0 : 1
        Rectangle {
            visible: control.visualFocus
            anchors.fill: parent
            anchors.margins: -4
            radius: height / 2
            color: "transparent"
            border.width: 2
            border.color: Mock.accent
        }
    }
}
