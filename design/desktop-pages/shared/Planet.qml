// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A planet with a drawing on it. Each page has its own colours.
Item {
    id: planet
    property string page
    property string shape: page
    property bool faded: false
    readonly property var tones: ({timer: ["#c7acff", "#7b4fe0"], milestones: ["#ffd3b5", "#e25fb0"], connections: ["#83f3ec", "#5a7cf0"],
        links: ["#f2adff", "#8366ec"], settings: ["#ffe0b6", "#f08a5d"], rates: ["#a7f5d0", "#2fa7a0"], users: ["#ffb8d6", "#c04fd0"]})[page] ?? ["#c7acff", "#7b4fe0"]
    implicitWidth: 52
    implicitHeight: 52
    Canvas {
        anchors.fill: parent
        opacity: planet.faded ? 0.35 : 1
        renderTarget: Canvas.Image
        readonly property var tones: planet.tones
        onTonesChanged: requestPaint()
        onPaint: {
            const c = getContext("2d"), r = width / 2
            c.reset()
            const light = c.createLinearGradient(r * 0.4, r * 0.3, r * 1.6, r * 1.7)
            light.addColorStop(0, tones[0])
            light.addColorStop(1, tones[1])
            c.fillStyle = light
            c.beginPath()
            c.arc(r, r, r, 0, 2 * Math.PI)
            c.fill()
        }
    }
    Glyph {
        anchors.centerIn: parent
        width: parent.width * 0.46
        height: width
        shape: planet.shape
        ink: planet.faded ? Mock.soft : "#251447"
    }
}
