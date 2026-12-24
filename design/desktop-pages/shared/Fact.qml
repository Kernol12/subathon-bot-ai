// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// A small caption with its value: below it, or at the end of the same line when `across`.
GridLayout {
    id: fact
    property string label
    property string value
    property bool across: false
    property color tint: Mock.ink
    Layout.fillWidth: true
    columns: across ? 2 : 1
    columnSpacing: 16
    rowSpacing: 2
    Txt {
        Layout.fillWidth: true
        Layout.preferredWidth: 10
        size: fact.across ? 15 : 13
        soft: true
        text: fact.label
    }
    Txt {
        Layout.fillWidth: true
        Layout.preferredWidth: 12
        strong: true
        color: fact.tint
        horizontalAlignment: fact.across ? Text.AlignRight : Text.AlignLeft
        text: fact.value
    }
}
