// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: panel
    objectName: "milestonePanel"
    required property var model
    required property color rose
    required property color track
    readonly property var sample: model?.display ?? ({})
    // The next target is the heading; without one the position on the track is.
    readonly property bool targeted: !!sample.next
    readonly property bool positioned: !!sample.positionId && !targeted
    readonly property bool offered: !!model && model.visible
    visible: offered
    spacing: 10

    component Metric: Row {
        required property string caption
        property string amount
        width: parent.width
        visible: amount.length > 0
        spacing: 8
        Label {
            width: (parent.width - parent.spacing) * 0.48
            text: parent.caption
            wrapMode: Text.Wrap
            font.pixelSize: 14
        }
        Label {
            width: (parent.width - parent.spacing) * 0.52
            text: parent.amount
            horizontalAlignment: Text.AlignRight
            wrapMode: Text.Wrap
            font.pixelSize: 14
            font.weight: Font.DemiBold
        }
    }

    component Line: Label {
        width: parent.width
        wrapMode: Text.Wrap
        font.pixelSize: 16
    }

    Line {
        text: qsTrId("milestone.title")
        font.bold: true
        font.pixelSize: 13
        font.capitalization: Font.AllUppercase
        font.letterSpacing: 1.6
    }
    Line {
        font.bold: panel.positioned
        font.pixelSize: panel.positioned ? 24 : 16
        text: panel.model?.statusId ? qsTrId(panel.model.statusId)
            : panel.sample.positionId ? qsTrId(panel.sample.positionId) : ""
    }
    Line { visible: panel.targeted; font.pixelSize: 14; text: qsTrId("milestone.next") }
    Line { visible: panel.targeted; font.pixelSize: 28; font.bold: true; text: panel.sample.next ?? "" }
    Row {
        visible: !!panel.sample.percent
        spacing: 12
        ProgressBar {
            id: bar
            objectName: "milestoneBar"
            width: panel.width - parent.spacing - percentage.width
            height: 18
            anchors.verticalCenter: parent.verticalCenter
            to: 1000000
            value: panel.sample.fill ?? 0
            background: Rectangle {
                y: 3
                height: 12
                radius: 6
                color: panel.track
            }
            contentItem: Item {
                Rectangle {
                    y: 3
                    width: marker.x + marker.width / 2
                    height: 12
                    radius: 6
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: palette.highlight }
                        GradientStop { position: 1; color: panel.rose }
                    }
                }
                Rectangle {
                    id: marker
                    x: bar.position * (bar.width - width)
                    width: 18
                    height: 18
                    radius: 9
                    color: palette.alternateBase
                    border.width: 4
                    border.color: panel.rose
                }
            }
        }
        Label {
            id: percentage
            font.pixelSize: 16
            font.bold: true
            text: panel.sample.percent ?? ""
        }
    }
    Metric { caption: qsTrId("milestone.score"); amount: panel.sample.score ?? "" }
    Metric { caption: qsTrId("milestone.completed"); amount: panel.sample.count ?? "" }
    Metric { caption: qsTrId("milestone.previous"); amount: panel.sample.previous ?? "" }
    Metric { caption: qsTrId("milestone.remaining"); amount: panel.sample.remaining ?? "" }
    Metric { caption: qsTrId("milestone.deficit"); amount: panel.sample.deficit ?? "" }

    Line { font.pixelSize: 14; text: qsTrId("milestone.notice") }
}
