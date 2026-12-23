// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// A labelled input. `secret` masks it; `revealable` adds the button that shows the entry on
// purpose. Object names: `name` for the input, `name` + "Label" for its label.
Column {
    id: entry
    property string name
    property string label
    property bool secret: false
    property bool revealable: false
    property bool revealed: false
    property alias text: input.text
    property alias readOnly: input.readOnly
    property alias font: input.font
    signal accepted()
    signal edited()

    spacing: 7
    Retranslation {}

    // Two assignments: the second always drops the undo history, even of an emptied field.
    function wipe() {
        revealed = false
        input.text = " "
        input.text = ""
    }
    function focusInput() { input.forceActiveFocus(Qt.TabFocusReason) }

    Label {
        objectName: entry.name + "Label"
        width: entry.width
        wrapMode: Text.Wrap
        text: entry.label
        font.pixelSize: 14
        font.weight: Font.DemiBold
    }
    Row {
        spacing: 6
        TextField {
            id: input
            objectName: entry.name
            width: entry.width - (toggle.visible ? toggle.width + parent.spacing : 0)
            height: 47
            leftPadding: 15
            rightPadding: 15
            font.pixelSize: 16
            echoMode: entry.secret && !entry.revealed ? TextInput.Password : TextInput.Normal
            Accessible.name: entry.label
            onAccepted: entry.accepted()
            onTextEdited: entry.edited()
            background: Rectangle {
                radius: 17
                color: input.palette.base
                border.width: input.activeFocus ? 2 : 1
                border.color: input.activeFocus ? input.palette.highlight : input.palette.mid
            }
        }
        OrbitButton {
            id: toggle
            objectName: entry.revealable ? "codeToggle" : ""
            visible: entry.revealable
            anchors.verticalCenter: parent.verticalCenter
            compact: true
            // Leaves a shown 26-character code readable in the initial window.
            horizontalPadding: 10
            primary: false
            text: entry.revealed ? qsTrId("owner_setup.code_hide") : qsTrId("owner_setup.code_show")
            onClicked: entry.revealed = !entry.revealed
        }
    }
}
