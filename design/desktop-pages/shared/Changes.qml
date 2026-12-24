// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Who changed what and when, newest first.
ColumnLayout {
    id: list
    property bool tight: width < 560
    spacing: 0
    Repeater {
        model: Mock.changes
        ColumnLayout {
            id: entry
            required property var modelData
            required property int index
            Layout.fillWidth: true
            spacing: 0
            Hairline { visible: entry.index > 0 }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 8
                Layout.bottomMargin: 8
                spacing: 12
                Txt { visible: !list.tight; Layout.preferredWidth: 96; size: 13; soft: true; text: entry.modelData.when }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Txt { Layout.fillWidth: true; strong: true; text: entry.modelData.what }
                    Txt { Layout.fillWidth: true; size: 13; soft: true; text: entry.modelData.more }
                    Txt { visible: list.tight; Layout.fillWidth: true; size: 13; soft: true; text: entry.modelData.who + " · " + entry.modelData.when }
                }
                Txt { visible: !list.tight; Layout.preferredWidth: 130; horizontalAlignment: Text.AlignRight; text: entry.modelData.who }
            }
        }
    }
}
