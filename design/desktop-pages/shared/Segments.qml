// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A few words side by side, one of them chosen.
Rectangle {
    id: bar
    property var choices: []
    property int current: 0
    property bool fill: false // share the given width equally
    signal chosen(int index)
    implicitWidth: line.implicitWidth + 4
    implicitHeight: 28
    radius: Mock.corner
    color: Mock.well
    border.color: Mock.line
    Row {
        id: line
        x: 2
        y: 2
        Repeater {
            model: bar.choices
            Rectangle {
                id: segment
                required property string modelData
                required property int index
                readonly property bool on: bar.current === index
                width: bar.fill ? (bar.width - 4) / bar.choices.length : word.implicitWidth + 24
                height: bar.height - 4
                radius: Mock.corner - 2
                color: on || hover.hovered ? Mock.lift : "transparent"
                border.width: activeFocus ? 2 : on ? 1 : 0
                border.color: activeFocus ? Mock.accent : Mock.edge
                activeFocusOnTab: true
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData
                Accessible.checked: on
                Keys.onSpacePressed: bar.chosen(index)
                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: bar.chosen(segment.index) }
                Txt { id: word; anchors.centerIn: parent; size: 13; wrapMode: Text.NoWrap; strong: segment.on; soft: !segment.on; text: segment.modelData }
            }
        }
    }
}
