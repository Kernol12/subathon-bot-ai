// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The time left inside a ring. The bright line shows its share of the maximum time left.
Item {
    id: dial
    implicitWidth: 260
    implicitHeight: Math.round(width * 0.88)

    Ring { anchors.fill: parent; part: Mock.timerPart }
    Column {
        anchors { horizontalCenter: parent.horizontalCenter; verticalCenter: parent.top; verticalCenterOffset: dial.width / 2 }
        width: parent.width * 0.8
        spacing: 2
        Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; group: true; text: Mock.timerCaption }
        Txt {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.NoWrap
            text: Mock.clock
            size: Math.round(dial.width * 0.175)
            bold: true
            color: Mock.server ? Mock.ink : Mock.soft
        }
        Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; strong: true; color: Mock.timerTone; text: Mock.timerWord }
        Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; size: 13; soft: true; text: Mock.timerMost }
    }
}
