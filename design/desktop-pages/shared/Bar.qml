// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Progress from the last reached milestone to the next one, 0 to 100.
Item {
    id: bar
    property real value: Mock.percent
    Layout.fillWidth: true
    implicitWidth: 200
    implicitHeight: 18
    Accessible.role: Accessible.ProgressBar
    Rectangle { y: 3; width: parent.width; height: 12; radius: 6; color: Mock.track }
    Rectangle {
        y: 3
        width: knob.x + 9
        height: 12
        radius: 6
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Mock.accent }
            GradientStop { position: 1; color: Mock.rose }
        }
    }
    Rectangle {
        id: knob
        x: bar.value / 100 * (bar.width - width)
        width: 18
        height: 18
        radius: 9
        color: Mock.panel
        border.width: 4
        border.color: Mock.rose
    }
}
