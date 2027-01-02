// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// One page of the held support, a card for each contribution. Names are plain text of their own,
// apart from the words of this program. An automatic credit that was cut off can be resumed, an
// acceptance that was cut off can be ended, and for the rest a card can be opened that calculates
// what an acceptance would credit now, for a tip without a value at a rate that is chosen or typed
// there, and accepts it with a reason. A second button opens the same card to reject the support, also
// with a reason. A decision without a clear answer locks every other write until its retry has one,
// and an open card locks that retry. Instead of a card up to five can be selected for one preview,
// which shows below each of them what the server says. What is ready there is confirmed by one button
// below the cards, with a reason for each side. A report then says of each what became of it.
Column {
    id: panel
    objectName: "reviewPanel"
    required property var model
    // Why every other write waits for the retry of an unclear decision, or empty.
    readonly property string unsure: panel.model?.unconfirmed ? qsTrId(panel.model.result[0].word) : ""
    // A button went away or is locked and had the focus.
    signal abandoned()
    // Another page is shown, or none.
    signal turned()
    readonly property bool selecting: !!panel.model?.many
    spacing: 14
    Keys.onEscapePressed: event => {
        event.accepted = panel.selecting
        if (!panel.selecting)
            return
        shut.forceActiveFocus() // first, so that no button goes away with the focus
        shut.clicked()
    }

    // For the names of a control or a part: a place, a side and these lines in one text.
    function spoken(at, side, lines) {
        const parts = lines.map(each => (each.caption ? qsTrId(each.caption) + " " : "") + (each.word ? qsTrId(each.word) : each.text))
        return (at + 1) + ". " + qsTrId("review." + side) + ": " + parts.join(", ")
    }

    Connections {
        target: panel.model
        enabled: panel.visible
        // A card of the report that has the focus stays in sight, also while another window is in front.
        function onChanged() {
            for (let i = 0; i < steps.count; ++i) {
                const step = steps.itemAt(i)
                if (step?.focus && (step.activeFocus || !step.Window.active))
                    return
            }
            panel.turned()
        }
    }
    component Line: Label {
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 16
        Accessible.name: text
    }
    component Fact: Row {
        id: line
        required property var modelData
        width: parent.width
        spacing: 12
        Line {
            id: caption
            visible: text.length > 0
            width: parent.width * 0.35
            text: line.modelData.caption ? qsTrId(line.modelData.caption) : ""
            color: palette.placeholderText
        }
        Line {
            width: parent.width - (caption.visible ? caption.width + parent.spacing : 0)
            text: line.modelData.word ? qsTrId(line.modelData.word) : line.modelData.text
        }
    }
    component Choice: OrbitButton {
        compact: true
        primary: false
        onEnabledChanged: {
            if (!enabled && focus) {
                focus = false
                panel.abandoned()
            }
        }
    }
    // One of a card. It goes away with its question or with the whole card.
    component Answer: OrbitButton {
        compact: true
        primary: false
    }
    // One that waits for the retry of an unclear decision, which the top of the page explains.
    component Write: Answer {
        enabled: !panel.model?.unconfirmed
        Accessible.description: panel.unsure
    }
    // What the owner can allow for the tip of the open card or of a selected one.
    component Check: OrbitButton {
        id: check
        required property string word
        required property Item host
        readonly property var choice: host.choices.find(each => each.word === word)
        visible: !!choice
        width: host.strip
        compact: true
        checkable: true
        checked: !!choice?.on
        enabled: host.editable
        text: qsTrId(word).replace("{currency}", () => choice?.currency ?? "")
        Accessible.role: Accessible.CheckBox
        contentItem: Row {
            spacing: 10
            Rectangle {
                id: box
                width: 18
                height: 18
                radius: 3
                color: "transparent"
                border.width: 2
                border.color: name.color
                Rectangle { visible: check.checked; anchors.fill: parent; anchors.margins: 4; color: name.color }
            }
            Line {
                id: name
                width: parent.width - box.width - parent.spacing
                text: check.text
                font.pixelSize: 14
                font.bold: true
                color: check.enabled && check.checked ? palette.buttonText : palette.placeholderText
            }
        }
        onClicked: panel.selecting ? panel.model.choose(word, host.index) : panel.model.choose(word)
    }

    Flow {
        width: parent.width
        spacing: 10
        Choice {
            objectName: "reviewRefresh"
            text: qsTrId("review.refresh")
            enabled: !!panel.model?.canRefresh
            onClicked: panel.model.refresh()
        }
        Choice {
            objectName: "reviewNext"
            text: qsTrId("review.next")
            visible: !!panel.model?.canNext
            enabled: visible && !!panel.model?.canRefresh
            onClicked: panel.model.next()
        }
        // This one and Close take the place of each other, so they hand over the focus themselves.
        Choice {
            id: many
            objectName: "reviewMany"
            visible: !!panel.model?.canMany
            enabled: visible && !!panel.model?.canRefresh && !panel.model.unconfirmed
            Accessible.description: panel.unsure
            text: qsTrId("review.many")
            onClicked: {
                focus = false
                panel.model.startMany()
                shut.forceActiveFocus(Qt.TabFocusReason)
            }
        }
    }
    Line {
        width: parent.width
        visible: text.length > 0
        text: panel.model?.noticeId ? qsTrId(panel.model.noticeId) : ""
    }
    Repeater {
        model: panel.model?.result ?? []
        delegate: Fact {}
    }
    // A click on the open card can make the page shorter and bring this button under the pointer.
    // It is locked until the card is closed, so that a second click never sends the kept decision. The
    // text beside it says so.
    Row {
        visible: !!panel.model?.unconfirmed
        spacing: 10
        Choice {
            id: retry
            objectName: "reviewRetry"
            enabled: visible && !!panel.model?.canRetry && !locked.visible
            text: qsTrId(panel.model?.retryId ?? "review.retry_accept")
            Accessible.description: locked.visible ? locked.text : ""
            onClicked: {
                steps.itemAt(0)?.forceActiveFocus(Qt.TabFocusReason) // It is locked until the answer.
                panel.model.retry()
            }
        }
        Line {
            id: locked
            visible: !!panel.model?.unconfirmed && panel.model.previewed !== -1
            width: panel.width - retry.width - parent.spacing
            anchors.verticalCenter: parent.verticalCenter
            text: qsTrId("review.retry_locked")
        }
    }
    // The report of a confirmation. While its decisions are on their way nothing else on the page takes
    // the focus, and here a second press does nothing.
    Repeater {
        id: steps
        model: panel.model?.report.length ?? 0
        onItemRemoved: (index, step) => {
            if (step.focus)
                panel.abandoned()
        }
        OrbitCard {
            id: step
            required property int index
            readonly property var row: panel.model?.report[index]
            objectName: "reviewStep" + index
            width: panel.width
            slim: true
            activeFocusOnTab: true
            border.width: activeFocus ? 2 : 1
            border.color: activeFocus ? palette.highlight : palette.midlight
            Accessible.role: Accessible.StaticText
            Accessible.focusable: true
            Accessible.name: row ? panel.spoken(index, row.side, row.lines) : ""
            Line {
                width: parent.width
                text: step.row ? (step.index + 1) + ". " + qsTrId("review." + step.row.side) : ""
                font.bold: true
            }
            Repeater {
                model: step.row?.lines ?? []
                delegate: Fact {}
            }
        }
    }
    Line {
        width: parent.width
        visible: !!panel.model?.previewAgain
        text: qsTrId("review.again")
    }
    Line {
        width: parent.width
        visible: text.length > 0
        text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
    }
    Line {
        width: parent.width
        visible: panel.selecting
        text: qsTrId("review.many_hint")
    }
    Flow {
        width: parent.width
        visible: panel.selecting
        spacing: 10
        Choice {
            id: selection
            objectName: "reviewSelection"
            primary: true
            enabled: visible && !!panel.model?.canPreviewMany
            text: qsTrId("review.preview_selection")
            onClicked: {
                shut.forceActiveFocus(Qt.TabFocusReason) // It is locked until the answer.
                panel.model.previewMany()
            }
        }
        Choice {
            id: shut
            objectName: "reviewManyClose"
            enabled: visible
            text: qsTrId("common.action.close")
            onClicked: {
                focus = false
                panel.model.closePreview()
                many.forceActiveFocus(Qt.TabFocusReason)
            }
        }
    }
    Repeater {
        model: panel.selecting ? panel.model.detail : []
        delegate: Fact {}
    }
    Repeater {
        model: panel.model?.rows ?? []
        onItemRemoved: (index, card) => {
            if (card.focused)
                panel.abandoned()
        }
        OrbitCard {
            id: card
            required property var modelData
            required property int index
            readonly property bool resumable: !!panel.model?.resumable.includes(index)
            readonly property bool releasable: !!panel.model?.releasable.includes(index)
            readonly property bool asking: panel.model?.asked === index
            readonly property bool previewing: panel.model?.previewed === index
            readonly property bool rejecting: previewing && panel.model.rejecting
            // In a selection every card has its own side, choices and rate, and its number in the names.
            readonly property var pick: panel.selecting ? panel.model.picks[index] : undefined
            readonly property string tail: panel.selecting ? index : ""
            readonly property var choices: pick?.choices ?? (previewing ? panel.model.choices : [])
            readonly property bool editable: pick?.open ?? !!panel.model?.canChoose
            // The reason can be read as long as it is kept, and typed on a ready preview.
            readonly property bool reasoned: previewing && (panel.model.canReason || panel.model.reason.length > 0)
            // The left part of the open card holds what opens, chooses or is typed. Accept and Reject share a
            // part between that and the two buttons at the right edge, so that no other click ever hits them.
            readonly property real middle: Math.max(accept.implicitWidth, reject.implicitWidth)
            readonly property real opener: Math.max(preview.width, rejection.width)
            readonly property real strip: Math.max(opener, Math.floor(sheet.width - middle - buttons.both - 20))
            readonly property bool focused: [confirm, cancel, resume, pickAccept, pickReject, unpick, preview, rejection, paused, reported, recorded, direct, inverse, rate.input, reason.input, accept, reject, calculate, close].some(part => part.focus)
            width: panel.width
            slim: true
            // After this card opened: first its end, so that all of it comes into view, then this part.
            function enter(stop) {
                for (const part of [openers, buttons, sheet, card])
                    part.forceLayout()
                for (const part of [close, stop])
                    part.forceActiveFocus(Qt.TabFocusReason)
            }
            Repeater {
                model: card.modelData
                delegate: Fact {}
            }
            Line {
                width: parent.width
                visible: card.asking
                text: qsTrId(card.releasable ? "review.end_question" : "review.resume_question")
            }
            Flow {
                width: parent.width
                visible: !panel.selecting && (card.resumable || card.releasable)
                spacing: 10
                // The confirming button stands far from the one that asked, so that a second press
                // at the same point never confirms.
                layoutDirection: card.asking ? Qt.RightToLeft : Qt.LeftToRight
                Keys.onEscapePressed: cancel.clicked()
                Answer {
                    id: confirm
                    objectName: visible ? "reviewConfirm" : ""
                    visible: card.asking
                    primary: true
                    text: resume.text
                    onClicked: panel.model.confirm()
                }
                Answer {
                    id: cancel
                    objectName: visible ? "reviewCancel" : ""
                    visible: card.asking
                    text: qsTrId("common.action.cancel")
                    onClicked: {
                        panel.model.dismiss()
                        resume.forceActiveFocus(Qt.TabFocusReason)
                    }
                }
                Write {
                    id: resume
                    objectName: (card.releasable ? "reviewEnd" : "reviewResume") + card.index
                    visible: !card.asking
                    text: qsTrId(card.releasable ? "review.end_attempt" : "review.resume")
                    onClicked: {
                        card.releasable ? panel.model.askRelease(card.index) : panel.model.ask(card.index)
                        cancel.forceActiveFocus(Qt.TabFocusReason)
                    }
                }
            }
            Column {
                id: sheet
                width: parent.width
                visible: !!panel.model?.previewable.includes(card.index)
                spacing: 14
                Keys.onEscapePressed: event => card.previewing ? close.clicked() : event.accepted = false
                Flow {
                    width: parent.width
                    visible: panel.selecting
                    spacing: 10
                    Answer {
                        id: pickAccept
                        objectName: "reviewPickAccept" + card.index
                        primary: card.pick?.side === "accept"
                        enabled: !!card.pick?.open
                        text: qsTrId("review.pick_accept")
                        onClicked: panel.model.pick(card.index, false)
                    }
                    Answer {
                        id: pickReject
                        objectName: "reviewPickReject" + card.index
                        primary: card.pick?.side === "reject"
                        enabled: !!card.pick?.open
                        text: qsTrId("review.pick_reject")
                        onClicked: panel.model.pick(card.index, true)
                    }
                    Answer {
                        id: unpick
                        objectName: "reviewUnpick" + card.index
                        visible: !!card.pick?.side
                        enabled: !!panel.model?.canRefresh
                        text: qsTrId("review.unpick")
                        onClicked: {
                            panel.model.unpick(card.index)
                            const next = pickAccept.enabled ? pickAccept : shut
                            next.forceActiveFocus(Qt.TabFocusReason)
                        }
                    }
                }
                Line {
                    width: parent.width
                    visible: !!card.pick?.side
                    text: card.pick?.side ? qsTrId("review." + card.pick.side) : ""
                    font.bold: true
                }
                Check {
                    id: paused
                    objectName: visible ? "reviewPaused" + card.tail : ""
                    host: card
                    word: "review.count_paused"
                }
                Check {
                    id: reported
                    objectName: visible ? "reviewReported" + card.tail : ""
                    host: card
                    word: "review.count_reported"
                }
                Check {
                    id: recorded
                    objectName: visible ? "reviewRecorded" + card.tail : ""
                    host: card
                    word: "review.recorded"
                }
                // A rate field appears only after a press on a direction. That press also empties its history, so that
                // Undo never brings back a rate of the other direction or of an earlier card.
                Check {
                    id: direct
                    objectName: visible ? "reviewDirect" + card.tail : ""
                    host: card
                    word: "review.direct"
                    onClicked: rate.wipe()
                }
                Check {
                    id: inverse
                    objectName: visible ? "reviewInverse" + card.tail : ""
                    host: card
                    word: "review.inverse"
                    onClicked: rate.wipe()
                }
                OrbitField {
                    id: rate
                    name: visible ? "reviewRate" + card.tail : ""
                    visible: card.pick?.manual ?? (card.previewing && panel.model.manual)
                    width: card.strip
                    label: qsTrId("review.rate_input")
                    readOnly: !card.editable
                    problem: card.pick?.badRate ?? panel.model?.badRate ? qsTrId("review.rate_invalid") : ""
                    onEdited: panel.selecting ? panel.model.setRate(text, card.index) : panel.model.rate = text
                    Connections {
                        target: panel.model
                        function onCardChanged() { rate.text = panel.model.many ? panel.model.picks[card.index]?.rate ?? "" : panel.model.rate }
                    }
                }
                Repeater {
                    model: card.pick?.detail ?? (card.previewing ? panel.model.detail : [])
                    delegate: Fact {}
                }
                Line {
                    id: warning
                    width: parent.width
                    visible: card.rejecting && card.reasoned
                    text: qsTrId("review.reject_warning")
                }
                Flow {
                    id: buttons
                    readonly property real both: calculate.width + spacing + close.width
                    width: parent.width
                    visible: !panel.selecting
                    spacing: 10
                    // The buttons of the open card stand at the right edge, one below the other if there is no
                    // room beside the one that opened it. So a second press at its place never calculates.
                    leftPadding: card.previewing && !reason.visible ? Math.floor(width - (card.opener + both <= width ? both : Math.max(calculate.width, close.width))) : 0
                    OrbitField {
                        id: reason
                        name: visible ? "reviewReason" : ""
                        visible: card.reasoned
                        width: card.strip
                        label: qsTrId(card.rejecting ? "review.reject_reason" : "review.reason")
                        readOnly: !panel.model?.canReason
                        problem: panel.model?.badReason ? qsTrId("review.reason_invalid") : ""
                        onEdited: panel.model.reason = text
                        Connections {
                            target: panel.model
                            function onReasonChanged() { reason.text = panel.model.reason }
                        }
                    }
                    // These stand beside the input, not beside its label.
                    Translate { id: drop; y: reason.visible ? Math.floor(reason.input.parent.y + (reason.input.height - close.height) / 2) : 0 }
                    Write {
                        id: accept
                        transform: drop
                        objectName: visible ? "reviewAccept" : ""
                        width: card.middle
                        visible: card.reasoned && !card.rejecting
                        primary: true
                        enabled: !!panel.model?.canAccept
                        text: qsTrId("review.accept")
                        onClicked: panel.model.accept()
                    }
                    Write {
                        id: reject
                        transform: drop
                        objectName: visible ? "reviewReject" : ""
                        width: card.middle
                        visible: card.reasoned && card.rejecting
                        primary: true
                        enabled: !!panel.model?.canReject
                        text: qsTrId("review.reject")
                        Accessible.description: [panel.unsure, warning.text].filter(part => part).join(" ")
                        onClicked: panel.model.reject()
                    }
                    Column {
                        id: openers
                        visible: !card.previewing
                        spacing: 10
                        Answer {
                            id: preview
                            objectName: "reviewPreview" + card.index
                            text: qsTrId("review.preview")
                            onClicked: {
                                panel.model.openPreview(card.index)
                                card.enter([paused, reported, recorded, calculate, close].find(part => part.visible && part.enabled))
                            }
                        }
                        Answer {
                            id: rejection
                            objectName: "reviewRejection" + card.index
                            enabled: !!panel.model?.canRefresh // It sends its read at once.
                            text: qsTrId("review.preview_reject")
                            onClicked: {
                                panel.model.previewReject(card.index)
                                card.enter(close)
                            }
                        }
                    }
                    Answer {
                        id: calculate
                        transform: drop
                        objectName: visible ? "reviewCalculate" : ""
                        visible: card.previewing && !card.rejecting
                        primary: true
                        enabled: !!panel.model?.canCalculate
                        text: qsTrId("review.calculate")
                        onClicked: {
                            close.forceActiveFocus(Qt.TabFocusReason) // It is locked until the answer.
                            panel.model.calculate()
                        }
                    }
                    // The empty place of Calculate, so that Close keeps its own.
                    Item { visible: card.rejecting; width: calculate.width; height: 1 }
                    Answer {
                        id: close
                        transform: drop
                        objectName: visible ? "reviewClose" : ""
                        visible: card.previewing
                        text: qsTrId("common.action.close")
                        onClicked: {
                            const opener = card.rejecting ? rejection : preview
                            panel.model.closePreview()
                            opener.forceActiveFocus(Qt.TabFocusReason)
                        }
                    }
                }
            }
        }
    }
    // One reason for all that is ready on this side. It goes away with the preview, also from its history.
    Repeater {
        model: 2
        OrbitField {
            id: why
            required property int index
            readonly property var side: panel.model?.reasons[index]
            name: !visible ? "" : index ? "reviewRejectReason" : "reviewAcceptReason"
            visible: !!side?.asks
            width: panel.width
            label: qsTrId(index ? "review.reject_reason" : "review.reason")
            problem: side?.bad ? qsTrId("review.reason_invalid") : ""
            onEdited: panel.model.setReason(text, index === 1)
            onVisibleChanged: {
                if (visible)
                    return
                wipe()
                if (input.focus) {
                    input.focus = false
                    panel.abandoned()
                }
            }
        }
    }
    // At the right edge, so that it and the retry at the left one never stand at the same place.
    Choice {
        id: together
        objectName: "reviewConfirmReady"
        anchors.right: parent.right
        primary: true
        visible: !!panel.model?.reasons.some(side => side.asks)
        enabled: visible && panel.model.canConfirmMany
        text: qsTrId("review.confirm_ready")
        Accessible.description: {
            if (!visible)
                return ""
            const chosen = panel.model.picks.map((pick, row) => ({pick, row})).filter(each => each.pick.side)
            return chosen.map((each, at) => each.pick.ready ? panel.spoken(at, each.pick.side, panel.model.rows[each.row].slice(0, 4)) : "").filter(text => text).join("\n")
        }
        onClicked: {
            focus = false
            panel.model.confirmMany()
            const next = steps.itemAt(0) ?? together
            next.forceActiveFocus(Qt.TabFocusReason)
        }
    }
}
