// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The rules in force, only to be read: on the left five of them at a time, beside them all about
// the selected one. Without rules it says why. Names and descriptions are the owner's own text.
Row {
    id: panel
    objectName: "rulesPanel"
    // RulesSetupModel.
    required property var model
    readonly property var rules: model?.rules ?? []
    readonly property int selected: model?.selected ?? -1
    readonly property var rule: rules[selected] ?? null
    readonly property int first: Math.max(0, selected - selected % 5) // of the five
    // The last item with the focus on the page went away.
    signal abandoned()
    // `item` says something new.
    signal announced(Item item)
    spacing: 12

    function titleOf(index) { return (index + 1) + ". " + (rules[index]?.name ?? "") }
    function stateOf(rule) { return rule?.enabled ? qsTrId("rules.on") : qsTrId("rules.off") }
    function quoted(text) { return text ? qsTrId("rules.text").replace("{text}", () => text) : qsTrId("rules.no_text") }
    // The lines of a condition, moved in under their group by two steps at most.
    function linesOf(condition) {
        return condition.map(line => {
            const said = line.parts.map(part => part.id ? qsTrId(part.id) : part.text === undefined ? part.value : quoted(part.text))
            const text = !line.person ? said.join(" ") : said[0] + " (" + [1, 3, 5].map(i => said[i] + " " + said[i + 1]).join(", ") + ")"
            return {text: (line.path ? line.path + " " : "") + text, step: Math.min(2, line.path.split(".").length - 1)}
        })
    }
    // When the selected rule applies, line by line: what holds for every event, then the events.
    readonly property var applies: {
        if (!rule?.triggers)
            return []
        const small = id => ({text: qsTrId(id), small: true})
        const lines = [small("rules.when")]
        if (rule.common.length)
            lines.push(small("rules.common"), ...linesOf(rule.common), small("rules.events"))
        rule.triggers.forEach((trigger, i) => {
            if (i)
                lines.push(small("rules.or"))
            lines.push({text: qsTrId(trigger.nameId), bold: true})
            if (trigger.condition.length)
                lines.push(small("rules.if"), ...linesOf(trigger.condition))
        })
        return lines
    }
    function choose(index) {
        model.select(index)
        announced(heading)
    }
    // Gives the focus to the selected rule, if there is one.
    function takeFocus() {
        if (rule)
            choices.itemAt(selected - first).forceActiveFocus(Qt.TabFocusReason)
        return !!rule
    }
    // As in the menu: hiding alone leaves `control` the focus and the keys.
    function release(control) {
        if (!control.enabled && control.focus) {
            control.focus = false
            abandoned()
        }
    }

    component Turn: OrbitButton {
        id: turn
        width: parent.width
        compact: true
        primary: false
        visible: enabled
        onEnabledChanged: panel.release(turn)
    }

    OrbitCard {
        id: list
        visible: !!panel.rule
        width: Math.round(panel.width * 0.36)
        side: 16
        rim: 16
        Column {
            width: parent.width
            spacing: 10
            Repeater {
                id: choices
                // Always as many, so that a new read keeps them and the focus.
                model: 5
                OrbitButton {
                    id: choice
                    required property int index
                    readonly property int place: panel.first + index
                    objectName: "rule" + (place + 1)
                    width: parent.width
                    compact: true
                    checkable: true
                    autoExclusive: true
                    checked: place === panel.selected
                    enabled: place < panel.rules.length
                    visible: enabled
                    onEnabledChanged: panel.release(choice)
                    onClicked: panel.choose(place)
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: title.text + ", " + state.text
                    // Not as the button's text, which would make a key of an "&" in it.
                    contentItem: Column {
                        TimeSetupView.Line { id: title; text: panel.titleOf(choice.place); font.pixelSize: 14; font.bold: true }
                        TimeSetupView.Line { id: state; text: panel.stateOf(panel.rules[choice.place]); font.pixelSize: 13; color: palette.placeholderText }
                    }
                }
            }
            Turn {
                objectName: "rulesPrevious"
                text: qsTrId("rules.previous")
                enabled: panel.first > 0
                onClicked: panel.choose(panel.first - 5)
            }
            Turn {
                objectName: "rulesNext"
                text: qsTrId("rules.next")
                enabled: panel.first + 5 < panel.rules.length
                onClicked: panel.choose(panel.first + 5)
            }
        }
    }
    OrbitCard {
        width: panel.width - (list.visible ? list.width + panel.spacing : 0)
        side: 24
        rim: 24
        TimeSetupView.Line { visible: !panel.rule; text: panel.model?.statusId ? qsTrId(panel.model.statusId) : "" }
        Column {
            visible: !!panel.rule
            width: parent.width
            spacing: 14
            TimeSetupView.Heading { id: heading; text: panel.titleOf(panel.selected) }
            TimeSetupView.Line { text: panel.rule?.description ?? "" }
            TimeSetupView.Line { text: panel.stateOf(panel.rule); font.weight: Font.DemiBold }
            TimeSetupView.Fact { name: qsTrId("rules.priority"); value: panel.rule?.priority ?? "" }
            TimeSetupView.Fact { name: qsTrId("rules.group"); value: panel.rule?.group || qsTrId("provider.none") }
            TimeSetupView.Line { visible: !!panel.rule?.group; text: qsTrId("rules.order") }
            TimeSetupView.Fact {
                name: qsTrId("rules.excludes")
                value: panel.rule?.excludes.map(panel.titleOf).join("\n") || qsTrId("provider.none")
            }
            Column {
                width: parent.width
                spacing: 4
                Repeater {
                    // By number, so that another language keeps the lines.
                    model: panel.applies.length
                    TimeSetupView.Line {
                        required property int index
                        readonly property var line: panel.applies[index] ?? null
                        text: line?.text ?? ""
                        leftPadding: 16 * (line?.step ?? 0)
                        font.pixelSize: line?.small ? 14 : 16
                        font.weight: line?.bold ? Font.DemiBold : Font.Normal
                        color: line?.small ? palette.placeholderText : palette.windowText
                    }
                }
            }
            TimeSetupView.Fact {
                name: qsTrId("rules.actions")
                value: panel.rule?.changes.map(change => qsTrId(change.nameId) + ": " + change.amount
                                               + (change.unitId ? " " + qsTrId(change.unitId) : "")).join("\n") || qsTrId("provider.none")
            }
        }
    }
}
