// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A row of short choices in one pill.
Rectangle {
    id: bar
    property var choices: []
    property int current: 0
    property real size: 14
    property bool fill: false // share the given width equally
    signal chosen(int index)
    implicitWidth: line.implicitWidth + 8
    implicitHeight: size + 24
    radius: height / 2
    color: Mock.well
    border.color: Mock.line
    Row {
        id: line
        x: 4
        y: 4
        Repeater {
            model: bar.choices
            Rectangle {
                id: segment
                required property string modelData
                required property int index
                readonly property bool on: bar.current === index
                width: bar.fill ? (bar.width - 8) / bar.choices.length : word.implicitWidth + bar.size * 2
                height: bar.height - 8
                radius: height / 2
                color: on ? Mock.accent : hover.hovered ? Mock.lift : "transparent"
                border.width: activeFocus ? 2 : 0
                border.color: Mock.rose
                activeFocusOnTab: true
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData
                Keys.onSpacePressed: bar.chosen(index)
                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: bar.chosen(segment.index) }
                Text {
                    id: word
                    anchors.centerIn: parent
                    text: segment.modelData
                    textFormat: Text.PlainText
                    font.pixelSize: bar.size
                    font.weight: Font.DemiBold
                    color: segment.on ? Mock.accentInk : Mock.ink
                }
            }
        }
    }
}
