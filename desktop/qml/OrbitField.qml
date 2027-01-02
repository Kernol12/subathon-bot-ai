// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// A labelled input. `secret` masks it; `revealable` adds the button that shows the entry on
// purpose, beside the input or below it when a whole code would not fit. Object names: `name`
// for the input, `name` + "Label" for its label. `problem` marks the input and says below it why.
// The program sets `text`. `edited` tells of any other new text, typed or set by an assistive tool.
Column {
    id: entry
    property string name
    property string label
    property bool secret: false
    property bool revealable: false
    property bool revealed: false
    // Room for 26 characters beside the longer of the button's two labels, so that neither
    // showing the code nor its text moves the button.
    readonly property bool beside: width >= inputFont.advanceWidth("W".repeat(26))
        + input.leftPadding + input.rightPadding + line.spacing + 2 * toggle.horizontalPadding + 4
        + Math.max(buttonFont.advanceWidth(qsTrId("owner_setup.code_hide")),
                   buttonFont.advanceWidth(qsTrId("owner_setup.code_show")))
    property string text
    property alias readOnly: input.readOnly
    property alias font: input.font
    property alias placeholderText: input.placeholderText
    property alias input: input
    property string problem
    signal accepted()
    signal edited()

    spacing: 7
    onTextChanged: if (input.text !== text) input.text = text
    Retranslation {}
    FontMetrics { id: inputFont; font: input.font }
    FontMetrics { id: buttonFont; font: toggle.font }

    // The end of the program destroys the window without closing a form in it.
    Component.onDestruction: wipe()
    // Two assignments: the second always drops the undo history, even of an emptied field.
    function wipe() {
        revealed = false
        text = " "
        text = ""
    }
    function focusInput() { input.forceActiveFocus(Qt.TabFocusReason) }
    // Shows the start of a text that is longer than the field.
    function showStart() { input.cursorPosition = 0 }

    Label {
        objectName: entry.name + "Label"
        width: entry.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        text: entry.label
        font.pixelSize: 14
        font.weight: Font.Bold
    }
    Grid {
        id: line
        columns: entry.beside ? 2 : 1
        spacing: 6
        verticalItemAlignment: Grid.AlignVCenter
        TextField {
            id: input
            objectName: entry.name
            width: entry.width - (entry.revealable && entry.beside ? toggle.width + line.spacing : 0)
            height: 47
            leftPadding: 15
            rightPadding: 15
            font.pixelSize: 16
            echoMode: entry.secret && !entry.revealed ? TextInput.Password : TextInput.Normal
            Accessible.name: entry.label
            Accessible.description: entry.problem
            onAccepted: entry.accepted()
            onTextEdited: {
                entry.text = text
                entry.edited()
            }
            // Qt sends textEdited for what is typed, but not for what an assistive tool sets.
            onTextChanged: if (text !== entry.text) textEdited()
            background: Rectangle {
                radius: 6
                color: input.palette.base
                border.width: input.activeFocus ? 2 : 1
                border.color: input.activeFocus ? input.palette.highlight
                    : entry.problem ? input.palette.linkVisited : input.palette.mid
            }
        }
        OrbitButton {
            id: toggle
            objectName: entry.revealable ? "codeToggle" : ""
            visible: entry.revealable
            compact: true
            horizontalPadding: 10
            primary: false
            text: entry.revealed ? qsTrId("owner_setup.code_hide") : qsTrId("owner_setup.code_show")
            onClicked: entry.revealed = !entry.revealed
        }
    }
    Label {
        visible: text.length > 0
        width: entry.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        text: entry.problem
        color: palette.linkVisited
        font.pixelSize: 14
    }
}
