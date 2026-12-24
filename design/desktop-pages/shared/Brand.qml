// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The ringed planet and the working title.
Row {
    id: brand
    property real size: 23
    spacing: 14
    Item {
        anchors.verticalCenter: parent.verticalCenter
        width: 34
        height: 28
        Rectangle { anchors.centerIn: parent; width: 25; height: 25; radius: 13; color: Mock.accent }
        Rectangle {
            anchors.centerIn: parent
            width: 37
            height: 13
            radius: 6.5
            rotation: -24
            color: "transparent"
            border.width: 2
            border.color: Mock.rose
        }
    }
    Text {
        anchors.verticalCenter: parent.verticalCenter
        text: "Subathon"
        color: Mock.ink
        font.pixelSize: brand.size
        font.bold: true
    }
}
