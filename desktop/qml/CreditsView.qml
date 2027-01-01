// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// One page of the credited support (#2114), a card for each credit with the lines of the page Held support. It only reads.
Column {
    id: panel
    objectName: "creditsPanel"
    required property var model
    signal abandoned() // A button went away or is locked and had the focus.
    signal turned() // Another page is shown, or none.
    spacing: 14

    Connections {
        target: panel.model
        enabled: panel.visible
        function onChanged() { panel.turned() }
    }
    component Choice: OrbitButton {
        compact: true
        primary: false
        enabled: visible && !!panel.model?.canRefresh
        onEnabledChanged: {
            if (!enabled && focus) {
                focus = false
                panel.abandoned()
            }
        }
    }
    // The named values of a line go into its text once and as they are.
    function filled(line) {
        return !line.values ? line : {text: qsTrId(line.word).replace(/\{(\w+)\}/g, (all, name) => line.values[name] ?? all)}
    }

    Row {
        spacing: 10
        Choice { objectName: "creditsRefresh"; text: qsTrId("review.refresh"); onClicked: panel.model.refresh() }
        Choice { objectName: "creditsNext"; visible: !!panel.model?.canNext; text: qsTrId("review.next"); onClicked: panel.model.next() }
        Choice { objectName: "creditsRetry"; visible: !!panel.model?.canRetry; text: qsTrId("connection.action.retry"); onClicked: panel.model.retry() }
    }
    ReviewView.Line {
        width: parent.width
        visible: text.length > 0
        text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
    }
    Repeater {
        model: panel.model?.rows ?? []
        OrbitCard {
            id: card
            required property var modelData
            width: panel.width
            slim: true
            Repeater { model: card.modelData.map(panel.filled); delegate: ReviewView.Fact {} }
        }
    }
}
