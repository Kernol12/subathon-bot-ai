// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// One page of the held support, a card for each contribution. Names are plain text of their own,
// apart from the words of this program. An automatic credit that was cut off can be resumed.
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
            enabled: visible
            onClicked: panel.model.next()
        }
    }
    Line {
        width: parent.width
        visible: text.length > 0
        text: panel.model?.noticeId ? qsTrId(panel.model.noticeId) : ""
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
            readonly property bool asking: panel.model?.asked === index
            readonly property bool focused: confirm.focus || cancel.focus || resume.focus
            width: panel.width
            slim: true
            Repeater {
                model: card.modelData
                Row {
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
            }
            Line {
                width: parent.width
                visible: card.asking
                text: qsTrId("review.resume_question")
            }
            Flow {
                width: parent.width
                visible: card.resumable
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
                    text: qsTrId("review.resume")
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
                Answer {
                    id: resume
                    objectName: "reviewResume" + card.index
                    visible: !card.asking
                    text: qsTrId("review.resume")
                    onClicked: {
                        panel.model.ask(card.index)
                        cancel.forceActiveFocus(Qt.TabFocusReason)
                    }
                }
            }
        }
    }
}
