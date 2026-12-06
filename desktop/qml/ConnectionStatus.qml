// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Localized label for one Connection state and, only when Incompatible, the upgrade guidance
// (http-api-v1 §6). Labels come from the shared catalog through qsTrId.
Item {
    property int connectionState: Connection.Connecting
    property color textColor: "black"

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

    Retranslation {}
    implicitWidth: column.implicitWidth
    implicitHeight: column.implicitHeight

    Column {
        id: column
        spacing: 4
        Text { text: label; color: textColor; font.bold: true }
        Text { text: guidance; color: textColor; visible: guidance !== "" }
    }
}
