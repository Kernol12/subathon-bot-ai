// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// One page of the credited support (#2114), a card for each credit with the lines of the page Held support. It only reads.
// History shows one tip alone, with one of its refunds in a card below it, and below the latest one a further
// one can be previewed (#1599). Nothing here records a refund.
Column {
    id: panel
    objectName: "creditsPanel"
    required property var model
    readonly property int chosen: panel.model?.chosen ?? -1
    signal abandoned() // A button went away or is locked and had the focus.
    signal turned() // Another page is shown, or none.
    spacing: 14

    Connections {
        target: panel.model
        enabled: panel.visible
        function onChanged() { panel.turned() }
    }
    component Choice: OrbitButton {
        compact: true
        primary: false
        enabled: visible && !!panel.model?.canRefresh
        onEnabledChanged: {
            if (!enabled && focus) {
                focus = false
                panel.abandoned()
            }
        }
    }
    // The named values of a line go into its text once and as they are.
    function filled(line) {
        return !line.values ? line : {text: qsTrId(line.word).replace(/\{(\w+)\}/g, (all, name) => line.values[name] ?? all)}
    }

    Flow {
        width: parent.width
        spacing: 10
        Choice { objectName: "creditsRefresh"; text: qsTrId("review.refresh"); onClicked: panel.model.refresh() }
        Choice { objectName: "creditsNext"; visible: !!panel.model?.canNext; text: qsTrId("review.next"); onClicked: panel.model.next() }
        Choice { objectName: "creditsRetry"; visible: !!panel.model?.canRetry; text: qsTrId("connection.action.retry"); onClicked: panel.model.retry() }
        Choice { objectName: "refundEarlier"; visible: !!panel.model?.canEarlier; text: qsTrId("refund.previous"); onClicked: panel.model.earlier() }
        Choice { id: shut; objectName: "refundClose"; visible: panel.chosen !== -1; enabled: visible; text: qsTrId("common.action.close"); onClicked: panel.model.close() }
        Choice {
            objectName: "refundPreview"
            visible: !!panel.model?.canPreview
            text: qsTrId("refund.preview")
            onClicked: {
                shut.forceActiveFocus(Qt.TabFocusReason) // This button goes away.
                panel.model.beginPreview()
                for (const part of [amount, editor])
                    part.forceLayout()
                amount.focusInput()
            }
        }
    }
    ReviewView.Line {
        width: parent.width
        visible: text.length > 0
        readonly property string said: panel.model?.statusId || panel.model?.historyStatusId || ""
        text: said ? qsTrId(said) : ""
    }
    Repeater {
        model: panel.model?.rows ?? []
        OrbitCard {
            id: card
            required property var modelData
            required property int index
            visible: panel.chosen === -1 || panel.chosen === index
            width: panel.width
            slim: true
            Repeater { model: card.modelData.map(panel.filled); delegate: ReviewView.Fact {} }
            Choice {
                objectName: "refundHistory" + card.index
                visible: !!panel.model?.tips.includes(card.index)
                text: qsTrId("provider.history")
                onClicked: panel.model.history(card.index)
            }
        }
    }
    OrbitCard {
        width: panel.width
        visible: panel.model?.report.length > 0
        slim: true
        Repeater { model: (panel.model?.report ?? []).map(panel.filled); delegate: ReviewView.Fact {} }
    }
    OrbitCard {
        id: editor
        width: panel.width
        visible: !!panel.model?.previewing
        slim: true
        ReviewView.Line { width: parent.width; text: qsTrId("refund.notice") }
        OrbitField {
            id: amount
            name: "refundAmount"
            width: parent.width
            label: qsTrId("refund.amount").replace("{currency}", () => panel.model?.refundCurrency ?? "")
            readOnly: !panel.model?.canRefresh
            problem: panel.model?.badAmount ? qsTrId("refund.invalid") : ""
            onEdited: panel.model.refundAmount = text
            onVisibleChanged: {
                if (!visible && input.focus) {
                    input.focus = false
                    panel.abandoned()
                }
            }
            Connections {
                target: panel.model
                // Without a draft the field also forgets what it held, so that Undo never brings it back.
                function onPreviewChanged() {
                    panel.model.refundAmount || panel.model.badAmount ? amount.text = panel.model.refundAmount : amount.wipe()
                }
            }
        }
        // Both are locked until the answer, so the focus goes to the field first.
        Flow {
            width: parent.width
            spacing: 10
            Choice {
                objectName: "refundCalculate"
                primary: true
                enabled: visible && !!panel.model?.canCalculate
                text: qsTrId("review.calculate")
                onClicked: {
                    amount.focusInput()
                    panel.model.calculateRefund()
                }
            }
            Choice {
                objectName: "refundFull"
                visible: !!panel.model?.hasOffer
                text: qsTrId("refund.full")
                onClicked: {
                    amount.focusInput()
                    panel.model.previewFull()
                }
            }
        }
        Repeater { model: (panel.model?.previewLines ?? []).map(panel.filled); delegate: ReviewView.Fact {} }
    }
}
