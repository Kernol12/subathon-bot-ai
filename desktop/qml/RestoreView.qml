// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The page of a restored event that waits for its owner (#1878): what became of the last request, the saved clock as the
// server says it, and Continue behind a question. The window moves the focus on when a button here goes away.
OrbitCard {
    id: panel
    required property var model
    readonly property var facts: model?.facts ?? {}
    readonly property var news: [model?.noticeId, model?.statusId].filter(id => id).map(id => ({word: id}))
    // Changes with what the page says, not with its language or format. Every request takes the facts away first.
    readonly property string said: JSON.stringify([news, !!facts.restored])
    side: 24
    rim: 28

    component Choice: OrbitButton {
        compact: true
        enabled: visible
    }

    Repeater {
        model: panel.news.concat(!panel.facts.restored ? [] : [
            {caption: "restore.restored", text: panel.facts.restored},
            ...(panel.facts.saved ? panel.clock() : [{word: "timer.command.not_started"}]),
            {word: "restore.access"},
            {word: "restore.support"}])
        delegate: ReviewView.Fact {}
    }
    function clock() {
        const pauses = facts.reasons.length ? facts.reasons : ["provider.none"]
        return [{caption: "restore.saved", text: facts.saved},
                {word: "scene.timer.lifecycle." + facts.lifecycle},
                {caption: "rules.countdown_phase", word: "scene.timer.phase." + facts.phase},
                {caption: "rules.main_remaining_ms", text: facts.main},
                {caption: "rules.grace_remaining_ms", text: facts.grace},
                {word: "scene.timer.awaiting_confirmation." + facts.waiting},
                {caption: "restore.pauses", text: pauses.map(id => qsTrId(id)).join("\n")},
                ...(!facts.end ? [{word: "time.none"}] : [
                    {caption: "time.end", text: facts.end},
                    {caption: "rules.hard_end_reached", word: facts.reached ? "provider.yes" : "provider.no"}]),
                {word: "restore.gap"}]
    }

    ReviewView.Line {
        id: question
        visible: !!panel.model?.asking
        width: parent.width
        text: qsTrId("restore.ask")
    }
    // Only the button that sends stands at the right edge, so that no second press at another one hits it.
    Flow {
        visible: !question.visible
        width: parent.width - confirm.width - 20
        spacing: 10
        Choice {
            id: go
            objectName: "restoreGo"
            visible: !!panel.model?.canAsk
            text: qsTrId(panel.facts.saved ? "restore.go" : "confirm.continue")
            onClicked: {
                panel.model.ask()
                cancel.forceActiveFocus(Qt.TabFocusReason)
            }
        }
        Choice {
            objectName: "restoreCheck"
            visible: !!panel.model?.canCheck
            primary: false
            text: qsTrId("restore.check")
            onClicked: panel.model.check()
        }
    }
    Row {
        visible: question.visible
        anchors.right: parent.right
        spacing: 10
        Keys.onEscapePressed: cancel.clicked()
        Choice {
            id: cancel
            objectName: "restoreCancel"
            primary: false
            text: qsTrId("common.action.cancel")
            Accessible.description: question.text
            onClicked: {
                panel.model.dismiss()
                go.forceActiveFocus(Qt.TabFocusReason)
            }
        }
        Choice {
            id: confirm
            objectName: "restoreConfirm"
            text: qsTrId("confirm.continue")
            Accessible.description: question.text
            onClicked: panel.model.confirm()
        }
    }
}
