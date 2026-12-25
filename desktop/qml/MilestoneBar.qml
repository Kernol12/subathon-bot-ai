// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The way to the next target with its percentage, only where the read gives them. Used on Milestones
// and beside the dial.
Row {
    id: line
    // MilestoneViewModel's display.
    required property var sample
    required property color track
    property alias barName: bar.objectName
    property int size: 16
    visible: !!sample.percent
    spacing: 12
    ProgressBar {
        id: bar
        width: line.width - line.spacing - percentage.width
        height: 18
        anchors.verticalCenter: parent.verticalCenter
        to: 1000000
        value: line.sample.fill ?? 0
        background: Rectangle {
            radius: 6
            color: "transparent"
            border.color: line.track
        }
        contentItem: Item {
            OrbitGlow {
                visible: bar.position > 0
                width: Math.max(14, bar.position * parent.width)
                height: parent.height
            }
        }
    }
    Label {
        id: percentage
        font.pixelSize: line.size
        font.bold: true
        text: line.sample.percent ?? ""
    }
}
