// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The Twitch application: what the server says about it and about the link of the channel, the
// return address to register at Twitch, what became of the last action, and one button that opens the form in its own place. Both fields
// are wiped before the pair is sent and whenever the form closes, and leaving the page closes it.
Column {
    id: panel
    objectName: "twitchPanel"
    required property var model
    readonly property bool offered: !!model?.offered
    readonly property bool open: !!model?.open
    readonly property var messages: model?.messageIds ?? []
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
    spacing: 14
    // From every control of the card, Copy above the form too.
    Keys.enabled: open
    Keys.onEscapePressed: model.dismiss()

    function within(item, root) {
        while (item && item !== root)
            item = item.parent
        return !!item
    }
    function wipe() {
        idField.wipe()
        secretField.wipe()
    }
    function submit() {
        if (!model.ready)
            return
        const id = idField.text, secret = secretField.text
        wipe()
        model.save(id, secret)
    }
    // Gives a focus whose control is gone to the button, once a command is through.
    function resume() {
        if (!held || open || messages.includes("overlay.running")
                || within(active, panel) && active.visible && active.enabled)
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

    component Fact: Line {
        property string textId
        visible: textId.length > 0
        text: textId ? qsTrId(textId) : ""
    }

    Line { text: qsTrId("provider.twitch"); font.pixelSize: 20; font.bold: true }
    Fact { textId: panel.model?.stateId ?? "" }
    Fact { textId: panel.model?.linkId ?? "" }
    Fact { textId: panel.model?.reasonId ?? "" }
    Column {
        visible: login.text.length > 0
        width: panel.width
        spacing: 7
        Line { text: qsTrId("twitch.login"); font.pixelSize: 14; font.weight: Font.DemiBold }
        Line { id: login; objectName: "twitchLoginValue"; text: panel.model?.linkLogin ?? "" }
    }
    Repeater {
        model: panel.messages
        Line {
            required property string modelData
            text: qsTrId(modelData)
            color: ["overlay.running", "twitch.checked"].includes(modelData) ? palette.windowText : palette.linkVisited
        }
    }
    Column {
        visible: address.text.length > 0
        width: panel.width
        spacing: 7
        Line { text: qsTrId("twitch.callback"); font.pixelSize: 14; font.weight: Font.DemiBold }
        Line { id: address; text: panel.model?.callback ?? "" }
        OrbitButton {
            objectName: "twitchCopy"
            enabled: !!panel.model?.copyable
            compact: true
            primary: false
            text: qsTrId("overlay.copy")
            Accessible.description: qsTrId("twitch.callback")
            onClicked: if (panel.model.copyable) OrbitClipboard.copy([panel.model.callback])
        }
    }
    Line {
        visible: panel.open || panel.model?.stateId === "twitch.none"
        text: qsTrId("twitch.hint")
    }
    OrbitButton {
        id: button
        objectName: "twitchEnter"
        visible: !!panel.model?.enterable && !panel.open
        enabled: !!panel.model?.ready
        compact: true
        text: panel.model?.replaces ? qsTrId("twitch.change") : qsTrId("twitch.enter")
        onClicked: {
            panel.model.enter()
            if (panel.open) {
                form.forceLayout()
                idField.focusInput()
            }
        }
    }
    Column {
        id: form
        visible: panel.open
        // Hiding alone leaves its controls the focus and the keys.
        enabled: visible
        onVisibleChanged: panel.wipe()
        width: panel.width
        spacing: 14

        Line { visible: !!panel.model?.replaces; text: qsTrId("twitch.warning") }
        OrbitField {
            id: idField
            width: form.width
            name: "twitchId"
            label: qsTrId("twitch.id")
            onAccepted: secretField.focusInput()
        }
        OrbitField {
            id: secretField
            width: form.width
            name: "twitchSecret"
            label: qsTrId("twitch.secret")
            secret: true
            onAccepted: panel.submit()
        }
        Flow {
            width: form.width
            spacing: 10
            OrbitButton {
                objectName: "twitchSave"
                enabled: !!panel.model?.ready
                compact: true
                text: qsTrId("common.action.save")
                onClicked: panel.submit()
            }
            OrbitButton {
                objectName: "twitchCancel"
                compact: true
                primary: false
                text: qsTrId("common.action.cancel")
                onClicked: panel.model.dismiss()
            }
        }
    }
}
