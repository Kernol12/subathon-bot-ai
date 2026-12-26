// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The time settings: beside the choice of a group whether they are fixed, and that group. It only
// shows what the model has of the server. Without that it says why, and there is no choice.
// Below each group stands the owner's draft of it, as long as there is one, and above both what
// became of the draft.
Row {
    id: panel
    objectName: "timePanel"
    // TimeSetupModel.
    required property var model
    readonly property var facts: model?.display ?? ({})
    readonly property var entries: model?.entries ?? ({})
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
        for (const entry of [initial, maximum, date, clock, period])
            entry.wipe()
        if (editing) {
            initial.text = model.initial
            maximum.text = model.maximum
            date.text = model.entries.date
            clock.text = model.entries.time
            period.text = model.entries.grace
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
    // From the inside out.
    function arrange(part = panel) {
        for (const child of part.children)
            arrange(child)
        part.forceLayout?.()
    }
    // Opens the draft and goes to its first input in the group.
    function begin(button) {
        // Lets go first, since a focus that is passed on comes later than the input's.
        button.focus = false
        model.edit()
        if (!editing)
            abandoned()
        else if (group === "timeLimits")
            initial.focusInput()
        else
            (entries.graceApplies ? grace : immediate).forceActiveFocus(Qt.TabFocusReason)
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
    }
    // The hard end of the server or of the draft.
    component HardEnd: Column {
        id: end
        required property var said
        width: parent.width
        spacing: 14
        Fact { name: qsTrId("time.end"); value: end.said.date || end.said.time ? "" : qsTrId("time.none") }
        Row {
            id: pair
            visible: !!end.said.date || !!end.said.time
            width: parent.width
            spacing: 12
            Fact { width: (pair.width - pair.spacing) / 2; name: qsTrId("time.day"); value: end.said.date ?? "" }
            Fact { width: (pair.width - pair.spacing) / 2; name: qsTrId("page.time"); value: end.said.time ?? "" }
        }
        Line { text: end.said.moment ?? "" }
    }
    // The settings at zero, likewise.
    component AtZero: Column {
        id: atZero
        required property var said
        width: parent.width
        spacing: 14
        Line { text: qsTrId(atZero.said.graceApplies ? "time.grace" : "time.immediate"); font.weight: Font.DemiBold }
        Fact { name: qsTrId("timer.phase.grace"); value: atZero.said.grace ?? "" }
        Fact { name: qsTrId("time.again"); value: qsTrId(atZero.said.shared ? "time.shared" : "time.fresh") }
        Line { visible: !atZero.said.graceApplies; text: qsTrId("time.inactive") }
    }
    // One of two, side by side.
    component Choice: OrbitButton {
        id: choice
        width: (parent.width - parent.spacing) / 2
        compact: true
        checkable: true
        autoExclusive: true
        Accessible.role: Accessible.RadioButton
        onEnabledChanged: panel.release(choice)
    }
    component EditButton: OrbitButton {
        id: opener
        compact: true
        primary: false
        visible: !!panel.facts.editable && !panel.editing
        enabled: !!panel.model?.canEdit
        onEnabledChanged: panel.release(opener)
        onClicked: panel.begin(opener)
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
                visible: panel.known && panel.group === "timeLimits"
                width: parent.width
                spacing: 14
                Heading { text: qsTrId("time.limits") }
                Line { visible: panel.editing; text: qsTrId("time.current"); font.bold: true }
                Fact { name: qsTrId("guided.initial"); value: panel.facts.initial ?? "" }
                Fact { name: qsTrId("guided.maximum"); value: panel.facts.maximum || qsTrId("guided.unlimited") }
                HardEnd { said: panel.facts }
                EditButton { objectName: "timeEdit"; text: qsTrId("time.edit") }
            }
            Column {
                visible: panel.known && panel.group === "timeZero"
                width: parent.width
                spacing: 14
                Heading { text: qsTrId("time.zero") }
                Line { visible: panel.editing; text: qsTrId("time.current"); font.bold: true }
                AtZero { said: panel.facts }
                EditButton { objectName: "timeEditZero"; text: qsTrId("time.edit_zero") }
            }
            // The entries of the group, or of both while no settings are shown. Once the settings
            // are changed or fixed elsewhere only as plain text.
            Line { visible: panel.editing; text: qsTrId("time.draft"); font.bold: true }
            Column {
                visible: panel.editing && (!panel.known || panel.group === "timeLimits")
                width: parent.width
                spacing: 14
                Entry {
                    id: initial
                    name: "timeInitial"
                    label: qsTrId("guided.initial")
                    onEdited: panel.model.change(text, maximum.text)
                }
                Entry {
                    id: maximum
                    name: "timeMaximum"
                    label: qsTrId("guided.maximum")
                    placeholderText: qsTrId("guided.unlimited")
                    onEdited: panel.model.change(initial.text, text)
                }
                Line { visible: panel.matching; text: qsTrId("time.format"); font.pixelSize: 14 }
                Fact { visible: panel.compared; name: qsTrId("guided.initial"); value: panel.model?.initial ?? "" }
                Fact { visible: panel.compared; name: qsTrId("guided.maximum"); value: panel.model?.maximum || qsTrId("guided.unlimited") }

                Line { visible: !panel.compared; text: qsTrId("time.end"); font.weight: Font.DemiBold }
                Row {
                    id: when
                    visible: !panel.compared
                    width: parent.width
                    spacing: 12
                    Entry {
                        id: date
                        width: (when.width - when.spacing) / 2
                        name: "timeDate"
                        label: qsTrId("time.day")
                        placeholderText: qsTrId("time.none")
                        onEdited: panel.model.changeEnd(text, clock.text)
                    }
                    Entry {
                        id: clock
                        width: (when.width - when.spacing) / 2
                        name: "timeClock"
                        label: qsTrId("page.time")
                        placeholderText: qsTrId("time.none")
                        onEdited: panel.model.changeEnd(date.text, text)
                    }
                }
                Line { visible: !panel.compared && text.length > 0; text: panel.entries.moment ?? "" }
                Line { visible: panel.matching; text: qsTrId("time.end_format"); font.pixelSize: 14 }
                HardEnd { visible: panel.compared; said: panel.entries }
            }
            Column {
                id: zeroInputs
                visible: panel.matching && panel.group === "timeZero"
                enabled: panel.matching
                width: parent.width
                spacing: 14
                function change(graceApplies, shared) { panel.model.changeZero(graceApplies, period.text, shared) }
                Row {
                    width: parent.width
                    spacing: 12
                    Choice {
                        id: immediate
                        objectName: "timeImmediate"
                        text: qsTrId("time.immediate")
                        checked: !panel.entries.graceApplies
                        onClicked: zeroInputs.change(false, panel.entries.shared)
                    }
                    Choice {
                        id: grace
                        objectName: "timeGrace"
                        text: qsTrId("time.grace")
                        checked: !!panel.entries.graceApplies
                        onClicked: zeroInputs.change(true, panel.entries.shared)
                    }
                }
                Entry {
                    id: period
                    name: "timePeriod"
                    label: qsTrId("timer.phase.grace")
                    onEdited: zeroInputs.change(panel.entries.graceApplies, panel.entries.shared)
                }
                Line { text: qsTrId("time.grace_format"); font.pixelSize: 14 }
                Line { text: qsTrId("time.again"); font.pixelSize: 14; font.weight: Font.DemiBold }
                Row {
                    width: parent.width
                    spacing: 12
                    Choice {
                        objectName: "timeFresh"
                        text: qsTrId("time.fresh")
                        checked: !panel.entries.shared
                        onClicked: zeroInputs.change(panel.entries.graceApplies, false)
                    }
                    Choice {
                        objectName: "timeShared"
                        text: qsTrId("time.shared")
                        checked: !!panel.entries.shared
                        onClicked: zeroInputs.change(panel.entries.graceApplies, true)
                    }
                }
                Line { visible: !panel.entries.graceApplies; text: qsTrId("time.inactive") }
            }
            AtZero {
                visible: panel.editing && !panel.matching && (!panel.known || panel.group === "timeZero")
                said: panel.entries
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
                        const wrong = [initial, maximum, date, clock, period].find(entry => entry.name === panel.model.errorField)
                        if (!wrong)
                            return
                        panel.group = wrong === period ? "timeZero" : "timeLimits"
                        wrong.focusInput()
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
