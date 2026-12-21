// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: panel
    objectName: "milestonePanel"
    required property var model
    readonly property var sample: model?.display ?? ({})
    visible: !!model && model.visible
    spacing: 8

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
        }
        Label {
            width: (parent.width - parent.spacing) * 0.52
            text: parent.amount
            horizontalAlignment: Text.AlignRight
            wrapMode: Text.Wrap
        }
    }

    Label {
        text: qsTrId("milestone.title")
        font.bold: true
        font.pixelSize: 20
    }
    Label {
        width: panel.width
        wrapMode: Text.Wrap
        text: panel.model?.statusId ? qsTrId(panel.model.statusId)
            : panel.sample.positionId ? qsTrId(panel.sample.positionId) : ""
    }
    Metric { caption: qsTrId("milestone.score"); amount: panel.sample.score ?? "" }
    Metric { caption: qsTrId("milestone.completed"); amount: panel.sample.count ?? "" }
    Metric { caption: qsTrId("milestone.previous"); amount: panel.sample.previous ?? "" }
    Metric { caption: qsTrId("milestone.next"); amount: panel.sample.next ?? "" }
    Metric { caption: qsTrId("milestone.remaining"); amount: panel.sample.remaining ?? "" }
    Metric { caption: qsTrId("milestone.deficit"); amount: panel.sample.deficit ?? "" }

    Row {
        visible: !!panel.sample.percent
        spacing: 12
        ProgressBar {
            objectName: "milestoneBar"
            width: panel.width - parent.spacing - percentage.width
            anchors.verticalCenter: parent.verticalCenter
            to: 1000000
            value: panel.sample.fill ?? 0
        }
        Label {
            id: percentage
            text: panel.sample.percent ?? ""
        }
    }
    Label {
        width: panel.width
        wrapMode: Text.Wrap
        text: qsTrId("milestone.notice")
    }
}
