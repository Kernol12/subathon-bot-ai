// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// A button: with the gradient as the primary action, otherwise outlined; a checked choice has a
// flat fill. The other colours are the window's palette roles, see ShellWindow.
Button {
    id: control
    property bool primary: true
    property bool compact: false
    readonly property bool filled: enabled && (checkable ? checked : primary)

    padding: compact ? 9 : 12
    horizontalPadding: compact ? 14 : 22
    font.pixelSize: compact ? 14 : 16
    font.bold: true
    Accessible.name: text

    contentItem: Text {
        text: control.text
        textFormat: Text.PlainText
        font: control.font
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: !control.enabled || control.checkable && !control.checked ? control.palette.placeholderText
                                                                         : control.palette.buttonText
    }
    background: Rectangle {
        readonly property bool main: control.filled && !control.checkable
        implicitHeight: control.compact ? 38 : 48
        radius: 6
        color: !main && control.enabled && (control.hovered || control.filled) ? control.palette.button
                                                                               : "transparent"
        border.width: main ? 0 : control.down ? 2 : 1
        border.color: control.enabled && (control.filled || !control.checkable) ? control.palette.mid
                                                                                : control.palette.midlight
        OrbitGlow {
            visible: parent.main
            anchors.fill: parent
            // The answer to the pointer, over the gradient.
            Rectangle {
                visible: control.hovered || control.down
                anchors.fill: parent
                radius: parent.radius
                color: "transparent"
                border.width: control.down ? 2 : 1
                border.color: control.palette.buttonText
            }
        }
        Rectangle {
            visible: control.visualFocus
            anchors.fill: parent
            anchors.margins: -4
            radius: parent.radius + 4
            color: "transparent"
            border.width: 2
            border.color: control.palette.highlight
        }
    }
}
