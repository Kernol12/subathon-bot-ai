// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The StreamElements token: what the server says about it, what became of the last action, and one
// button that opens the form in its own place, or first the question for the password. The field is
// wiped before the token is sent and whenever the form closes, and leaving the page closes both.
Column {
    id: panel
    objectName: "elementsPanel"
    required property var model
    readonly property bool offered: !!model?.offered
    readonly property bool open: !!model?.open
    readonly property bool confirming: !!model?.confirming
    // This session has started a Twitch link, which ends with a new password.
    property alias attempt: question.attempt
    readonly property Item active: Window.activeFocusItem
    // The last control with the focus is in this card, although it may be gone by now.
    property bool held: false
    // The focus was on a control that is gone, and the card has no other one for it.
    signal abandoned()
    visible: offered
    onVisibleChanged: if (!visible) model?.dismiss()
    onActiveChanged: {
        if (within(active, panel))
            held = true
        else if (active && !within(panel, active))
            held = false
    }
    // Neither opens on a press alone, and then only a focus that was in this card follows.
    onConfirmingChanged: if (held) Qt.callLater(focusEditor)
    onOpenChanged: if (held) Qt.callLater(focusEditor)
    spacing: 14

    function within(item, root) {
        while (item && item !== root)
            item = item.parent
        return !!item
    }
    function submit() {
        if (!model.ready)
            return
        const token = field.text
        field.wipe()
        model.save(token)
    }
    // Puts the focus into the question or the form that is open.
    function focusEditor() {
        if (confirming) {
            question.focusInput()
        } else if (open) {
            form.forceLayout()
            field.focusInput()
        }
    }
    // Gives a focus whose control is gone to the button, once a command is through.
    function resume() {
        if (!held || open || confirming || within(active, panel) && active.visible && active.enabled)
            return
        if (!button.visible) {
            held = false
            abandoned()
        } else if (button.enabled) {
            button.forceActiveFocus(Qt.TabFocusReason)
        }
    }
    Connections {
        target: panel.model
        function onChanged() { Qt.callLater(panel.resume) }
    }

    component Line: Label {
        width: panel.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 16
    }

    Line { text: qsTrId("provider.streamelements"); font.pixelSize: 20; font.bold: true }
    Line {
        visible: text.length > 0
        text: panel.model?.stateId ? qsTrId(panel.model.stateId) : ""
    }
    Repeater {
        model: panel.model?.messageIds ?? []
        Line {
            required property string modelData
            text: qsTrId(modelData)
            color: ["overlay.running", "elements.saved"].includes(modelData) ? palette.windowText : palette.linkVisited
        }
    }
    OrbitButton {
        id: button
        objectName: "elementsEnter"
        visible: !!panel.model?.enterable && !panel.open && !panel.confirming
        enabled: !!panel.model?.ready
        compact: true
        text: panel.model?.stateId === "elements.stored" ? qsTrId("elements.replace") : qsTrId("elements.enter")
        onClicked: {
            panel.model.enter()
            panel.focusEditor()
        }
    }
    PasswordQuestion {
        id: question
        width: panel.width
        model: panel.model
        card: "elements"
    }
    Column {
        id: form
        visible: panel.open
        // Hiding alone leaves its controls the focus and the keys.
        enabled: visible
        onVisibleChanged: field.wipe()
        width: panel.width
        spacing: 14
        Keys.onEscapePressed: panel.model.dismiss()

        Line { text: qsTrId("elements.hint") }
        OrbitField {
            id: field
            width: form.width
            name: "elementsToken"
            label: qsTrId("elements.field")
            secret: true
            onAccepted: panel.submit()
        }
        Flow {
            width: form.width
            spacing: 10
            OrbitButton {
                objectName: "elementsSave"
                enabled: !!panel.model?.ready
                compact: true
                text: qsTrId("common.action.save")
                onClicked: panel.submit()
            }
            OrbitButton {
                objectName: "elementsCancel"
                compact: true
                primary: false
                text: qsTrId("common.action.cancel")
                onClicked: panel.model.dismiss()
            }
        }
    }
}
