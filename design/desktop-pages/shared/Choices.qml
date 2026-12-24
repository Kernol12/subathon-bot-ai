// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// One of a few answers, each with its consequence: [{name, note}].
ColumnLayout {
    id: group
    property string label
    property var choices: []
    property int current: 0
    spacing: 8
    Layout.fillWidth: true

    Txt { visible: group.label.length > 0; Layout.fillWidth: true; size: 14; strong: true; text: group.label }
    Repeater {
        model: group.choices
        Rectangle {
            id: option
            required property var modelData
            required property int index
            readonly property bool chosen: group.current === index
            Layout.fillWidth: true
            implicitHeight: words.implicitHeight + 22
            radius: 16
            color: chosen ? Mock.lift : Mock.well
            border.width: chosen || activeFocus ? 2 : 1
            border.color: chosen || activeFocus || hover.hovered ? Mock.accent : Mock.line
            opacity: Mock.canEdit ? 1 : 0.6
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.name
            Keys.onSpacePressed: group.current = index
            HoverHandler { id: hover; enabled: Mock.canEdit; cursorShape: Qt.PointingHandCursor }
            TapHandler { enabled: Mock.canEdit; onTapped: group.current = option.index }
            Rectangle {
                x: 15
                y: 14
                width: 18
                height: 18
                radius: 9
                color: "transparent"
                border.width: 2
                border.color: option.chosen ? Mock.accent : Mock.soft
                Rectangle { visible: option.chosen; anchors.centerIn: parent; width: 8; height: 8; radius: 4; color: Mock.accent }
            }
            ColumnLayout {
                id: words
                x: 46
                y: 11
                width: parent.width - 62
                spacing: 1
                Txt { Layout.fillWidth: true; strong: true; text: option.modelData.name }
                Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: option.modelData.note ?? "" }
            }
        }
    }
}
