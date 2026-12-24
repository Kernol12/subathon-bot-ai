// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// A message in the page: what happened, what it means and at most one action.
Rectangle {
    id: notice
    property string kind: "info" // info, good, warn, bad
    property string title
    property string text
    property string action
    signal pressed()
    readonly property color tint: ({info: Mock.accent, good: Mock.good, warn: Mock.warn, bad: Mock.bad})[kind]
    readonly property bool narrow: width < 520

    implicitHeight: grid.implicitHeight + 28
    radius: 18
    color: Mock.tone(Qt.tint(Mock.panel, Qt.rgba(tint.r, tint.g, tint.b, 0.1)), Qt.tint(Mock.panel, Qt.rgba(tint.r, tint.g, tint.b, 0.06)))
    border.color: Qt.rgba(tint.r, tint.g, tint.b, 0.55)
    GridLayout {
        id: grid
        x: 18
        y: 14
        width: parent.width - 36
        columns: notice.narrow ? 1 : 2
        columnSpacing: 20
        rowSpacing: 10
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3
            Txt { visible: notice.title.length > 0; Layout.fillWidth: true; strong: true; color: notice.tint; text: notice.title }
            Txt { visible: notice.text.length > 0; Layout.fillWidth: true; size: 14; text: notice.text }
        }
        Btn {
            visible: notice.action.length > 0
            small: true
            text: notice.action
            onClicked: notice.pressed()
        }
    }
}
