// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The rates in use, in both directions.
ColumnLayout {
    id: table
    property bool changeable: true // offers a manual rate for each currency
    spacing: 0
    Repeater {
        model: Mock.rates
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
                spacing: 14
                Rectangle {
                    implicitWidth: 54
                    implicitHeight: 32
                    radius: 16
                    color: Mock.lift
                    Txt { anchors.centerIn: parent; size: 14; strong: true; text: entry.modelData.code }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Txt { Layout.fillWidth: true; strong: true; text: "1 EUR = " + Mock.dec(entry.modelData.rate) + " " + entry.modelData.code }
                    Txt { Layout.fillWidth: true; size: 13; soft: true; text: "1 " + entry.modelData.code + " = " + Mock.dec(entry.modelData.back) + " EUR" }
                }
                Dot { visible: entry.modelData.manual; kind: "warn"; text: Mock.t("Manual", "Eigener Kurs") }
                Btn {
                    visible: table.changeable
                    small: true
                    edits: true
                    text: entry.modelData.manual ? Mock.t("Remove", "Entfernen") : Mock.t("Change", "Ändern")
                    onClicked: {
                        if (entry.modelData.manual) Mock.manualRate = false
                        else Mock.view = "manual"
                    }
                }
            }
        }
    }
}
