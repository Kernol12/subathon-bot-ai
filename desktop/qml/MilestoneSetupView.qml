// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The saved milestones of the next Start, and at their right the chosen one. They are only shown.
// Beside the progress nothing of this is left but that the settings are fixed.
Column {
    id: panel
    objectName: "targetsPage"
    // MilestoneSetupModel.
    required property var model
    // Whether the page has the progress.
    required property bool live
    readonly property var facts: live ? {} : model?.display ?? {}
    readonly property int chosen: list.count > 0 ? model.selected : -1
    signal abandoned()
    spacing: 12

    OrbitCard {
        visible: !!panel.model?.stateId
        width: parent.width
        slim: true
        TimeSetupView.Line { text: panel.model?.stateId ? qsTrId(panel.model.stateId) : "" }
    }
    Row {
        visible: !panel.live
        width: parent.width
        spacing: 12
        OrbitCard {
            id: listCard
            visible: list.count > 0
            width: 280
            side: 16
            rim: 16
            MilestoneList {
                id: list
                objectName: "savedTargets"
                width: parent.width
                selectable: true
                selected: panel.chosen
                sample: panel.facts
                onChosen: index => panel.model.select(index)
                onAbandoned: panel.abandoned()
            }
        }
        OrbitCard {
            width: parent.width - (list.count > 0 ? listCard.width + parent.spacing : 0)
            side: 24
            rim: 28
            TimeSetupView.Heading { text: qsTrId("time.current") }
            TimeSetupView.Line { text: panel.model?.statusId ? qsTrId(panel.model.statusId) : "" }
            TimeSetupView.Line { text: list.nameOf(panel.chosen); font.weight: Font.DemiBold }
            TimeSetupView.Fact { visible: panel.chosen >= 0; name: qsTrId("rules.points"); value: panel.facts.targets?.[panel.chosen] ?? "" }
        }
    }
    OrbitCard {
        visible: !panel.live
        width: parent.width
        slim: true
        TimeSetupView.Line { text: qsTrId("milestone.notice"); font.pixelSize: 14 }
    }
}
