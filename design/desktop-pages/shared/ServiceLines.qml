// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The state of both services, one line each.
ColumnLayout {
    spacing: 6
    Layout.fillWidth: true
    Repeater {
        model: Mock.services
        RowLayout {
            id: line
            required property var modelData
            Layout.fillWidth: true
            Txt { Layout.fillWidth: true; text: line.modelData.name }
            Dot { kind: Mock.serviceKind(line.modelData.state); text: Mock.serviceWord(line.modelData.state) }
        }
    }
}
