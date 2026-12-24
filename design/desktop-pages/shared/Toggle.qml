// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// An on/off setting with its explanation.
RowLayout {
    id: toggle
    property string label
    property string hint
    property bool on: false
    property bool always: false // works without a signed-in person
    readonly property bool open: always || Mock.canEdit
    spacing: 12
    Layout.fillWidth: true
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 1
        Txt { visible: text.length > 0; Layout.fillWidth: true; strong: true; text: toggle.label }
        Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: toggle.hint }
    }
    Rectangle {
        implicitWidth: 34
        implicitHeight: 18
        radius: 9
        color: toggle.on ? (toggle.open ? Mock.accent : Mock.track) : "transparent"
        border.width: activeFocus ? 2 : toggle.on ? 0 : 1
        border.color: activeFocus ? Mock.accent : Mock.edge
        activeFocusOnTab: true
        Accessible.role: Accessible.CheckBox
        Accessible.name: toggle.label
        Accessible.checked: toggle.on
        Keys.onSpacePressed: if (toggle.open) toggle.on = !toggle.on
        HoverHandler { enabled: toggle.open; cursorShape: Qt.PointingHandCursor }
        TapHandler { enabled: toggle.open; onTapped: toggle.on = !toggle.on }
        Rectangle {
            x: toggle.on ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 12
            height: 12
            radius: 6
            color: toggle.on ? Mock.panel : Mock.edge
        }
    }
}
