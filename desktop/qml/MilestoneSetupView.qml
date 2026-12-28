// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The saved milestones of the next Start, and at their right the chosen one with the owner's draft of
// it. Beside the progress nothing of this is left but that the settings are fixed, and a draft.
Column {
    id: panel
    objectName: "targetsPage"
    // MilestoneSetupModel.
    required property var model
    // Whether the page has the progress.
    required property bool live
    readonly property var draft: model?.draft ?? {}
    readonly property bool drafting: !!draft.kind
    readonly property bool typing: drafting && draft.kind !== "remove" && !draft.compared
    readonly property var facts: live && !drafting ? {} : model?.display ?? {}
    readonly property int chosen: list.count > 0 ? model.selected : -1
    readonly property int subject: draft.index >= 0 ? draft.index : chosen
    // The last item with the focus on the page went away.
    signal abandoned()
    // `item` says something new about the draft.
    signal announced(Item item)
    spacing: 12

    // Wiping also drops what could be undone.
    onDraftingChanged: {
        points.wipe()
        title.wipe()
        points.text = draft.points ?? ""
        title.text = draft.name ?? ""
    }
    // As one text, since the model gives its lists anew with every read.
    readonly property string outcome: (model?.messageIds ?? []).join(" ")
    onOutcomeChanged: if (outcome) announced(notice)
    // What has waited for an answer at the notice goes on from there.
    readonly property string phase: [draft.matching, draft.compared, draft.saving, chosen >= 0, model?.canEdit].join()
    onPhaseChanged: if (notice.activeFocus) Qt.callLater(takeFocus)

    // Gives the focus to what comes next in the draft, or after it.
    function takeFocus() {
        if (!visible || !drafting && !outcome && chosen < 0 && !add.enabled)
            return false
        if (draft.field)
            (draft.field === title.name ? title : points).focusInput()
        else if (drafting)
            (save.enabled ? save : draft.matching || draft.compared ? discard : notice).forceActiveFocus(Qt.TabFocusReason)
        else if (chosen >= 0)
            list.hold(chosen)
        else
            (add.enabled ? add : notice).forceActiveFocus(Qt.TabFocusReason)
        return true
    }
    // As in the menu: hiding alone leaves `control` the focus and the keys.
    function release(control) {
        if (!control.enabled && control.focus) {
            control.focus = false
            abandoned()
        }
    }
    function send() {
        model.save()
        if (draft.field || draft.saving)
            takeFocus()
    }

    // Begins a draft and goes to its first input, or to Discard.
    component Begin: OrbitButton {
        id: button
        required property string kind
        compact: true
        primary: false
        visible: panel.chosen >= 0
        enabled: visible && !!panel.model?.canEdit
        onEnabledChanged: panel.release(button)
        onClicked: {
            focus = false // first, since a focus that is passed on comes later than the input's
            panel.model[kind]()
            if (panel.drafting)
                (panel.typing ? points.input : discard).forceActiveFocus(Qt.TabFocusReason)
            else
                panel.abandoned()
        }
    }
    component Entry: OrbitField {
        width: parent.width
        visible: panel.typing
        enabled: panel.typing
        readOnly: !panel.draft.matching
        problem: panel.draft.field === name ? qsTrId(panel.draft.problem) : ""
        onEnabledChanged: panel.release(input)
        onEdited: panel.model.change(points.text, title.text)
        onAccepted: panel.send()
    }
    component Hint: TimeSetupView.Line { font.pixelSize: 14 }

    OrbitCard {
        visible: !!panel.model?.stateId
        width: parent.width
        slim: true
        TimeSetupView.Line { text: panel.model?.stateId ? qsTrId(panel.model.stateId) : "" }
    }
    Row {
        visible: !panel.live || panel.drafting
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
            // Also has the focus while there is nothing else to go to.
            TimeSetupView.Line {
                id: notice
                text: [panel.model?.statusId, ...(panel.model?.messageIds ?? [])].filter(id => id).map(id => qsTrId(id)).join("\n")
                activeFocusOnTab: activeFocus
                Accessible.name: text
                Rectangle {
                    anchors { fill: parent; margins: -4 }
                    color: "transparent"
                    border { width: notice.activeFocus ? 2 : 0; color: palette.highlight }
                }
            }
            TimeSetupView.Line { text: list.nameOf(panel.subject); font.weight: Font.DemiBold }
            TimeSetupView.Fact { visible: panel.subject >= 0; name: qsTrId("rules.points"); value: panel.facts.targets?.[panel.subject] ?? "" }
            Flow {
                visible: !!panel.model?.canEdit
                width: parent.width
                spacing: 10
                Begin { objectName: "milestoneEdit"; kind: "edit"; text: qsTrId("milestone.edit") }
                Begin { objectName: "milestoneRemove"; kind: "remove"; text: qsTrId("milestone.remove") }
                Begin { id: add; objectName: "milestoneAdd"; kind: "add"; visible: true; enabled: !!panel.model?.canAdd; text: qsTrId("milestone.add") }
            }

            TimeSetupView.Line { visible: panel.drafting; text: qsTrId("time.draft"); font.bold: true }
            Entry { id: points; name: "milestonePoints"; label: qsTrId("rules.points") }
            Hint { visible: panel.typing; text: qsTrId("milestone.points_hint") }
            Entry { id: title; name: "milestoneName"; label: qsTrId("rules.name") }
            Hint { visible: panel.typing; text: qsTrId("milestone.name_hint") }
            TimeSetupView.Line { visible: panel.drafting && !panel.typing && text.length > 0; text: panel.draft.name || (panel.draft.compared ? "" : list.nameOf(panel.draft.index ?? -1)); font.weight: Font.DemiBold }
            TimeSetupView.Fact { visible: panel.drafting && !panel.typing; name: qsTrId("rules.points"); value: panel.draft.points ?? "" }
            Hint { visible: panel.draft.kind === "remove" && !panel.draft.compared; text: qsTrId("milestone.remove_hint") }
            Flow {
                visible: panel.drafting && !panel.draft.saving
                width: parent.width
                spacing: 10
                OrbitButton {
                    id: save
                    objectName: "milestoneSave"
                    visible: !!panel.draft.matching
                    enabled: !!panel.draft.canSave
                    text: qsTrId("common.action.save")
                    onEnabledChanged: panel.release(save)
                    onClicked: panel.send()
                }
                OrbitButton {
                    id: discard
                    objectName: "milestoneDiscard"
                    primary: false
                    enabled: panel.drafting && !panel.draft.saving
                    text: qsTrId("time.discard")
                    onEnabledChanged: panel.release(discard)
                    onClicked: panel.model.discard()
                }
            }
        }
    }
    OrbitCard {
        visible: !panel.live && panel.model?.stateId === "time.locked"
        width: parent.width
        slim: true
        TimeSetupView.Line { text: qsTrId("milestone.notice"); font.pixelSize: 14 }
    }
}
