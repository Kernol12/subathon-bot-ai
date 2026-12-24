// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The rounded opaque card. Its content is stacked.
Rectangle {
    id: panel
    default property alias content: stack.data
    property real pad: 26
    property alias gap: stack.spacing
    implicitWidth: 320
    implicitHeight: stack.implicitHeight + 2 * pad
    radius: 26
    color: Mock.panel
    border.color: Mock.line
    ColumnLayout {
        id: stack
        x: panel.pad
        y: panel.pad
        width: panel.width - 2 * panel.pad
        spacing: 14
    }
}
