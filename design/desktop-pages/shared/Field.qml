// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A labelled input. A `secret` one is masked and has no button that shows it.
ColumnLayout {
    id: field
    property string label
    property string hint
    property string error
    property string unit
    property bool secret: false
    property alias text: input.text
    property alias placeholder: input.placeholderText
    signal edited()
    spacing: 6
    Layout.fillWidth: true

    Txt { Layout.fillWidth: true; size: 14; strong: true; text: field.label }
    TextField {
        id: input
        Layout.fillWidth: true
        implicitWidth: 120
        implicitHeight: 44
        enabled: Mock.canEdit
        leftPadding: 15
        rightPadding: field.unit ? unit.width + 24 : 15
        font.pixelSize: 15
        color: enabled ? Mock.ink : Mock.soft
        placeholderTextColor: Mock.soft
        selectionColor: Mock.accent
        selectedTextColor: Mock.accentInk
        echoMode: field.secret ? TextInput.Password : TextInput.Normal
        Accessible.name: field.label
        onTextEdited: field.edited()
        onTextChanged: if (!activeFocus) cursorPosition = 0 // a long text shows its beginning
        background: Rectangle {
            radius: 16
            color: Mock.well
            border.width: input.activeFocus || field.error ? 2 : 1
            border.color: field.error ? Mock.bad : input.activeFocus ? Mock.accent : Mock.line
        }
        Txt {
            id: unit
            visible: field.unit.length > 0
            soft: true
            text: field.unit
            anchors { right: parent.right; rightMargin: 15; verticalCenter: parent.verticalCenter }
        }
    }
    Txt {
        visible: field.error.length > 0
        Layout.fillWidth: true
        size: 14
        color: Mock.bad
        strong: true
        text: field.error
    }
    Txt { visible: field.hint.length > 0 && !field.error; Layout.fillWidth: true; size: 13; soft: true; text: field.hint }
}
