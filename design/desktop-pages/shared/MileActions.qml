// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The actions of one milestone, in their order.
ColumnLayout {
    id: list
    required property var mile
    spacing: 8
    Repeater {
        model: list.mile.actions
        RowLayout {
            id: step
            required property string modelData
            required property int index
            spacing: 12
            Rectangle {
                Layout.alignment: Qt.AlignTop
                implicitWidth: 22
                implicitHeight: 22
                radius: 11
                color: Mock.lift
                Txt { anchors.centerIn: parent; size: 12; strong: true; text: step.index + 1 }
            }
            Txt { Layout.fillWidth: true; text: step.modelData }
            Txt { visible: list.mile.state === "done"; size: 13; color: Mock.good; strong: true; text: Mock.t("Done", "Erledigt") }
        }
    }
}
