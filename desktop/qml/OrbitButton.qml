// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// Pill button: filled with the accent as the primary action or a checked choice, otherwise
// outlined. The colours are the window's palette roles, see ShellWindow.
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
        color: control.filled ? control.palette.highlightedText : control.palette.buttonText
    }
    background: Rectangle {
        implicitHeight: control.compact ? 38 : 48
        radius: Math.min(height / 2, 25)
        color: control.filled ? control.palette.highlight
             : control.enabled ? control.palette.alternateBase : control.palette.base
        border.width: control.down ? 2 : 1
        border.color: control.enabled && control.hovered ? control.palette.windowText : control.palette.mid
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
