// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// Asks for the password in the place of a card's form when the sign-in is too old for it (#1723).
// `model` is the card's, which signs in again and then opens the form. The field is wiped before
// the password is sent and whenever the question closes.
Column {
    id: question
    required property var model
    // Starts the object names of the controls.
    required property string card
    // This session has started a Twitch link, which ends with it.
    property bool attempt: false
    visible: !!model?.confirming
    // Hiding alone leaves its controls the focus and the keys.
    enabled: visible
    onVisibleChanged: field.wipe()
    spacing: 14
    Keys.onEscapePressed: model.dismiss()

    function focusInput() {
        forceLayout()
        field.focusInput()
    }
    function submit() {
        if (!model.ready)
            return
        const password = field.text
        field.wipe()
        model.confirm(password)
        if (visible)
            field.focusInput()
    }

    component Line: Label {
        width: question.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 16
    }

    Line { text: qsTrId("confirm.text") }
    Line { visible: question.attempt; text: qsTrId("confirm.attempt") }
    Line {
        visible: text.length > 0
        text: question.model?.confirmId ? qsTrId(question.model.confirmId) : ""
        color: palette.linkVisited
    }
    OrbitField {
        id: field
        width: question.width
        name: question.card + "Password"
        label: qsTrId("login.password")
        secret: true
        onAccepted: question.submit()
    }
    Flow {
        width: question.width
        spacing: 10
        OrbitButton {
            objectName: question.card + "PasswordContinue"
            enabled: !!question.model?.ready
            compact: true
            text: qsTrId("confirm.continue")
            onClicked: question.submit()
        }
        OrbitButton {
            objectName: question.card + "PasswordCancel"
            compact: true
            primary: false
            text: qsTrId("common.action.cancel")
            onClicked: question.model.dismiss()
        }
    }
}
