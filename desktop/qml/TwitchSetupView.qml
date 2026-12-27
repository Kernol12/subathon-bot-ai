// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The Twitch application and the link of the channel: what the server says about them, the return
// address to register at Twitch, what became of the last action, a button that opens the form for
// the application in its own place, or first the question for the password, and last the way to
// link. Only one form or question is open at a time. Its fields are wiped before their text is sent
// and whenever it closes, and leaving the page closes it. Twitch's address of an attempt is in none
// of the texts here.
Column {
    id: panel
    objectName: "twitchPanel"
    required property var model
    property string startHint: "" // what a Start now means for Twitch
    readonly property bool offered: !!model?.offered
    readonly property bool open: !!model?.open
    readonly property bool pasting: !!model?.pasting
    readonly property bool asking: !!model?.asking
    readonly property bool confirming: !!model?.confirming
    readonly property var messages: model?.messageIds ?? []
    readonly property Item active: Window.activeFocusItem
    // The last control with the focus is in this card, although it may be gone by now.
    property bool held: false
    // The button that was pressed last, for the focus once its form or command is through.
    property Item opener: null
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
    // From every control of the card, Copy above the form too.
    Keys.enabled: open || pasting || asking || confirming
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
    function finish() {
        if (!model.ready)
            return
        const text = addressField.text
        addressField.wipe()
        model.finish(text)
    }
    // Puts the focus into the question for the password or the form for the application.
    function focusEditor() {
        if (confirming) {
            question.focusInput()
        } else if (open) {
            form.forceLayout()
            idField.focusInput()
        }
    }
    // Gives a focus whose control is gone to the button that was pressed, once a command is through.
    // A question gets it on Cancel, so that a key that is still held agrees to nothing.
    function resume() {
        if (!held || open || pasting || confirming || messages.includes("overlay.running")
                || within(active, panel) && active.visible && active.enabled)
            return
        const next = asking ? refuse : [opener, startButton, button].find(item => item?.visible)
        if (!next) {
            if (!model.stateId) // The first read of a session is out, and a form can wait for it.
                return
            held = false
            abandoned()
        } else if (next.enabled) {
            next.forceActiveFocus(Qt.TabFocusReason)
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
    component Choices: Flow {
        width: panel.width
        spacing: 10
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
    Line {
        objectName: "twitchStartHint"
        visible: text.length > 0
        text: panel.startHint
        Accessible.name: text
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
        visible: !!panel.model?.enterable && !panel.open && !panel.pasting && !panel.asking
                 && !panel.confirming
        enabled: !!panel.model?.ready
        compact: true
        text: panel.model?.replaces ? qsTrId("twitch.change") : qsTrId("twitch.enter")
        onClicked: {
            panel.opener = button
            panel.model.enter()
            panel.focusEditor()
        }
    }
    PasswordQuestion {
        id: question
        width: panel.width
        model: panel.model
        card: "twitch"
        attempt: linking.waiting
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
        Choices {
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

    // How the link stands and what can be done for it.
    Column {
        id: linking
        visible: panel.pasting || panel.asking || !!panel.model?.linkable
                 || !panel.open && !panel.confirming && !!panel.model?.attemptId
        enabled: visible
        width: panel.width
        spacing: 14

        readonly property bool waiting: panel.model?.attemptId === "twitch.waiting"

        Fact { textId: panel.model?.attemptId ?? "" }
        Line { visible: linking.waiting; text: qsTrId("twitch.help") }
        Line { visible: linking.waiting; text: qsTrId("overlay.copy_note") }
        Line {
            visible: linking.waiting && !!panel.model?.browserFailed
            text: qsTrId("twitch.browser_failed")
            color: palette.linkVisited
        }
        Choices {
            visible: linking.waiting
            OrbitButton {
                objectName: "twitchAttemptOpen"
                enabled: !!panel.model?.attemptUsable
                compact: true
                text: qsTrId("twitch.browser")
                onClicked: panel.model.openAttempt()
            }
            OrbitButton {
                objectName: "twitchAttemptCopy"
                enabled: !!panel.model?.attemptUsable
                compact: true
                primary: false
                text: qsTrId("overlay.copy")
                Accessible.description: qsTrId("overlay.copy_note")
                onClicked: if (panel.model.attemptUsable) OrbitClipboard.copy([panel.model.attemptAddress()])
            }
        }
        OrbitButton {
            id: pasteButton
            objectName: "twitchPaste"
            visible: linking.waiting && !!panel.model?.linkable
            enabled: !!panel.model?.ready
            compact: true
            text: qsTrId("twitch.paste_action")
            onClicked: {
                panel.opener = pasteButton
                panel.model.paste()
                if (panel.pasting) {
                    pasteForm.forceLayout()
                    linking.forceLayout()
                    addressField.focusInput()
                }
            }
        }
        Line { visible: startButton.again && !!panel.model?.linkable; text: qsTrId("twitch.earlier") }
        OrbitButton {
            id: startButton
            objectName: "twitchStart"
            readonly property bool again: ["twitch.waiting", "twitch.other"].includes(panel.model?.attemptId)
            visible: !!panel.model?.linkable
            enabled: !!panel.model?.ready
            compact: true
            primary: !linking.waiting
            text: again ? qsTrId("twitch.restart") : qsTrId("twitch.start")
            onClicked: {
                panel.opener = startButton
                panel.model.start()
            }
        }
        Column {
            id: pasteForm
            visible: panel.pasting
            enabled: visible
            onVisibleChanged: addressField.wipe()
            width: panel.width
            spacing: 14
            OrbitField {
                id: addressField
                width: panel.width
                name: "twitchAddress"
                label: qsTrId("twitch.paste")
                secret: true
                onAccepted: panel.finish()
            }
            Choices {
                OrbitButton {
                    objectName: "twitchFinish"
                    enabled: !!panel.model?.ready
                    compact: true
                    text: qsTrId("twitch.finish")
                    onClicked: panel.finish()
                }
                OrbitButton {
                    objectName: "twitchAddressCancel"
                    compact: true
                    primary: false
                    text: qsTrId("common.action.cancel")
                    onClicked: panel.model.dismiss()
                }
            }
        }
        Column {
            visible: panel.asking
            enabled: visible
            width: panel.width
            spacing: 14
            Line { text: qsTrId("twitch.replace") }
            Column {
                visible: stored.text.length > 0
                width: panel.width
                spacing: 7
                Line { text: qsTrId("twitch.login"); font.pixelSize: 14; font.weight: Font.DemiBold }
                Line { id: stored; objectName: "twitchReplaceLogin"; text: panel.asking ? panel.model.linkLogin : "" }
            }
            Choices {
                OrbitButton {
                    objectName: "twitchReplace"
                    enabled: !!panel.model?.ready
                    compact: true
                    text: qsTrId("twitch.confirm")
                    onClicked: panel.model.replaceAccount()
                }
                OrbitButton {
                    id: refuse
                    objectName: "twitchReplaceCancel"
                    compact: true
                    primary: false
                    text: qsTrId("common.action.cancel")
                    onClicked: panel.model.dismiss()
                }
            }
        }
    }
}
