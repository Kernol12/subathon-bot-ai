// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The rules in force, only to be read: on the left five of them at a time, beside them all about
// the selected one. Without rules it says why. Names and descriptions are the owner's own text.
// The page has a Trial of them below, also with one rule switched on or off, with other amounts,
// one change of its actions, its triggers or its conditions or other texts, inserted, copied,
// removed or moved, or with another priority, group or exclusions, which it can then save: before
// the Start, and since #1944 also while the event runs.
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
    // Gives the focus to the selected rule, if there is one. While the event runs it waits for the
    // next rules at the text instead of them, until the Trial takes it.
    readonly property bool held: status.activeFocus
    function takeFocus() {
        if (rule)
            choices.itemAt(selected - first).forceActiveFocus(Qt.TabFocusReason)
        else if (model?.live && status.visible)
            status.forceActiveFocus(Qt.TabFocusReason)
        return !!rule || held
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

    component Figure: TimeSetupView.Fact { width: (parent.width - parent.spacing) / 2 }
    // The name or the description of a rule, of as many lines as it has: up to six stand in the
    // field, which is one Tab stop. The model has the text, which only an edit here changes.
    component Words: Column {
        id: words
        required property int index
        required property Trial trial
        readonly property var entry: trial.texts[index] ?? null
        readonly property string label: entry ? qsTrId(entry.nameId) : ""
        readonly property string problem: entry?.problemId ? qsTrId(entry.problemId) : ""
        property string held // as the model last had it, with line ends that the input changes
        property bool filling: false
        function show() {
            const now = trial.model.draft.texts?.[index]?.text ?? ""
            if (now === held)
                return
            filling = true
            area.text = held = now
            filling = false
        }
        // Its place also changes while its text grows, or the title above does.
        function follow() {
            if (area.activeFocus)
                trial.panel.announced(words)
        }
        onYChanged: follow()
        onHeightChanged: follow()
        function focusInput() { frame.forceActiveFocus(Qt.TabFocusReason) }
        function step(forward) { frame.nextItemInFocusChain(forward).forceActiveFocus(forward ? Qt.TabFocusReason : Qt.BacktabFocusReason) }
        width: Math.min(parent.width, 420)
        spacing: 7
        Component.onCompleted: show()
        Connections {
            target: words.trial.model
            function onChanged() { words.show() }
        }
        TimeSetupView.Line { text: words.label; font.pixelSize: 14; font.weight: Font.Bold }
        ScrollView {
            id: frame
            width: parent.width
            height: Math.min(area.implicitHeight, 150)
            contentWidth: availableWidth
            activeFocusOnTab: true
            onEnabledChanged: words.trial.handOver(frame)
            background: Rectangle {
                radius: 6
                color: area.palette.base
                border.width: area.activeFocus ? 2 : 1
                border.color: area.activeFocus ? area.palette.highlight : words.problem ? area.palette.linkVisited : area.palette.mid
            }
            TextArea {
                id: area
                objectName: words.index ? "rulesDescription" : "rulesName"
                focus: true
                activeFocusOnTab: false
                readOnly: words.trial.busy || !words.trial.draft.ready
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                padding: 12
                leftPadding: 15
                rightPadding: 15
                font.pixelSize: 16
                Accessible.name: words.label
                Accessible.description: words.problem
                // Not textEdited, which leaves out what an assistive tool sets.
                onTextChanged: {
                    if (words.filling)
                        return
                    words.held = text
                    words.trial.model.editText(words.index, text)
                    words.show()
                }
                // Reached by keyboard. What is pressed stays under the pointer.
                onActiveFocusChanged: if ([Qt.TabFocusReason, Qt.BacktabFocusReason].includes(focusReason)) words.follow()
                Keys.onTabPressed: words.step(true)
                Keys.onBacktabPressed: words.step(false)
                // A line break only goes into the description.
                Keys.onReturnPressed: event => words.index ? event.accepted = false : words.step(true)
                Keys.onEnterPressed: event => words.index ? event.accepted = false : words.step(true)
            }
        }
        TimeSetupView.Line { text: words.problem; font.pixelSize: 14; color: palette.linkVisited }
    }

    // The groups that a rule can be in, of which it has one, the rules that it can exclude,
    // or what a condition can be.
    component Choices: Column {
        id: choices
        required property Trial trial
        required property var entries // as the model has them
        required property string label
        required property string hint
        property bool single: false
        property string name: single ? "rulesGroup" : "rulesExclude"
        property string place // before each accessible name
        property var pick: (entry, index) => single ? trial.model.chooseGroup(index) : trial.model.exclude(entry.index, !entry.on)
        width: Math.min(parent.width, 420)
        spacing: 7
        function choiceAt(index) { return picks.itemAt(index) }
        TimeSetupView.Line { text: choices.label; font.pixelSize: 14; font.weight: Font.Bold }
        TimeSetupView.Line { text: choices.hint; font.pixelSize: 14 }
        Repeater {
            id: picks
            model: choices.entries.length // by number, so that they stay as long as the draft
            OrbitButton {
                id: pick
                required property int index
                readonly property var entry: choices.entries[index] ?? ({})
                readonly property string title: entry.nameId ? qsTrId(entry.nameId) : entry.text !== undefined ? choices.trial.panel.quoted(entry.text)
                    : (entry.group ? qsTrId("rules.group") + " " + entry.group + " · " : "") + (entry.index + 1) + ". " + entry.name
                objectName: choices.name + (choices.single ? index : entry.index + 1)
                width: parent.width
                compact: true
                checkable: true
                autoExclusive: choices.single
                checked: !!entry.on
                enabled: !!choices.trial.draft.ready && !choices.trial.busy
                Accessible.name: choices.place + title
                Accessible.role: choices.single ? Accessible.RadioButton : Accessible.CheckBox
                // Not as the button's text, as in the list of the rules.
                contentItem: Row {
                    spacing: 10
                    // Tells what is chosen also while the entry cannot be used.
                    Rectangle {
                        id: box
                        width: 18
                        height: 18
                        radius: choices.single ? width / 2 : 3
                        color: "transparent"
                        border.width: 2
                        border.color: name.color
                        Rectangle { visible: pick.checked; anchors.fill: parent; anchors.margins: 4; radius: choices.single ? width / 2 : 0; color: name.color }
                    }
                    TimeSetupView.Line {
                        id: name
                        width: parent.width - box.width - parent.spacing
                        text: pick.title
                        font.pixelSize: 14
                        font.bold: true
                        color: pick.enabled && pick.checked ? palette.buttonText : palette.placeholderText
                    }
                }
                onClicked: choices.pick(entry, index)
                onEnabledChanged: choices.trial.handOver(pick)
            }
            // Lets go of the focus before it is gone.
            onItemRemoved: (index, item) => item.enabled = false
        }
    }
    // The priority, the group and the exclusions of a rule.
    component Selection: Column {
        id: selection
        required property Trial trial
        property alias field: priority
        width: parent.width
        spacing: 14
        OrbitField {
            id: priority
            readonly property string problemId: selection.trial.draft.priority?.problemId ?? ""
            // The model has the text, also when it takes no edit.
            function show() {
                const held = selection.trial.model.draft.priority?.text ?? ""
                if (text !== held)
                    text = held
            }
            width: Math.min(parent.width, 420)
            name: "rulesPriority"
            label: qsTrId("rules.priority")
            problem: problemId ? qsTrId(problemId) : ""
            input.maximumLength: 2147483647
            readOnly: selection.trial.busy || !selection.trial.draft.ready
            Component.onCompleted: show()
            onEdited: selection.trial.model.editPriority(text)
            onAccepted: selection.trial.enter()
            onEnabledChanged: selection.trial.handOver(input)
            Connections {
                target: selection.trial.model
                function onChanged() { priority.show() }
            }
        }
        Choices {
            trial: selection.trial
            entries: trial.draft.groups ?? []
            label: qsTrId("rules.group")
            hint: qsTrId("rules.order")
            single: true
        }
        Choices {
            trial: selection.trial
            entries: trial.draft.others ?? []
            label: qsTrId("rules.excludes")
            hint: qsTrId("rules.exclusions_hint")
        }
    }

    // A number, a name or an ID of a condition. The model has the text, also when it takes no edit.
    component Entry: OrbitField {
        required property Conditions within
        required property string word
        required property string held
        onHeldChanged: if (text !== held) text = held
        width: Math.min(parent.width, 420)
        input.maximumLength: 2147483647
        readOnly: within.trial.busy || !within.trial.draft.ready
        Component.onCompleted: input.Accessible.name = Qt.binding(() => within.place + label)
        onEdited: { within.trial.model.editCondition(word, text); if (text !== held) text = held }
        onAccepted: if (within.form.done) within.trial.enter()
        onEnabledChanged: within.trial.handOver(input)
    }

    // The conditions of a rule, those for all events first, and what is entered for one of them.
    component Conditions: Column {
        id: conditions
        required property Trial trial
        readonly property var trees: trial.draft.conditions?.trees ?? []
        readonly property var form: trial.draft.conditions?.form ?? ({})
        readonly property string place: form.changeId ? titleOf(form.tree, form.path) + " · " : ""
        readonly property var removed: trial.panel.linesOf(form.removed ?? [])
        property bool arranging: false // so that a line is picked for that
        readonly property bool picking: arranging && !form.changeId
        width: parent.width
        spacing: 14
        function titleOf(tree, path) { return (tree ? trial.triggerOf(tree, trees[tree]?.nameId) : qsTrId("rules.common")) + (path ? " · " + path : "") }
        function wayOf(way) { return qsTrId(way.nameId) + (way.path ? " " + way.path + " " + qsTrId(way.kindId) : "") }
        // Goes on with the text or the number that there is, or else with the field, after a removal
        // with the Bits, and to arrange a line with what can be done. A press that comes too late
        // does nothing.
        function start(tree, node, operation) {
            trial.model.startCondition(tree, node, operation)
            if (!form.changeId)
                return
            if (operation === "rules.arrange")
                return trial.goBelow(meaning)
            if (removed.length)
                return trial.changeList(() => {})
            const input = typed.itemAt(0) ?? (form.text ? number : null)
            const next = input ? input.input : lists.itemAt(0).choiceAt(Math.max(0, form.fields.findIndex(one => one.on)))
            next.forceActiveFocus(Qt.TabFocusReason)
            trial.panel.announced(next)
        }
        function arrange(word) {
            trial.model.editCondition("arrange", word)
            if (form.done)
                trial.changeList(() => {})
        }
        TimeSetupView.Line { id: meaning; text: conditions.picking || conditions.form.changeId === "rules.arrange" ? qsTrId("rules.group_meaning") : "" }
        TimeSetupView.Line {
            readonly property var way: conditions.form.way ?? ({})
            text: conditions.place ? conditions.place + (way.nameId ? conditions.wayOf(way) + " \u2192 " + way.to : qsTrId(conditions.form.changeId)) : ""
            font.weight: Font.Bold
        }
        // What goes or is arranged, at its old place. The trees below are those after that.
        Repeater {
            model: conditions.removed.length
            TimeSetupView.Line {
                required property int index
                text: conditions.removed[index]?.text ?? ""
                leftPadding: 16 * (conditions.removed[index]?.step ?? 0)
            }
        }
        TimeSetupView.Line { text: conditions.form.limitId ? qsTrId(conditions.form.limitId) : "" }
        Repeater {
            model: conditions.form.ways?.length ?? 0
            Tool {
                required property int index
                readonly property var way: conditions.form.ways?.[index] ?? ({nameId: ""})
                trial: conditions.trial
                width: parent.width
                objectName: "rulesArrange-" + way.word
                enabled: !!trial.draft.ready && !trial.busy
                text: conditions.wayOf(way)
                Accessible.name: conditions.place + text
                onClicked: conditions.arrange(way.word)
            }
            onItemRemoved: (index, item) => item.enabled = false
        }
        Repeater {
            model: conditions.trees.length // by number, so that they stay as long as the draft
            Column {
                id: tree
                required property int index
                readonly property var entry: conditions.trees[index] ?? ({lines: []})
                readonly property var lines: conditions.trial.panel.linesOf(entry.lines)
                width: parent.width
                spacing: 7
                TimeSetupView.Line { text: conditions.titleOf(tree.index); font.weight: Font.Bold }
                TimeSetupView.Line { text: tree.entry.full ? qsTrId("rules.resource_limit") : "" }
                Repeater {
                    model: Math.max(1, tree.lines.length) // also for what can be done where there is none
                    Column {
                        id: line
                        required property int index
                        readonly property var entry: tree.entry.lines[index] ?? tree.entry
                        readonly property var operations: [["Change", "rules.change_condition"], ["Add", "rules.add_condition"], ["Remove", "rules.remove_condition"]]
                            .filter(one => !conditions.picking && entry[one[0].toLowerCase()])
                        readonly property bool source: conditions.picking && !!entry.arrange
                        width: parent.width
                        spacing: 7
                        readonly property string said: tree.lines[index]?.text ?? qsTrId("provider.none")
                        readonly property int inset: 16 * (tree.lines[index]?.step ?? 0)
                        TimeSetupView.Line { text: line.source ? "" : line.said; leftPadding: line.inset }
                        Repeater {
                            model: line.source ? 1 : 0
                            Tool {
                                trial: conditions.trial
                                x: line.inset
                                width: parent.width - x
                                objectName: "rulesArrange" + tree.index + "-" + line.entry.path
                                Accessible.name: conditions.titleOf(tree.index) + " \u00b7 " + line.said
                                // Not as the button's text, as in the list of the rules.
                                contentItem: TimeSetupView.Line { text: line.said; color: parent.enabled ? palette.buttonText : palette.placeholderText }
                                onClicked: conditions.start(tree.index - 1, line.entry.node, "rules.arrange")
                            }
                            onItemRemoved: (index, item) => item.enabled = false
                        }
                        TimeSetupView.Line { text: line.entry.readonly && !conditions.picking ? qsTrId("rules.condition_readonly") : ""; font.pixelSize: 14 }
                        Flow {
                            visible: tools.count > 0
                            width: parent.width
                            spacing: 8
                            Repeater {
                                id: tools
                                model: line.operations.length
                                Tool {
                                    required property int index
                                    readonly property var operation: line.operations[index] ?? ["", ""]
                                    trial: conditions.trial
                                    objectName: "rulesCondition" + operation[0] + tree.index + (line.entry.path ? "-" + line.entry.path : "")
                                    text: qsTrId(operation[1])
                                    Accessible.name: conditions.titleOf(tree.index, line.entry.path) + " · " + text
                                    onClicked: conditions.start(tree.index - 1, line.entry.node ?? -1, operation[1])
                                }
                                onItemRemoved: (index, item) => item.enabled = false
                            }
                        }
                    }
                }
            }
        }
        Tool {
            objectName: "rulesArrange"
            visible: !conditions.picking && conditions.trees.some(tree => tree.lines.some(line => line.arrange))
            trial: conditions.trial
            text: qsTrId("rules.arrange")
            onClicked: {
                conditions.arranging = !!trial.draft.conditions?.open
                if (conditions.arranging)
                    trial.goBelow(meaning)
            }
        }
        Repeater {
            id: lists
            model: [["field", "rules.field", "Field"], ["comparison", "rules.comparison", "Comparison"], ["value", "rules.value", "Value"]]
            Choices {
                required property var modelData
                visible: entries.length > 0
                trial: conditions.trial
                entries: conditions.form[modelData[0] + "s"] ?? []
                label: qsTrId(modelData[1])
                hint: ""
                single: true
                name: "rulesCondition" + modelData[2]
                place: conditions.place + label + " · "
                pick: entry => trial.model.editCondition(modelData[0], entry.word)
            }
        }
        // A name, the service of a person and both IDs, a date and a time of day, or an amount and its currency.
        TimeSetupView.Line { text: conditions.form.hintId ? qsTrId(conditions.form.hintId) : ""; font.pixelSize: 14 }
        TimeSetupView.Line {
            readonly property var provider: conditions.form.provider ?? ({})
            text: provider.id ? qsTrId("rules.provider") + ": " + qsTrId(provider.id)
                : provider.text ? qsTrId("rules.provider") + ": " + conditions.trial.panel.quoted(provider.text) : ""
        }
        Repeater {
            id: typed
            model: conditions.form.texts?.length ?? 0
            Entry {
                required property int index
                readonly property var part: conditions.form.texts?.[index] ?? ({})
                within: conditions
                word: part.word ?? ""
                held: part.text ?? ""
                name: "rulesConditionText" + index
                label: part.nameId ? qsTrId(part.nameId) : ""
                problem: part.problemId ? qsTrId(part.problemId) : ""
            }
            onItemRemoved: (index, item) => item.enabled = false
        }
        // What the date and the time of day stand for, with the offset from UTC.
        TimeSetupView.Line {
            readonly property var form: conditions.form
            text: (form.momentId ? qsTrId(form.momentId) + ": " : "") + (form.moment ?? "")
        }
        Choices {
            visible: entries.length > 0
            trial: conditions.trial
            entries: conditions.form.empty ?? []
            label: ""
            hint: ""
            single: true
            name: "rulesConditionEmpty"
            place: conditions.place + qsTrId("rules.value") + " · "
            pick: () => trial.model.editCondition("empty", "true")
        }
        Entry {
            id: number
            within: conditions
            word: "value"
            held: conditions.form.text ?? ""
            visible: !!conditions.form.count
            name: "rulesConditionValue"
            label: qsTrId("rules.value")
            problem: conditions.form.problemId ? qsTrId(conditions.form.problemId) : ""
        }
    }

    // Changes the list of the actions, the triggers or the conditions of a rule.
    component Tool: OrbitButton {
        id: tool
        required property Trial trial
        property bool possible: true
        compact: true
        primary: false
        enabled: (!!trial.listed.open || !!trial.triggered.open || !!trial.draft.conditions?.open) && possible
        onEnabledChanged: trial.handOver(tool)
    }

    // All the rules tried with a number of Bits, and what the server says came of it. Before the
    // Start and while the event runs this can be done with one change of them, and that be saved.
    component Trial: OrbitCard {
        id: card
        objectName: "rulesTrial"
        required property var panel // the RulesSetupView
        readonly property var model: panel.model
        readonly property bool ready: !!model?.canTry
        readonly property string saveNotice: model?.saveId ?? ""
        readonly property bool busy: !!model?.trying || saveNotice === "time.saving"
        readonly property int entry: model?.entry ?? 0
        readonly property bool wrong: model?.trialId === "guided.bad_bits"
        readonly property string notice: wrong ? "" : model?.trialId ?? ""
        readonly property var outcome: model?.trial ?? ({})
        readonly property bool offered: ready || !!notice || !!saveNotice
        // The rule changed, which stays when another one is selected, and its amounts or its texts
        // if it is about them.
        readonly property var draft: model?.draft ?? ({})
        readonly property bool switched: draft.name !== undefined
        readonly property var amounts: draft.amounts ?? []
        readonly property var texts: draft.texts ?? []
        readonly property var listed: draft.list ?? ({}) // how the list of the actions can change, or did
        readonly property var triggered: draft.triggers ?? ({}) // the same of its triggers
        property Item opener // the button that began it
        // The field of the Bits has the focus only until the answer, see enter().
        property bool waiting: false
        property bool answered: false // the trial or the save has just ended, see land()
        readonly property Item focused: Window.activeFocusItem // none while the window is inactive
        property Item held // the last one then
        onFocusedChanged: {
            if (!focused)
                return
            held = focused
            if (held !== bits.input)
                waiting = false
        }
        // A rule by its place in the list that is tried.
        function titleOf(index) { return draft.names ? (index + 1) + ". " + (draft.names[index] ?? "") : panel.titleOf(index) }
        // A trigger by its number, from 1, and the name of its kind.
        function triggerOf(number, nameId) { return qsTrId("rules.trigger") + " " + number + (nameId ? " · " + qsTrId(nameId) : "") }
        // What the rules do, line by line, then those of equal priority. Only a trial that ended
        // early can come without a selection.
        readonly property var lines: {
            const refusal = outcome.refusal
            if (refusal)
                return [{text: qsTrId(refusal.nameId), bold: true},
                        {text: (refusal.rule < 0 ? qsTrId("guided.rules") : titleOf(refusal.rule))
                               + (refusal.action ? ", " + qsTrId("rules.draft_action") + " " + refusal.action : "")
                               + (refusal.trigger ? ", " + triggerOf(refusal.trigger) : "") + (refusal.common ? ", " + qsTrId("rules.common") : "")
                               + (refusal.path ? ", " + qsTrId("rules.condition") + " " + refusal.path : "") + (refusal.entryId ? ", " + qsTrId(refusal.entryId) : "")},
                        ...(refusal.target === undefined ? [] : [{text: qsTrId("rules.excludes") + ": " + (refusal.target + 1) + ". " + refusal.targetName}])]
            if (!outcome.ties)
                return []
            const lines = outcome.rules ? [] : [...(draft.names ?? []).map((name, i) => ({text: titleOf(i), bold: true})), {text: qsTrId("rules.no_selection")}]
            if (draft.names?.length === 0)
                lines.push({text: qsTrId("rules.empty")})
            outcome.rules?.forEach((rule, i) => {
                lines.push({text: titleOf(i), bold: true},
                           {text: qsTrId(rule.nameId) + (rule.blocker < 0 ? "" : ": " + titleOf(rule.blocker))})
                rule.changes.forEach((change, j) => {
                    lines.push({text: qsTrId(change.nameId) + ": " + qsTrId("rules.requested") + " " + change.requested
                                      + ", " + qsTrId("rules.applied") + " " + change.applied
                                      + (change.limitedId ? ", " + qsTrId("guided.limited") + ": " + qsTrId(change.limitedId) : "")})
                    if (i === draft.index && draft.idle?.includes(j + 1))
                        lines.push({text: qsTrId("rules.draft_action") + " " + (j + 1) + ": " + qsTrId("rules.no_credit")})
                })
            })
            for (const tie of outcome.ties)
                lines.push({text: qsTrId("rules.ties"), bold: true}, {text: tie.map(i => titleOf(i)).join("\n")})
            return lines
        }
        side: 24
        rim: 24
        // Also drops what could be undone.
        onEntryChanged: bits.wipe()
        onBusyChanged: {
            answered = !busy
            tell()
        }
        onSaveNoticeChanged: tell()
        // The list comes back after a save, above what is said of it.
        onReadyChanged: {
            if (ready && saveNotice)
                tell()
            if (ready)
                Qt.callLater(resume)
        }
        // A refusal is only there with the list, also when it came before it. It stays in view in
        // another language, which can move it. Another format makes the lines anew with the same text.
        readonly property string refused: outcome.refusal ? lines.map(line => line.text).join("\n") : ""
        onRefusedChanged: if (refused) tell()
        // Also that the change can no longer be tried.
        onNoticeChanged: if (switched && notice) tell()

        // Shows what is said of the trial or the save.
        function tell() {
            panel.announced(said)
            if ((waiting || answered) && !busy)
                Qt.callLater(land)
        }
        // Tries the rules. Says whether all that is typed is right; otherwise the first wrong field
        // has the focus.
        function run() {
            model.submit()
            const text = texts.findIndex(one => one.problemId), amount = amounts.findIndex(one => one.problemId)
            const first = text >= 0 ? fields.itemAt(text) : amount >= 0 ? inputs.itemAt(amount)
                        : draft.priority?.problemId ? selection.itemAt(0).field : wrong ? bits : null
            if (first) {
                first.focusInput()
                panel.announced(first)
            }
            return !first
        }
        // As run(), after Return in a field that the answer can move out of sight, where the next key
        // would change it unseen. The field of the Bits, which takes no edit during the trial, has the
        // focus until the answer, then the button above that. Who goes elsewhere meanwhile stays there.
        function enter() {
            if (!run() || !ready)
                return
            bits.focusInput()
            waiting = true
            tell()
        }
        // Later than the answer is shown, so that what has the focus is in view in any case, also where
        // the owner has moved it: the next key goes there. Of a longer text that is its frame.
        function land() {
            if (waiting && start.enabled) {
                held = start
                start.forceActiveFocus(Qt.TabFocusReason)
            }
            waiting = answered = false
            let stop = held
            while (stop && !stop.activeFocusOnTab)
                stop = stop.parent
            // Not by announced(), which can come a frame later.
            if (stop)
                Window.window.reveal(stop)
        }
        // Opens the draft that `button` offers with `start`, and goes to its first input or to the
        // choice before it.
        function begin(button, start) {
            opener = button
            start()
            // The first thing that can be done with the triggers or conditions, with the hint on them if
            // both fit. Not by announced(), which comes later and could move that out of sight.
            if (draft.triggers || draft.conditions)
                return goBelow(hint)
            const input = fields.itemAt(0) ?? inputs.itemAt(0) ?? selection.itemAt(0)?.field ?? bits
            if (draft.first)
                units.itemAt(0).forceActiveFocus(Qt.TabFocusReason)
            else
                input.focusInput()
            panel.announced(draft.first ? choice : input)
        }

        // The first thing that can be done below this text, with the text if both fit.
        function goBelow(text) {
            const tool = text.nextItemInFocusChain()
            tool.forceActiveFocus(Qt.TabFocusReason)
            Window.window.reveal(text)
            Window.window.reveal(tool, text)
        }
        // Changes the list of the actions or the triggers with `change`, whose buttons then give way to what was done.
        // Goes on in the blank amount, if there is one.
        function changeList(change) {
            change()
            const next = inputs.itemAt(listed.editable ?? -1) ?? bits
            next.focusInput()
            panel.announced(next)
        }
        // The focus that has waited for the rules, if it still does, goes on at what can be done here.
        function resume() {
            if (panel.held && ready)
                (start.enabled ? start : discard.enabled ? discard : bits.input).forceActiveFocus(Qt.TabFocusReason)
        }
        // Without `control`, as during the trial, the field has the focus instead.
        function handOver(control) {
            if (control.focus && ready && !control.enabled)
                bits.focusInput()
            else
                panel.release(control)
        }

        Column {
            visible: card.ready
            width: parent.width
            spacing: 14
            TimeSetupView.Heading {
                // While it is not known whether the change is saved, it is not said to be unsaved.
                text: !card.switched ? qsTrId("guided.trial")
                    : ["time.saving", "time.unsure", "rules.in_force"].includes(card.saveNotice) ? qsTrId("time.draft")
                    : qsTrId("rules.draft_title")
            }
            TimeSetupView.Line { text: card.draft.changeId ? qsTrId(card.draft.changeId) : "" }
            TimeSetupView.Line {
                text: card.switched ? (card.draft.index + 1) + ". " + card.draft.name + (card.draft.to === undefined ? "" : " \u2192 " + (card.draft.to + 1)) : ""
                font.bold: true
            }
            TimeSetupView.Line { text: card.switched ? panel.stateOf(card.draft) : ""; font.weight: Font.Bold }
            TimeSetupView.Line { text: card.draft.changeId === "rules.insert" ? qsTrId("rules.new_hint") : "" }
            TimeSetupView.Line { text: card.switched ? qsTrId(card.draft.live ? "rules.live_trial" : "rules.draft_intro") : qsTrId("time.trial") }
            TimeSetupView.Line { text: card.switched ? "" : qsTrId("guided.excludes") }
            // A change says it below, as all that is said of it.
            TimeSetupView.Line { text: !card.switched && card.model?.waitId ? qsTrId(card.model.waitId) : ""; font.weight: Font.Bold }
            // These give way to the one that discards; the field has the focus in between.
            Flow {
                visible: !!card.model?.canInsert
                width: parent.width
                spacing: 12
                OrbitButton {
                    id: change
                    objectName: "rulesSwitch"
                    visible: !!card.model?.canSwitch
                    primary: false
                    enabled: !!card.model?.canSwitch && !card.busy
                    text: panel.rule?.enabled ? qsTrId("rules.switch_off") : qsTrId("rules.switch_on")
                    onClicked: card.begin(change, () => card.model.switchRule())
                    onEnabledChanged: card.handOver(change)
                }
                OrbitButton {
                    id: amend
                    objectName: "rulesAmounts"
                    visible: change.visible
                    primary: false
                    enabled: change.enabled
                    text: panel.rule?.changes.length ? qsTrId("rules.edit_amounts") : qsTrId("rules.first_action")
                    onClicked: card.begin(amend, () => card.model.editAmounts())
                    onEnabledChanged: card.handOver(amend)
                }
                Repeater {
                    model: [["rulesInsert", "rules.insert"], ["rulesDuplicate", "rules.duplicate"], ["rulesTexts", "rules.edit_text"],
                            ["rulesRemove", "rules.remove"], ["rulesUp", "rules.move_up"], ["rulesDown", "rules.move_down"],
                            ["rulesSelection", "rules.edit_selection"], ["rulesTriggers", "rules.edit_triggers"],
                            ["rulesConditions", "rules.edit_conditions"]]
                    OrbitButton {
                        id: tool
                        required property var modelData
                        readonly property string what: modelData[1]
                        readonly property int last: card.panel.rules.length - 1
                        objectName: modelData[0]
                        visible: what === "rules.insert" || change.visible
                        compact: true
                        primary: false
                        enabled: (what === "rules.insert" ? !!card.model?.canInsert && !card.busy : change.enabled)
                                 && (what !== "rules.move_up" || card.panel.selected > 0) && (what !== "rules.move_down" || card.panel.selected < last)
                        text: qsTrId(what)
                        onClicked: card.begin(tool, () => card.model.beginChange(what))
                        onEnabledChanged: card.handOver(tool)
                    }
                }
            }
            // What the first action of a rule changes.
            Row {
                id: choice
                visible: !!card.draft.first
                width: Math.min(parent.width, 420)
                spacing: 12
                Repeater {
                    id: units
                    model: ["page.time", "rules.points"]
                    OrbitButton {
                        id: unit
                        required property string modelData
                        objectName: modelData === "page.time" ? "rulesFirstTime" : "rulesFirstPoints"
                        width: (choice.width - choice.spacing) / 2
                        compact: true
                        checkable: true
                        autoExclusive: true
                        checked: card.amounts[0]?.nameId === modelData
                        enabled: !!card.draft.first && !!card.draft.ready && !card.busy
                        text: qsTrId(modelData)
                        Accessible.role: Accessible.RadioButton
                        onClicked: card.model.chooseAction(modelData === "page.time")
                        onEnabledChanged: card.handOver(unit)
                    }
                }
            }
            TimeSetupView.Line { text: card.draft.list ? qsTrId("rules.action_hint") : "" }
            TimeSetupView.Line {
                text: card.listed.changeId ? (card.listed.from ? qsTrId("rules.draft_action") + " " + card.listed.from + " · " : "") + qsTrId(card.listed.changeId) : ""
                font.weight: Font.Bold
            }
            TimeSetupView.Line { text: card.listed.changeId && !card.amounts.length ? qsTrId("provider.none") : "" }
            Repeater {
                id: inputs
                model: card.amounts.length // by number, so that they stay as long as the draft
                OrbitField {
                    id: amount
                    required property int index
                    readonly property string unit: card.amounts[index]?.nameId ?? ""
                    readonly property string problemId: card.amounts[index]?.problemId ?? ""
                    readonly property string title: qsTrId("rules.draft_action") + " " + (index + 1)
                    // Which action it is, by its unit and by what was done to the list.
                    readonly property string subject: unit + (card.listed.changeId ?? "")
                    // The model has the text, also in another language or when it takes no edit.
                    function show() {
                        const held = card.model.draft.amounts?.[index]?.text ?? ""
                        if (text !== held)
                            text = held
                    }
                    width: Math.min(parent.width, 420)
                    name: "rulesAmount" + (index + 1)
                    label: title + " · " + (unit ? qsTrId(unit) : "") + (unit === "page.time" ? " (H:MM:SS)" : "")
                    problem: problemId ? qsTrId(problemId) : ""
                    input.maximumLength: 2147483647
                    readOnly: card.busy || !card.draft.ready || !!card.listed.changeId && card.listed.editable !== index
                    Component.onCompleted: show()
                    // Also drops what could be undone.
                    onSubjectChanged: {
                        wipe()
                        show()
                    }
                    onEdited: card.model.editAmount(index, text)
                    onAccepted: card.enter()
                    onEnabledChanged: card.handOver(input)
                    Connections {
                        target: card.model
                        function onChanged() { amount.show() }
                    }
                    Flow {
                        visible: !!card.draft.list && !card.listed.changeId
                        width: parent.width
                        spacing: 8
                        Repeater {
                            model: ["Unit", "Remove", "Up", "Down"]
                            Tool {
                                required property string modelData
                                trial: card
                                objectName: "rulesAction" + modelData + (amount.index + 1)
                                possible: modelData === "Up" ? amount.index > 0 : modelData !== "Down" || amount.index < card.amounts.length - 1
                                text: qsTrId(({Unit: amount.unit === "page.time" ? "rules.to_points" : "rules.to_time", Remove: "rules.remove_action",
                                               Up: "rules.move_up", Down: "rules.move_down"})[modelData])
                                Accessible.name: amount.title + " · " + text
                                onClicked: card.changeList(() => modelData === "Unit" ? card.model.switchUnit(amount.index)
                                                          : modelData === "Remove" ? card.model.removeAction(amount.index)
                                                          : card.model.moveAction(amount.index, modelData === "Up" ? -1 : 1))
                            }
                        }
                    }
                }
                // Lets go of the focus before it is gone.
                onItemRemoved: (index, item) => item.enabled = false
            }
            Flow {
                visible: !!card.draft.list && !card.listed.changeId
                width: parent.width
                spacing: 8
                Tool {
                    trial: card
                    objectName: "rulesAppendTime"
                    text: qsTrId("rules.append_time")
                    onClicked: card.changeList(() => card.model.appendAction(true))
                }
                Tool {
                    trial: card
                    objectName: "rulesAppendPoints"
                    text: qsTrId("rules.append_points")
                    onClicked: card.changeList(() => card.model.appendAction(false))
                }
            }
            TimeSetupView.Line { id: hint; text: card.draft.triggers ? qsTrId("rules.trigger_hint") : card.draft.conditions ? qsTrId("rules.condition_hint") : "" }
            // What was done to the triggers, with the old number of the one that it was done to.
            TimeSetupView.Line {
                readonly property var done: card.triggered
                text: !done.changeId ? "" : (done.from ? card.triggerOf(done.from, done.fromId) + " · " : "") + qsTrId(done.changeId)
                      + (!done.to ? "" : !done.from || done.from === done.to ? " · " + qsTrId(done.toId) : " \u2192 " + done.to)
                font.weight: Font.Bold
            }
            Repeater {
                model: card.triggered.items?.length ?? 0 // by number, as above
                Column {
                    id: branch
                    required property int index
                    readonly property var entry: card.triggered.items?.[index] ?? ({})
                    readonly property string title: card.triggerOf(index + 1, entry.nameId)
                    readonly property var lines: card.panel.linesOf(entry.condition ?? [])
                    // Until the change: the kinds it can have, and those that its condition prevents.
                    readonly property var choices: card.triggered.changeId ? [] : entry.choices ?? []
                    readonly property var legal: choices.filter(one => !one.fieldId)
                    readonly property var blocked: choices.filter(one => one.fieldId)
                    width: parent.width
                    spacing: 7
                    TimeSetupView.Line { text: branch.title; font.weight: Font.Bold }
                    TimeSetupView.Line { text: branch.entry.offered === false ? qsTrId("rules.trigger_unavailable") : "" }
                    Repeater {
                        model: branch.lines.length
                        TimeSetupView.Line {
                            required property int index
                            text: branch.lines[index]?.text ?? ""
                            leftPadding: 16 * (branch.lines[index]?.step ?? 0)
                        }
                    }
                    Flow {
                        visible: branch.legal.length > 0
                        width: parent.width
                        spacing: 8
                        Repeater {
                            model: branch.legal.length
                            Tool {
                                required property int index
                                readonly property var choice: branch.legal[index] ?? ({nameId: "", kind: ""})
                                trial: card
                                objectName: "rulesTriggerChange" + (branch.index + 1) + choice.kind
                                text: qsTrId("rules.change_trigger") + " · " + qsTrId(choice.nameId)
                                Accessible.name: branch.title + " · " + text
                                onClicked: card.changeList(() => card.model.changeTrigger(branch.index, choice.kind))
                            }
                            onItemRemoved: (index, item) => item.enabled = false
                        }
                    }
                    Repeater {
                        model: branch.blocked.length
                        TimeSetupView.Line {
                            required property int index
                            readonly property var choice: branch.blocked[index] ?? null
                            text: choice ? [choice.nameId, "rules.trigger_field", choice.fieldId].map(id => qsTrId(id)).join(" · ") : ""
                            font.pixelSize: 14
                        }
                    }
                    Flow {
                        visible: !card.triggered.changeId
                        width: parent.width
                        spacing: 8
                        Repeater {
                            model: ["Remove", "Up", "Down"]
                            Tool {
                                required property string modelData
                                readonly property int last: (card.triggered.items?.length ?? 0) - 1
                                trial: card
                                objectName: "rulesTrigger" + modelData + (branch.index + 1)
                                possible: modelData === "Up" ? branch.index > 0 : modelData === "Down" ? branch.index < last : last > 0
                                text: qsTrId(({Remove: "rules.remove_trigger", Up: "rules.move_up", Down: "rules.move_down"})[modelData])
                                Accessible.name: branch.title + " · " + text
                                onClicked: card.changeList(() => modelData === "Remove" ? card.model.removeTrigger(branch.index)
                                                          : card.model.moveTrigger(branch.index, modelData === "Up" ? -1 : 1))
                            }
                        }
                    }
                }
                onItemRemoved: (index, item) => item.enabled = false
            }
            Flow {
                visible: !!card.draft.triggers && !card.triggered.changeId
                width: parent.width
                spacing: 8
                Repeater {
                    model: card.triggered.kinds?.length ?? 0
                    Tool {
                        required property int index
                        readonly property var choice: card.triggered.kinds?.[index] ?? ({nameId: "", kind: ""})
                        trial: card
                        objectName: "rulesTriggerAppend" + choice.kind
                        text: qsTrId("rules.append_trigger") + " · " + qsTrId(choice.nameId)
                        onClicked: card.changeList(() => card.model.appendTrigger(choice.kind))
                    }
                    onItemRemoved: (index, item) => item.enabled = false
                }
            }
            Repeater {
                model: card.draft.conditions ? 1 : 0
                Conditions { trial: card }
                onItemRemoved: (index, item) => item.enabled = false
            }
            Repeater {
                id: fields
                model: card.texts.length // by number, as above
                Words { trial: card }
                onItemRemoved: (index, item) => item.enabled = false
            }
            Repeater {
                id: selection
                model: card.draft.priority ? 1 : 0
                Selection { trial: card }
                onItemRemoved: (index, item) => item.enabled = false
            }
            OrbitButton {
                id: discard
                objectName: "rulesDiscard"
                primary: false
                visible: card.switched
                enabled: card.switched && !card.busy
                text: qsTrId("time.discard")
                onClicked: {
                    card.model.discard()
                    if (card.opener?.enabled)
                        card.opener.forceActiveFocus(Qt.TabFocusReason)
                }
                onEnabledChanged: card.handOver(discard)
            }
            OrbitField {
                id: bits
                width: Math.min(parent.width, 420)
                name: "rulesBits"
                label: qsTrId("guided.bits")
                problem: card.wrong ? qsTrId("guided.bad_bits") : ""
                input.maximumLength: 2147483647
                enabled: card.ready
                readOnly: card.busy || card.switched && !card.draft.ready
                onEdited: {
                    card.model.edit(text)
                    if (text !== card.model.bits) // it takes no edit
                        text = card.model.bits
                }
                onAccepted: card.run()
                onEnabledChanged: card.panel.release(input)
            }
            OrbitButton {
                id: start
                objectName: "rulesRun"
                text: card.switched ? qsTrId("rules.draft_run") : qsTrId("guided.run")
                enabled: card.ready && !card.busy && (!card.switched || !!card.draft.ready) && (!card.draft.first || card.amounts.length > 0)
                         && (!card.draft.triggers || !!card.triggered.changeId) && (!card.draft.conditions || !!card.draft.conditions.form.done)
                onClicked: card.run()
                onEnabledChanged: card.handOver(start)
            }
        }
        Column {
            id: said
            visible: !!card.notice || !!card.saveNotice || !!card.outcome.ties || !!card.outcome.refusal
            width: parent.width
            spacing: 14
            TimeSetupView.Line { text: card.saveNotice ? qsTrId(card.saveNotice) : "" }
            TimeSetupView.Line { text: card.notice ? qsTrId(card.notice) : "" }
            TimeSetupView.Line { visible: !!card.outcome.totals; text: qsTrId("guided.result"); font.bold: true }
            Grid {
                id: figures
                readonly property var totals: card.outcome.totals ?? ({})
                visible: !!card.outcome.totals
                width: parent.width
                columns: 2
                spacing: 12
                Figure { name: qsTrId("guided.bits"); value: figures.totals.bits ?? "" }
                Figure { name: qsTrId("guided.matched"); value: figures.totals.matched ?? "" }
                Figure { name: qsTrId("guided.change"); value: figures.totals.change ?? "" }
                Figure { name: qsTrId("guided.after"); value: figures.totals.after ?? "" }
                Figure { name: qsTrId("guided.score"); value: figures.totals.score ?? "" }
                Figure { name: qsTrId("guided.limited"); value: figures.totals.limited ? qsTrId(figures.totals.limited) : "" }
            }
            Column {
                visible: card.lines.length > 0
                width: parent.width
                spacing: 4
                Repeater {
                    model: card.lines.length // by number, as above
                    TimeSetupView.Line {
                        required property int index
                        text: card.lines[index]?.text ?? ""
                        topPadding: index && card.lines[index]?.bold ? 8 : 0
                        font.weight: card.lines[index]?.bold ? Font.Bold : Font.Normal
                    }
                }
            }
            TimeSetupView.Line { id: effect; text: save.enabled && card.draft.live ? qsTrId("rules.live_notice") : "" }
            OrbitButton {
                id: save
                objectName: "rulesSave"
                visible: enabled
                enabled: !!card.model?.canSave
                text: qsTrId("common.action.save")
                Accessible.description: effect.text
                onClicked: card.model.save()
                onEnabledChanged: card.handOver(save)
            }
        }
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
        TimeSetupView.Line {
            id: status
            visible: !panel.rule && text.length > 0
            text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
            activeFocusOnTab: activeFocus
            Accessible.name: text
            // The page is gone, as after a sign-out.
            onVisibleChanged: {
                if (visible || panel.rule || !activeFocus)
                    return
                focus = false
                panel.abandoned()
            }
            Rectangle {
                anchors { fill: parent; margins: -4 }
                color: "transparent"
                border { width: status.activeFocus ? 2 : 0; color: palette.highlight }
            }
        }
        Column {
            visible: !!panel.rule
            width: parent.width
            spacing: 14
            TimeSetupView.Heading { id: heading; text: panel.titleOf(panel.selected) }
            TimeSetupView.Line { text: panel.rule?.description ?? "" }
            TimeSetupView.Line { text: panel.stateOf(panel.rule); font.weight: Font.Bold }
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
                        font.weight: line?.bold ? Font.Bold : Font.Normal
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
