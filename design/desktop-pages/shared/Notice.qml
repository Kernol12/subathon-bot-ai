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
    readonly property bool narrow: width < 460

    implicitHeight: grid.implicitHeight + 20
    radius: Mock.corner
    color: Mock.panel
    border.color: tint
    GridLayout {
        id: grid
        x: 12
        y: 10
        width: parent.width - 24
        columns: notice.narrow ? 1 : 2
        columnSpacing: 20
        rowSpacing: 10
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Txt { visible: notice.title.length > 0; Layout.fillWidth: true; strong: true; color: notice.tint; text: notice.title }
            Txt { visible: notice.text.length > 0; Layout.fillWidth: true; text: notice.text }
        }
        Btn {
            visible: notice.action.length > 0
            small: true
            text: notice.action
            onClicked: notice.pressed()
        }
    }
}
