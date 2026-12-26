// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The time settings: beside the choice of a group whether they are fixed, and that group. It only
// shows what the model has of the server. Without that it says why, and there is no choice.
// Below the limits stands the owner's draft of two of them, as long as there is one, and above
// both groups what became of it.
Row {
    id: panel
    objectName: "timePanel"
    // TimeSetupModel.
    required property var model
    readonly property var facts: model?.display ?? ({})
    readonly property bool known: facts.initial !== undefined
    readonly property bool editing: !!model?.editing
    readonly property bool compared: !!model?.compared
    readonly property bool matching: !!model?.matching
    property string group: "timeLimits"
    // The last item with the focus on the page went away.
    signal abandoned()
    // `item` says something new about the draft.
    signal announced(Item item)
    spacing: 12

    // As one text, since the model gives its lists anew with every read.
    readonly property string outcome: (compared ? "compared " : "") + (model?.messageIds ?? []).join(" ")
    onOutcomeChanged: if (outcome) announced(notice)

    // Wiping also drops what could be undone.
    onEditingChanged: {
        initial.wipe()
        maximum.wipe()
        if (editing) {
            initial.text = model.initial
            maximum.text = model.maximum
        }
    }
    // As in the menu: hiding alone leaves `control` the focus and the keys.
    function release(control) {
        if (!control.enabled && control.focus) {
            control.focus = false
            abandoned()
        }
    }
    function enter() {
        group = "timeLimits"
        model.enter()
    }
    function arrange() {
        for (const part of [choices, choiceCard, end, limits, zero, initial, maximum, draft, notice, actions, settings, card, panel])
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
    component Entry: OrbitField {
        width: parent.width
        visible: !panel.compared
        enabled: panel.editing && !panel.compared
        readOnly: !panel.matching
        problem: panel.model?.errorField === name ? qsTrId(panel.model.errorId) : ""
        onEnabledChanged: panel.release(input)
        onEdited: panel.model.change(initial.text, maximum.text)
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
                    enabled: panel.known
                    onEnabledChanged: panel.release(this)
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
            Column {
                id: notice
                objectName: "timeNotice"
                width: parent.width
                spacing: 10
                Line {
                    text: panel.known ? qsTrId(panel.facts.editable ? "time.open" : "time.locked")
                        : panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
                }
                Repeater {
                    model: panel.model?.messageIds ?? []
                    Line {
                        required property string modelData
                        text: qsTrId(modelData)
                        color: modelData === "time.saved" ? palette.link : palette.linkVisited
                    }
                }
            }
            Column {
                id: limits
                visible: panel.known && panel.group === "timeLimits"
                width: parent.width
                spacing: 14
                Heading { text: qsTrId("time.limits") }
                Line { visible: panel.editing; text: qsTrId("time.current"); font.bold: true }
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
                OrbitButton {
                    id: edit
                    objectName: "timeEdit"
                    compact: true
                    primary: false
                    visible: !!panel.facts.editable && !panel.editing
                    enabled: !!panel.model?.canEdit
                    text: qsTrId("time.edit")
                    onEnabledChanged: panel.release(edit)
                    // Lets go first, since a focus that is passed on comes later than the input's.
                    onClicked: {
                        focus = false
                        panel.model.edit()
                        if (panel.editing)
                            initial.focusInput()
                        else
                            panel.abandoned()
                    }
                }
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
            // The entries. Once the settings are changed or fixed elsewhere only as plain text.
            Column {
                id: draft
                visible: panel.editing && (!panel.known || panel.group === "timeLimits")
                width: parent.width
                spacing: 14
                Line { text: qsTrId("time.draft"); font.bold: true }
                Entry { id: initial; name: "timeInitial"; label: qsTrId("guided.initial") }
                Entry {
                    id: maximum
                    name: "timeMaximum"
                    label: qsTrId("guided.maximum")
                    placeholderText: qsTrId("guided.unlimited")
                }
                Line { visible: panel.matching; text: qsTrId("time.format"); font.pixelSize: 14 }
                Fact { visible: panel.compared; name: qsTrId("guided.initial"); value: panel.model?.initial ?? "" }
                Fact { visible: panel.compared; name: qsTrId("guided.maximum"); value: panel.model?.maximum || qsTrId("guided.unlimited") }
            }
            Flow {
                id: actions
                visible: panel.editing && !panel.model.saving
                width: parent.width
                spacing: 10
                OrbitButton {
                    id: save
                    objectName: "timeSave"
                    visible: panel.matching
                    enabled: !!panel.model?.canSave
                    text: qsTrId("common.action.save")
                    onEnabledChanged: panel.release(save)
                    onClicked: {
                        panel.model.save()
                        if (!panel.model.errorField)
                            return
                        panel.group = "timeLimits"
                        ;[initial, maximum].find(entry => entry.name === panel.model.errorField).focusInput()
                    }
                }
                OrbitButton {
                    id: discard
                    objectName: "timeDiscard"
                    primary: false
                    enabled: actions.visible
                    text: qsTrId("time.discard")
                    onEnabledChanged: panel.release(discard)
                    onClicked: panel.model.discard()
                }
            }
        }
    }
}
