// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// One group on the page: a flat surface with a thin outline. Its content is stacked.
Rectangle {
    id: panel
    default property alias content: stack.data
    property real pad: 16
    property alias gap: stack.spacing
    property bool stretch: false // the content uses the whole height, for buttons at the bottom
    implicitWidth: 280
    implicitHeight: stack.implicitHeight + 2 * pad
    radius: Mock.corner + 2
    color: Mock.panel
    border.color: Mock.line
    ColumnLayout {
        id: stack
        x: panel.pad
        y: panel.pad
        width: panel.width - 2 * panel.pad
        height: panel.stretch ? panel.height - 2 * panel.pad : implicitHeight
        spacing: 10
    }
}
