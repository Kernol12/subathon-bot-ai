// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The state of the two services, one line each: the summary on Connections and, compact, beside the
// dial.
Column {
    id: lines
    // The window's reading of one provider's connection; empty without a current read.
    required property var connectionOf
    property bool compact: false
    readonly property int size: compact ? 13 : 16
    readonly property real gap: compact ? 8 : 10
    // Compact, the longer name gets what it needs in the font in use, and the state has the rest.
    readonly property real nameWidth: compact ? Math.ceil(longer.advanceWidth) : width * 0.45
    spacing: compact ? 6 : 12
    TextMetrics { id: longer; font.pixelSize: lines.size; text: qsTrId("provider.streamelements") }
    Repeater {
        model: ["provider.twitch", "provider.streamelements"]
        Row {
            id: service
            required property string modelData
            readonly property string health: lines.connectionOf(modelData) || "provider.unknown"
            spacing: lines.gap
            Label {
                id: name
                width: lines.nameWidth
                text: qsTrId(service.modelData)
                font.pixelSize: lines.size
            }
            Rectangle {
                y: lines.compact ? Math.round((name.height - height) / 2) : 7
                width: 8
                height: 8
                radius: 4
                color: reading.color
            }
            Label {
                id: reading
                width: lines.width - lines.nameWidth - 2 * lines.gap - 8
                wrapMode: Text.Wrap
                text: qsTrId(service.health)
                font.pixelSize: lines.size
                color: service.health === "connection.status.connected" ? palette.link : palette.windowText
            }
        }
    }
}
