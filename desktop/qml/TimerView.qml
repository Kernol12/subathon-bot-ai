// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The countdown on its dial, inside the card of the page Timer. Everything longer stands below:
// the time debt that is left (#2069), pause reasons and start blockers before the actions, their outcome
// after them, and at the end the form that adds or removes time by hand (#1600), if the server offers that.
Column {
    id: panel
    objectName: "timerPanel"
    property var blockerIds: []
    property var facts: ({}) // of the guided setup, empty without a present read
    property string twitchHint: "" // what a Start now means for Twitch
    required property var model
    property var login
    property bool signedIn: true
    // What the dial shows, from two reads after the first Start. phaseId announces every change of
    // the timer, and is empty before the Start and without a present read.
    readonly property int sweep: facts.start === "guided.done" && model?.phaseId ? model.sweepOf(facts.maximumMs) : -1
    required property bool dark
    required property color warn
    property real dialSize: 460
    readonly property real zoom: dialSize / 460
    width: 500
    spacing: 10

    readonly property bool offered: !!model?.correctionOffered
    readonly property int outcome: model?.correctionState ?? TimerViewModel.None
    readonly property bool asking: outcome === TimerViewModel.Question
    readonly property bool sending: outcome === TimerViewModel.Sending
    readonly property bool unconfirmed: outcome === TimerViewModel.Unconfirmed
    readonly property string messageId: model?.correctionMessageId ?? ""
    // The amounts of the model in their order. As one text, since it gives them anew with every change.
    readonly property string figures: JSON.stringify([
        {name: "requested", caption: "rules.requested"}, {name: "main", caption: "timer.correction.change"},
        {name: "repaid", caption: "review.repaid"}, {name: "added", caption: "timer.correction.debt_added"},
        {name: "limited", caption: "guided.limited"}, {name: "unapplied", caption: "timer.correction.unapplied"}
    ].map(row => ({caption: row.caption, text: model?.correctionAmounts[row.name] ?? ""})).filter(row => row.text))
    // What is asked, as the description of each answer.
    readonly property string question: qsTrId("timer.correction.ask") + " " + qsTrId("rules.requested") + ": "
                                       + (model?.correctionAmounts.requested ?? "")
    readonly property string news: outcome + messageId
    // The last item with the focus in the form went away.
    signal abandoned()
    // `item` says something new about the change.
    signal announced(Item item)

    // What was typed is wiped with a clear or an unclear end of the change and with the sign-in, also while
    // another page is open. After a refusal nothing was changed, and it stays.
    onOutcomeChanged: if ([TimerViewModel.Recorded, TimerViewModel.Unconfirmed].includes(outcome)) wipe()
    onSignedInChanged: if (!signedIn) { parked = null; wipe() }
    onNewsChanged: announced(outcome === TimerViewModel.Question ? answers : result)
    function wipe() {
        duration.wipe()
        reason.wipe()
    }
    // After Start, Pause, Resume or Retry: where its pressed button left the focus. The return ends as soon
    // as another visible item takes it. An empty focus, as in an inactive window, ends nothing.
    property Item parked: null
    readonly property Item holder: panel.Window.activeFocusItem
    onHolderChanged: if (holder?.visible && holder !== parked) parked = null
    readonly property bool busy: !!model?.busy
    onBusyChanged: if (!busy) Qt.callLater(resume)
    onVisibleChanged: if (!visible) parked = null
    function command(button, send) {
        const focused = button.activeFocus
        send()
        parked = focused && busy ? holder : null
    }
    // The first usable action takes the focus, unless the return has ended.
    function resume() {
        if (busy || !parked)
            return
        parked = null
        if (visible && signedIn)
            [startAction, pauseAction, resumeAction, retryAction]
                .find(item => item.visible && item.enabled)?.forceActiveFocus(Qt.TabFocusReason)
    }
    // As in the menu: hiding alone leaves `control` the focus and the keys.
    function release(control) {
        if (!control.enabled && control.focus) {
            control.focus = false
            abandoned()
        }
    }
    function submit(opener) {
        // Lets go first, since a focus that is passed on comes later than that of the question.
        opener.focus = false
        opener === remove ? model.removeTime(duration.text, reason.text) : model.addTime(duration.text, reason.text)
        if (asking)
            cancel.forceActiveFocus(Qt.TabFocusReason)
        else if (duration.problem || reason.problem)
            (duration.problem ? duration : reason).focusInput()
        else
            abandoned()
    }

    // Set by an answer. After a refusal Add time stands where the answers were, and the entry is still there. It stays
    // switched off until changes have been possible again for the time of a double click without a break.
    property bool answered: false
    Timer {
        interval: Application.styleHints.mouseDoubleClickInterval
        running: panel.answered && !panel.asking && !!panel.model?.canCorrect
        onTriggered: panel.answered = false
    }

    component Line: Label {
        width: parent.width
        Accessible.name: text
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 16
    }
    component Notes: Column {
        width: panel.width
        spacing: 6
    }
    component Figure: Column {
        required property var modelData
        width: panel.width
        spacing: 2
        Line { text: qsTrId(modelData.caption); font.pixelSize: 14; color: palette.placeholderText }
        Line { text: modelData.text; font.weight: Font.Bold }
    }
    component Entry: OrbitField {
        width: panel.width
        enabled: panel.offered
        readOnly: panel.asking || panel.sending
        onEnabledChanged: panel.release(input)
    }
    component Half: OrbitButton {
        id: half
        width: (panel.width - 10) / 2
        compact: true
        primary: false
        onEnabledChanged: panel.release(half)
    }
    // One of the two that remove the time at once.
    component Answer: Half {
        required property int policy
        visible: panel.asking
        enabled: panel.asking && !!panel.model?.canCorrect
        Accessible.description: panel.question + " " + debt.text
        onClicked: {
            panel.answered = true
            panel.model.confirmRemoval(policy)
        }
    }
    component Action: OrbitButton {
        id: action
        property bool pauses: false
        readonly property real room: width - contentItem.implicitWidth - 22
        compact: true
        width: (panel.width - 2 * 6) / 3
        horizontalPadding: 10
        leftPadding: mark.visible ? 32 : 10
        // A small play or pause mark where the text leaves room for it.
        Canvas {
            id: mark
            readonly property color ink: action.contentItem.color
            x: action.room / 2
            y: (action.height - height) / 2
            width: 12
            height: 14
            visible: action.room >= 20
            Accessible.ignored: true
            renderTarget: Canvas.Image
            onInkChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.fillStyle = ink
                if (action.pauses) {
                    ctx.fillRect(0, 0, 4, 14)
                    ctx.fillRect(8, 0, 4, 14)
                    return
                }
                ctx.moveTo(0, 0)
                ctx.lineTo(12, 7)
                ctx.lineTo(0, 14)
                ctx.fill()
            }
        }
    }

    Item {
        anchors.horizontalCenter: parent.horizontalCenter
        width: panel.dialSize
        height: panel.dialSize
        OrbitDial {
            objectName: "timerDial"
            anchors.fill: parent
            dark: panel.dark
            sweep: panel.sweep
        }
        // Narrow enough for the round face at every size; a long status wraps.
        Column {
            anchors.centerIn: parent
            width: panel.dialSize * 0.68
            spacing: 4
            Line {
                visible: text.length > 0 && panel.model?.statusId !== "timer.status.grace"
                text: panel.model?.phaseId ? qsTrId(panel.model.phaseId) : ""
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 13
                font.weight: Font.Bold
                color: palette.placeholderText
            }
            Label {
                id: time
                objectName: "timerCountdown"
                anchors.horizontalCenter: parent.horizontalCenter
                text: panel.model?.countdownText ?? ""
                visible: text.length > 0
                font.bold: true
                font.pixelSize: Math.floor(70 * panel.zoom * Math.min(1, 300 / Math.max(1, full.advanceWidth)))
                font.letterSpacing: -2 * panel.zoom
                TextMetrics {
                    id: full
                    text: time.text
                    font.family: time.font.family
                    font.bold: true
                    font.pixelSize: 70
                    font.letterSpacing: -2
                }
            }
            Line {
                objectName: "timerStatus"
                anchors.horizontalCenter: parent.horizontalCenter
                width: panel.dialSize * 0.55
                text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: !time.visible ? 24 : panel.zoom < 0.8 ? 15 : 18
                font.weight: Font.Bold
                color: panel.model?.statusId === "timer.status.running" ? palette.link
                     : panel.model?.statusId === "timer.status.paused" ? panel.warn : palette.windowText
            }
            // Not in the grace period, when the digits show another time.
            Line {
                objectName: "timerMaximum"
                anchors.horizontalCenter: parent.horizontalCenter
                width: panel.dialSize * 0.55
                visible: text.length > 0
                text: panel.sweep >= 0 && panel.model?.phaseId === "timer.phase.main"
                      ? qsTrId("timer.maximum").replace("{duration}", panel.facts.maximum.replace(/^(\d+:\d\d):00$/, "$1")) : ""
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 13
                color: palette.placeholderText
                Accessible.name: text
            }
        }
    }
    // Only words that differ change it, so a screen reader hears nothing of a read that says the same.
    Line {
        objectName: "timerDebt"
        readonly property var owed: panel.model?.debt ?? ({})
        visible: text.length > 0
        text: owed.unknown ? qsTrId("timer.debt.unknown") : !owed.duration ? ""
              : qsTrId("timer.debt.amount").replace("{duration}", owed.duration)
                + (owed.finished ? "" : " " + qsTrId("timer.correction.debt_first"))
    }
    Notes {
        visible: (panel.model?.reasonIds.length ?? 0) + panel.blockerIds.length > 0
        Repeater {
            model: panel.model?.reasonIds ?? []
            Line { required property string modelData; text: qsTrId(modelData) }
        }
        Repeater {
            model: panel.blockerIds
            Line {
                required property string modelData
                required property int index
                font.bold: index === 0
                text: qsTrId(modelData)
            }
        }
    }
    Line {
        objectName: "timerTwitchHint"
        visible: text.length > 0
        text: panel.twitchHint
        Accessible.name: text
    }
    Row {
        spacing: 6
        Action {
            id: startAction
            objectName: "timerStart"
            text: qsTrId("timer.action.start")
            enabled: !!panel.model?.canStart
            onClicked: panel.command(this, () => panel.model.start())
        }
        Action {
            id: pauseAction
            pauses: true
            objectName: "timerPause"
            text: qsTrId("timer.action.pause")
            enabled: !!panel.model?.canPause
            onClicked: panel.command(this, () => panel.model.pause())
        }
        Action {
            id: resumeAction
            objectName: "timerResume"
            text: qsTrId("timer.action.resume")
            enabled: !!panel.model?.canResume
            onClicked: panel.command(this, () => panel.model.resume())
        }
    }
    OrbitButton {
        id: retryAction
        objectName: "timerRetry"
        width: panel.width
        text: qsTrId("timer.action.retry")
        visible: enabled
        enabled: !!panel.model?.canRetry
        onClicked: panel.command(this, () => panel.model.retry())
    }
    Notes {
        visible: !!panel.model?.commandMessageId || !!panel.model?.readErrorId
        Line {
            objectName: "timerMessage"
            text: panel.model?.commandMessageId ? qsTrId(panel.model.commandMessageId) : ""
            visible: text.length > 0
        }
        Line {
            text: panel.model?.readErrorId ? qsTrId(panel.model.readErrorId) : ""
            visible: text.length > 0
            color: palette.linkVisited
        }
    }
    Column {
        objectName: "timerCorrection"
        visible: panel.offered || panel.unconfirmed
        width: panel.width
        topPadding: 10
        spacing: 10
        Keys.onEscapePressed: event => panel.asking ? cancel.clicked() : event.accepted = false
        Connections {
            target: panel.login
            function onRenewed() { panel.wipe() }
        }
        Notes {
            visible: panel.offered
            Entry {
                id: duration
                name: "correctionDuration"
                label: qsTrId("timer.correction.duration")
                problem: panel.outcome === TimerViewModel.NotPositive ? qsTrId("timer.correction.not_positive")
                       : panel.outcome === TimerViewModel.Invalid && !reason.wrong ? qsTrId(panel.messageId) : ""
            }
            Line { visible: text !== duration.problem; text: qsTrId("time.grace_format"); font.pixelSize: 14 }
            Entry {
                id: reason
                readonly property bool wrong: panel.messageId === "review.reason_invalid"
                name: "correctionReason"
                label: qsTrId("timer.correction.reason")
                problem: wrong ? qsTrId(panel.messageId) : ""
            }
            Line { objectName: "correctionNotice"; text: qsTrId("timer.correction.reason_kept"); font.pixelSize: 14 }
        }
        Column {
            id: answers
            visible: panel.offered
            width: panel.width
            spacing: 10
            Row {
                spacing: 10
                Half {
                    objectName: "correctionAdd"
                    enabled: !!panel.model?.canCorrect && !panel.asking && !panel.answered
                    text: qsTrId("timer.correction.add")
                    onClicked: panel.submit(this)
                }
                Half {
                    id: remove
                    objectName: "correctionRemove"
                    visible: !panel.asking
                    enabled: !!panel.model?.canCorrect && !panel.asking
                    text: qsTrId("timer.correction.remove")
                    onClicked: panel.submit(this)
                }
                // In the place of the button that asked, and the two answers only at its left: no second
                // click there ever removes time, wherever the page scrolls.
                Half {
                    id: cancel
                    objectName: "correctionCancel"
                    visible: panel.asking
                    enabled: panel.asking
                    text: qsTrId("common.action.cancel")
                    Accessible.description: panel.question
                    onClicked: {
                        cancel.focus = false
                        panel.model.cancelRemoval()
                        remove.enabled ? remove.forceActiveFocus(Qt.TabFocusReason) : panel.abandoned()
                    }
                }
            }
            Repeater { model: panel.asking ? JSON.parse(panel.figures) : []; Figure {} }
            Line { objectName: "correctionQuestion"; visible: panel.asking; text: qsTrId("timer.correction.ask") }
            Answer { objectName: "correctionStop"; policy: TimerViewModel.StopAtZero; text: qsTrId("timer.correction.stop") }
            Answer { objectName: "correctionCarry"; policy: TimerViewModel.CarryTimeDebt; text: qsTrId("timer.correction.carry") }
            Line { id: debt; visible: panel.asking; text: qsTrId("timer.correction.debt_first"); font.pixelSize: 14 }
        }
        Notes {
            id: result
            readonly property bool recorded: panel.outcome === TimerViewModel.Recorded
            visible: panel.sending || recorded || panel.unconfirmed
                     || [TimerViewModel.Conflict, TimerViewModel.Refused].includes(panel.outcome)
            Line {
                visible: text.length > 0
                text: panel.sending ? qsTrId("overlay.running") : result.recorded ? qsTrId("timer.correction.recorded")
                    : panel.outcome === TimerViewModel.Conflict ? qsTrId("timer.correction.conflict")
                    : panel.messageId ? qsTrId(panel.messageId) : ""
                color: panel.sending ? palette.windowText : result.recorded ? palette.link : palette.linkVisited
            }
            Repeater { model: result.recorded || panel.unconfirmed ? JSON.parse(panel.figures) : []; Figure {} }
            Line {
                id: warning
                objectName: "correctionWarning"
                visible: panel.unconfirmed
                text: qsTrId("timer.correction.unconfirmed")
                color: palette.linkVisited
            }
            OrbitButton {
                id: again
                objectName: "correctionRetry"
                width: panel.width
                visible: panel.unconfirmed
                enabled: visible && !!panel.model?.canRetryCorrection
                text: qsTrId("timer.action.retry")
                Accessible.description: warning.text
                onEnabledChanged: panel.release(again)
                onClicked: panel.model.retryCorrection()
            }
        }
    }
}
