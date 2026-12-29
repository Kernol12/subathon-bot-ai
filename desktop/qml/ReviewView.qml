// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// One page of the held support, a card for each contribution. Names are plain text of their own,
// apart from the words of this program. An automatic credit that was cut off can be resumed, an
// acceptance that was cut off can be ended, and for the rest a card can be opened that calculates
// what an acceptance would credit now, for a tip without a value at a rate that is chosen or typed
// there, and accepts it with a reason. An Accept without a clear
// answer locks every other write until its retry has one, and an open card locks that retry.
Column {
    id: panel
    objectName: "reviewPanel"
    required property var model
    // A button went away or is locked and had the focus.
    signal abandoned()
    // Another page is shown, or none.
    signal turned()
    spacing: 14

    Connections {
        target: panel.model
        enabled: panel.visible
        function onChanged() { panel.turned() }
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
    // One that waits for the retry of an unclear Accept, which the top of the page explains.
    component Write: Answer {
        enabled: !panel.model?.unconfirmed
        Accessible.description: panel.model?.unconfirmed ? qsTrId("review.accept_unsure") : ""
    }
    // What the owner can allow for the tip of the open card.
    component Check: OrbitButton {
        id: check
        required property string word
        required property Item host
        readonly property var choice: host.previewing ? panel.model.choices.find(each => each.word === word) : undefined
        visible: !!choice
        width: host.strip
        compact: true
        checkable: true
        checked: !!choice?.on
        enabled: !!panel.model?.canChoose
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
        onClicked: panel.model.choose(word)
    }

    Row {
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
    // It is locked until the card is closed, so that a second click never sends the kept Accept. The
    // text beside it says so.
    Row {
        visible: !!panel.model?.unconfirmed
        spacing: 10
        Choice {
            id: retry
            objectName: "reviewRetry"
            enabled: visible && !!panel.model?.canRetry && !locked.visible
            text: qsTrId("review.retry_accept")
            Accessible.description: locked.visible ? locked.text : ""
            onClicked: panel.model.retry()
        }
        Line {
            id: locked
            visible: !!panel.model?.unconfirmed && panel.model.previewed !== -1
            width: panel.width - retry.width - parent.spacing
            anchors.verticalCenter: parent.verticalCenter
            text: qsTrId("review.retry_locked")
        }
    }
    Line {
        width: parent.width
        visible: text.length > 0
        text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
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
            // The reason can be read as long as it is kept, and typed on a ready estimate.
            readonly property bool reasoned: previewing && (panel.model.canReason || panel.model.reason.length > 0)
            // The left part of the open card holds what opens, chooses or is typed. Accept has a part of its
            // own between that and the two buttons at the right edge, so that no other click ever hits it.
            readonly property real strip: Math.max(preview.width, Math.floor(sheet.width - accept.width - buttons.both - 20))
            readonly property bool focused: [confirm, cancel, resume, preview, paused, reported, recorded, direct, inverse, rate.input, reason.input, accept, calculate, close].some(part => part.focus)
            width: panel.width
            slim: true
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
                visible: card.resumable || card.releasable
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
                Check {
                    id: paused
                    objectName: visible ? "reviewPaused" : ""
                    host: card
                    word: "review.count_paused"
                }
                Check {
                    id: reported
                    objectName: visible ? "reviewReported" : ""
                    host: card
                    word: "review.count_reported"
                }
                Check {
                    id: recorded
                    objectName: visible ? "reviewRecorded" : ""
                    host: card
                    word: "review.recorded"
                }
                Check {
                    id: direct
                    objectName: visible ? "reviewDirect" : ""
                    host: card
                    word: "review.direct"
                }
                Check {
                    id: inverse
                    objectName: visible ? "reviewInverse" : ""
                    host: card
                    word: "review.inverse"
                }
                OrbitField {
                    id: rate
                    name: visible ? "reviewRate" : ""
                    visible: card.previewing && panel.model.manual
                    width: card.strip
                    label: qsTrId("review.rate_input")
                    readOnly: !panel.model?.canChoose
                    problem: panel.model?.badRate ? qsTrId("review.rate_invalid") : ""
                    onEdited: panel.model.rate = text
                    Connections {
                        target: panel.model
                        function onCardChanged() { rate.text = panel.model.rate }
                    }
                }
                Repeater {
                    model: card.previewing ? panel.model.detail : []
                    delegate: Fact {}
                }
                Flow {
                    id: buttons
                    readonly property real both: calculate.width + spacing + close.width
                    width: parent.width
                    spacing: 10
                    // The buttons of the open card stand at the right edge, one below the other if there is no
                    // room beside the one that opened it. So a second press at its place never calculates.
                    leftPadding: card.previewing && !reason.visible ? Math.floor(width - (preview.width + both <= width ? both : Math.max(calculate.width, close.width))) : 0
                    OrbitField {
                        id: reason
                        name: visible ? "reviewReason" : ""
                        visible: card.reasoned
                        width: card.strip
                        label: qsTrId("review.reason")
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
                        visible: card.reasoned
                        primary: true
                        enabled: !!panel.model?.canAccept
                        text: qsTrId("review.accept")
                        onClicked: panel.model.accept()
                    }
                    Answer {
                        id: preview
                        objectName: "reviewPreview" + card.index
                        visible: !card.previewing
                        text: qsTrId("review.preview")
                        onClicked: {
                            panel.model.openPreview(card.index)
                            for (const part of [buttons, sheet, card])
                                part.forceLayout()
                            // First the end of the card, so that all of it comes into view.
                            for (const part of [close, [paused, reported, recorded, calculate, close].find(part => part.visible && part.enabled)])
                                part.forceActiveFocus(Qt.TabFocusReason)
                        }
                    }
                    Answer {
                        id: calculate
                        transform: drop
                        objectName: visible ? "reviewCalculate" : ""
                        visible: card.previewing
                        primary: true
                        enabled: !!panel.model?.canCalculate
                        text: qsTrId("review.calculate")
                        onClicked: {
                            close.forceActiveFocus(Qt.TabFocusReason) // It is locked until the answer.
                            panel.model.calculate()
                        }
                    }
                    Answer {
                        id: close
                        transform: drop
                        objectName: visible ? "reviewClose" : ""
                        visible: card.previewing
                        text: qsTrId("common.action.close")
                        onClicked: {
                            panel.model.closePreview()
                            preview.forceActiveFocus(Qt.TabFocusReason)
                        }
                    }
                }
            }
        }
    }
}
