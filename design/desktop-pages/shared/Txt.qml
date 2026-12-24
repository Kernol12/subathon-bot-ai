// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Body text. `group` is the small heading above a group.
Text {
    property bool soft: false
    property bool group: false
    property bool strong: false
    property bool bold: false
    property real size: group ? 13 : 14
    textFormat: Text.PlainText
    wrapMode: Text.Wrap
    color: soft || group ? Mock.soft : Mock.ink
    font.pixelSize: size
    font.weight: bold ? Font.Bold : strong || group ? Font.DemiBold : Font.Normal
}
