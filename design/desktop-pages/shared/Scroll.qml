// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A column that scrolls when it does not fit. It starts at the top on every new screen.
Flickable {
    id: view
    default property alias content: column.data
    property alias gap: column.spacing
    property real side: 0
    property real foot: 28
    property real lane: 0 // free strip at the right for the scroll bar
    contentWidth: width
    contentHeight: column.implicitHeight + foot
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    interactive: contentHeight > height
    ScrollBar.vertical: ScrollBar {
        id: handle
        policy: view.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        padding: 3
        contentItem: Rectangle { implicitWidth: 6; radius: 3; color: handle.hovered || handle.pressed ? Mock.accent : Mock.line }
    }
    ColumnLayout {
        id: column
        x: view.side
        width: view.width - 2 * view.side - view.lane
        spacing: 16
    }
    Connections {
        target: Mock
        function onPageChanged() { view.contentY = 0 }
        function onViewChanged() { view.contentY = 0 }
        function onSceneChanged() { view.contentY = 0 }
    }
}
