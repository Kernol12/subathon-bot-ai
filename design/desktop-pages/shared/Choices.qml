// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// One of a few answers, each with its consequence: [{name, note}].
ColumnLayout {
    id: group
    property string label
    property var choices: []
    property int current: 0
    spacing: 2
    Layout.fillWidth: true

    Txt { visible: group.label.length > 0; Layout.fillWidth: true; Layout.bottomMargin: 2; strong: true; text: group.label }
    Repeater {
        model: group.choices
        Rectangle {
            id: option
            required property var modelData
            required property int index
            readonly property bool chosen: group.current === index
            Layout.fillWidth: true
            implicitHeight: words.implicitHeight + 12
            radius: Mock.corner
            color: hover.hovered && Mock.canEdit ? Mock.lift : "transparent"
            border.width: activeFocus ? 2 : 0
            border.color: Mock.accent
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.name
            Accessible.checked: chosen
            Keys.onSpacePressed: if (Mock.canEdit) group.current = index
            HoverHandler { id: hover; enabled: Mock.canEdit; cursorShape: Qt.PointingHandCursor }
            TapHandler { enabled: Mock.canEdit; onTapped: group.current = option.index }
            Rectangle {
                x: 6
                y: 7
                width: 16
                height: 16
                radius: 8
                color: "transparent"
                border.width: option.chosen ? 5 : 1
                border.color: option.chosen && Mock.canEdit ? Mock.accent : Mock.edge
            }
            ColumnLayout {
                id: words
                x: 32
                y: 6
                width: parent.width - 38
                spacing: 1
                Txt { Layout.fillWidth: true; soft: !Mock.canEdit; text: option.modelData.name }
                Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: option.modelData.note ?? "" }
            }
        }
    }
}
