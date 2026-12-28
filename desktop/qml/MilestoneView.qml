// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: panel
    objectName: "milestonePanel"
    required property var model
    required property color track
    readonly property var sample: model?.display ?? ({})
    // The next target is the heading; without one the position on the track is.
    readonly property bool targeted: !!sample.next
    readonly property bool positioned: !!sample.positionId && !targeted
    readonly property bool offered: !!model && model.visible
    visible: offered
    spacing: 10

    // As in the list, the name of the server file or the number.
    function nameOf(index) {
        return sample.names?.[index] || qsTrId("rules.milestone_ref") + " " + (index + 1)
    }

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

    component Detail: Line {
        visible: text.length > 0
        textFormat: Text.PlainText
        font.pixelSize: 14
    }

    Line {
        text: qsTrId("milestone.title")
        font.weight: Font.DemiBold
        font.pixelSize: 13
        color: palette.placeholderText
    }
    Line {
        font.bold: panel.positioned
        font.pixelSize: panel.positioned ? 24 : 16
        text: panel.model?.statusId ? qsTrId(panel.model.statusId)
            : panel.sample.positionId ? qsTrId(panel.sample.positionId) : ""
    }
    Line { visible: panel.targeted; font.pixelSize: 14; text: qsTrId("milestone.next") }
    Line { visible: panel.targeted; font.pixelSize: 28; font.bold: true; text: panel.sample.next ?? "" }
    Detail { text: panel.targeted ? panel.nameOf(panel.sample.reached) : "" }
    MilestoneBar {
        width: panel.width
        barName: "milestoneBar"
        sample: panel.sample
        track: panel.track
    }
    Metric { caption: qsTrId("milestone.score"); amount: panel.sample.score ?? "" }
    Metric { caption: qsTrId("milestone.completed"); amount: panel.sample.count ?? "" }
    Metric { caption: qsTrId("milestone.previous"); amount: panel.sample.previous ?? "" }
    Detail { text: panel.sample.previous ? panel.nameOf(panel.sample.reached - 1) : "" }
    Detail { text: panel.sample.times?.[panel.sample.reached - 1] ?? "" }
    Metric { caption: qsTrId("milestone.remaining"); amount: panel.sample.remaining ?? "" }
    Metric { caption: qsTrId("milestone.deficit"); amount: panel.sample.deficit ?? "" }

    Line { font.pixelSize: 14; text: qsTrId("milestone.notice") }
}
