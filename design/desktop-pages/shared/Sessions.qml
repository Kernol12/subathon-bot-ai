// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Everyone who is signed in now.
ColumnLayout {
    id: list
    property bool tight: width < 620
    spacing: 0
    Repeater {
        model: Mock.sessions
        ColumnLayout {
            id: entry
            required property var modelData
            required property int index
            Layout.fillWidth: true
            spacing: 0
            Hairline { visible: entry.index > 0 }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 12
                Layout.bottomMargin: 12
                spacing: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 10
                    spacing: 1
                    Txt { Layout.fillWidth: true; strong: true; text: entry.modelData.who }
                    Txt { Layout.fillWidth: true; size: 13; soft: true; text: entry.modelData.where + (list.tight ? " · " + Mock.t("since %1", "seit %1").arg(entry.modelData.since) : "") }
                }
                Fact { visible: !list.tight; Layout.preferredWidth: 8; label: Mock.t("Signed in", "Angemeldet"); value: entry.modelData.since }
                Fact { visible: !list.tight; Layout.preferredWidth: 8; label: Mock.t("Ends at the latest", "Endet spätestens"); value: entry.modelData.until }
                Item {
                    implicitWidth: Math.max(way.implicitWidth, here.implicitWidth)
                    implicitHeight: 36
                    Btn { id: way; visible: !entry.modelData.own; anchors.right: parent.right; small: true; edits: true; kind: "danger"; text: Mock.t("Sign out", "Abmelden") }
                    Dot { id: here; visible: entry.modelData.own; anchors { right: parent.right; verticalCenter: parent.verticalCenter } text: Mock.t("This one", "Diese hier") }
                }
            }
        }
    }
}
