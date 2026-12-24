// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// Localized label for one Connection state and, only when Incompatible, the upgrade guidance
// (http-api-v1 §6). Labels come from the shared catalog through qsTrId.
// `detail`, the server's address, follows the label as text to mark and copy.
Column {
    id: status
    property int connectionState: Connection.Connecting
    property string detail: ""

    readonly property string label: {
        switch (connectionState) {
        case Connection.Connected:
            return qsTrId("connection.status.connected")
        case Connection.Offline:
            return qsTrId("connection.status.disconnected")
        case Connection.Reconnecting:
            return qsTrId("connection.status.reconnecting")
        case Connection.Incompatible:
            return qsTrId("connection.status.incompatible")
        default:
            return qsTrId("connection.status.connecting")
        }
    }
    readonly property string guidance: connectionState === Connection.Incompatible
                                       ? qsTrId("connection.guidance.upgrade") : ""

    width: 460
    spacing: 6
    Retranslation {}

    Flow {
        width: parent.width
        spacing: 10
        Rectangle {
            width: 10
            height: name.height
            color: "transparent"
            Rectangle {
                anchors.centerIn: parent
                width: 10
                height: 10
                radius: 5
                color: name.color
            }
        }
        Label {
            id: name
            width: Math.min(implicitWidth, status.width - 20)
            wrapMode: Text.Wrap
            text: status.label
            font.pixelSize: 16
            font.bold: true
            color: status.connectionState === Connection.Connected ? palette.link
                 : [Connection.Offline, Connection.Incompatible].includes(status.connectionState)
                   ? palette.linkVisited : palette.windowText
        }
        TextEdit {
            visible: text.length > 0
            width: Math.min(implicitWidth, status.width)
            wrapMode: TextEdit.WrapAnywhere
            textFormat: TextEdit.PlainText
            text: status.detail
            readOnly: true
            selectByMouse: true
            selectByKeyboard: true
            activeFocusOnTab: true
            font.pixelSize: 16
            color: palette.placeholderText
            selectionColor: palette.highlight
            selectedTextColor: palette.highlightedText
            Accessible.name: qsTrId("server.address")
            Rectangle {
                visible: parent.activeFocus
                anchors.fill: parent
                anchors.margins: -3
                radius: 6
                color: "transparent"
                border.width: 2
                border.color: palette.highlight
            }
        }
    }
    Label {
        visible: text.length > 0
        width: parent.width
        wrapMode: Text.Wrap
        text: status.guidance
        font.pixelSize: 16
    }
}
