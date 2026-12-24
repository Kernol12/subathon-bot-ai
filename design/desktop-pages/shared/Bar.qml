// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The way to the next milestone, 0 to 100, with the number at its right end.
RowLayout {
    id: bar
    property real value: Mock.percent
    spacing: 10
    Layout.fillWidth: true
    Accessible.role: Accessible.ProgressBar
    Rectangle {
        Layout.fillWidth: true
        implicitWidth: 100
        implicitHeight: 18
        radius: Mock.corner
        color: "transparent"
        border.color: Mock.track
        Glow { visible: bar.value > 0; width: Math.max(14, bar.value / 100 * parent.width); height: parent.height }
    }
    Txt { strong: true; text: Mock.pct(bar.value) }
}
