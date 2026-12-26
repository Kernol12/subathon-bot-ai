// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The time settings: beside the choice of a group whether they are fixed, and that group. It only
// shows what the model has of the server. Without that it says why, and there is no choice.
Row {
    id: panel
    objectName: "timePanel"
    // TimeSetupModel.
    required property var model
    readonly property var facts: model?.display ?? ({})
    readonly property bool known: facts.initial !== undefined
    property string group: "timeLimits"
    // The choices went away, and one of them was the last item with the focus on the page.
    signal abandoned()
    spacing: 12

    function enter() {
        group = "timeLimits"
        model.enter()
    }
    function arrange() {
        for (const part of [choices, choiceCard, end, limits, zero, settings, card, panel])
            part.forceLayout()
    }

    component Line: Label {
        width: parent.width
        visible: text.length > 0
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 16
    }
    component Heading: Line { font.pixelSize: 20; font.bold: true }
    // A setting under its name.
    component Fact: Column {
        id: fact
        required property string name
        required property string value
        width: parent.width
        spacing: 2
        Line { text: fact.name; font.pixelSize: 14; color: palette.placeholderText }
        Line { text: fact.value; font.weight: Font.DemiBold }
    }

    OrbitCard {
        id: choiceCard
        visible: panel.known
        width: 200
        side: 16
        rim: 16
        Column {
            id: choices
            width: parent.width
            spacing: 10
            Repeater {
                model: ["timeLimits", "timeZero"]
                OrbitButton {
                    required property string modelData
                    objectName: modelData
                    width: choices.width
                    compact: true
                    checkable: true
                    autoExclusive: true
                    checked: panel.group === modelData
                    Accessible.role: Accessible.RadioButton
                    text: modelData === "timeZero" ? qsTrId("time.zero") : qsTrId("time.limits")
                    // As in the menu: hiding alone leaves it the focus and the keys.
                    enabled: panel.known
                    onEnabledChanged: {
                        if (!enabled && focus) {
                            focus = false
                            panel.abandoned()
                        }
                    }
                    onClicked: panel.group = modelData
                }
            }
        }
    }
    OrbitCard {
        id: card
        width: panel.width - (panel.known ? choiceCard.width + panel.spacing : 0)
        side: 24
        rim: 24
        Column {
            id: settings
            width: parent.width
            spacing: 20
            Line {
                text: panel.known ? qsTrId(panel.facts.editable ? "time.open" : "time.locked")
                    : panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
            }
            Column {
                id: limits
                visible: panel.known && panel.group === "timeLimits"
                width: parent.width
                spacing: 14
                Heading { text: qsTrId("time.limits") }
                Fact { name: qsTrId("guided.initial"); value: panel.facts.initial ?? "" }
                Fact { name: qsTrId("guided.maximum"); value: panel.facts.maximum || qsTrId("guided.unlimited") }
                Fact { name: qsTrId("time.end"); value: panel.facts.date ? "" : qsTrId("time.none") }
                Row {
                    id: end
                    visible: !!panel.facts.date
                    width: parent.width
                    spacing: 12
                    Fact { width: (end.width - end.spacing) / 2; name: qsTrId("time.day"); value: panel.facts.date ?? "" }
                    Fact { width: (end.width - end.spacing) / 2; name: qsTrId("page.time"); value: panel.facts.time ?? "" }
                }
                Line { text: panel.facts.moment ?? "" }
            }
            Column {
                id: zero
                visible: panel.known && panel.group === "timeZero"
                width: parent.width
                spacing: 14
                Heading { text: qsTrId("time.zero") }
                Line { text: qsTrId(panel.facts.graceApplies ? "time.grace" : "time.immediate"); font.weight: Font.DemiBold }
                Fact { name: qsTrId("timer.phase.grace"); value: panel.facts.grace ?? "" }
                Fact { name: qsTrId("time.again"); value: qsTrId(panel.facts.shared ? "time.shared" : "time.fresh") }
                Line { visible: !panel.facts.graceApplies; text: qsTrId("time.inactive") }
            }
        }
    }
}
