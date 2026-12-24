// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Who changed what and when, newest first, along an orbit line.
ColumnLayout {
    id: list
    property int most: 99
    property bool tight: width < 620
    spacing: 0
    Repeater {
        model: Mock.changes.slice(0, list.most)
        RowLayout {
            id: entry
            required property var modelData
            required property int index
            Layout.fillWidth: true
            spacing: 16
            Txt { visible: !list.tight; Layout.preferredWidth: 104; size: 14; soft: true; text: entry.modelData.when }
            Item {
                Layout.fillHeight: true
                implicitWidth: 14
                implicitHeight: 54
                Rectangle {
                    x: 6
                    y: entry.index === 0 ? parent.height / 2 : 0
                    width: 2
                    height: entry.index === 0 || entry.index === Math.min(list.most, Mock.changes.length) - 1 ? parent.height / 2 : parent.height
                    color: Mock.line
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: 12
                    height: 12
                    radius: 6
                    color: entry.index === 0 ? Mock.rose : Mock.panel
                    border.width: 2
                    border.color: entry.index === 0 ? Mock.rose : Mock.accent
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: 9
                Layout.bottomMargin: 9
                spacing: 1
                Txt { Layout.fillWidth: true; strong: true; text: entry.modelData.what }
                Txt { Layout.fillWidth: true; size: 13; soft: true; text: entry.modelData.more }
                Txt { visible: list.tight; Layout.fillWidth: true; size: 13; soft: true; text: entry.modelData.who + " · " + entry.modelData.when }
            }
            Txt { visible: !list.tight; Layout.preferredWidth: 140; horizontalAlignment: Text.AlignRight; size: 14; text: entry.modelData.who }
        }
    }
}
