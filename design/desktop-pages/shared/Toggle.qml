// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// An on/off setting with its explanation.
RowLayout {
    id: toggle
    property string label
    property string hint
    property bool on: false
    spacing: 16
    Layout.fillWidth: true
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2
        Txt { visible: text.length > 0; Layout.fillWidth: true; strong: true; text: toggle.label }
        Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: toggle.hint }
    }
    Rectangle {
        implicitWidth: 46
        implicitHeight: 26
        radius: 13
        opacity: Mock.canEdit ? 1 : 0.6
        color: toggle.on ? Mock.accent : Mock.well
        border.width: activeFocus ? 2 : 1
        border.color: toggle.on ? Mock.accent : Mock.soft
        activeFocusOnTab: true
        Accessible.role: Accessible.CheckBox
        Accessible.name: toggle.label
        Accessible.checked: toggle.on
        Keys.onSpacePressed: toggle.on = !toggle.on
        HoverHandler { enabled: Mock.canEdit; cursorShape: Qt.PointingHandCursor }
        TapHandler { enabled: Mock.canEdit; onTapped: toggle.on = !toggle.on }
        Rectangle {
            x: toggle.on ? 23 : 4
            anchors.verticalCenter: parent.verticalCenter
            width: 18
            height: 18
            radius: 9
            color: toggle.on ? Mock.accentInk : Mock.soft
        }
    }
}
