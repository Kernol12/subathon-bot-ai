// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The time left in one line, for every page but the timer.
Row {
    spacing: 10
    Txt { anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.NoWrap; size: 18; bold: true; text: Mock.clock; color: Mock.server ? Mock.ink : Mock.soft }
    Txt { anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.NoWrap; size: 13; strong: true; color: Mock.timerTone; text: Mock.timerWord }
}
