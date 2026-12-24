// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A thin grey ring that is open at the bottom. The bright line shows how much is reached, 0 to 1.
Canvas {
    property real part: 0
    renderTarget: Canvas.Image
    implicitWidth: 260
    implicitHeight: Math.round(width * 0.88) // the middle of the ring is at half its width
    readonly property color base: Mock.track
    onPartChanged: requestPaint()
    onBaseChanged: requestPaint()
    onPaint: {
        const c = getContext("2d"), r = width / 2 - 9, begin = 0.75 * Math.PI, sweep = 1.5 * Math.PI
        const arc = (to, color, thick) => {
            c.strokeStyle = color
            c.lineWidth = thick
            c.beginPath()
            c.arc(width / 2, width / 2, r, begin, begin + to * sweep)
            c.stroke()
        }
        // Runs along the line, from cyan at its start to purple at its end.
        const light = alpha => {
            const g = c.createConicalGradient(width / 2, width / 2, -Math.PI / 2)
            g.addColorStop(0.875, Qt.rgba(Mock.cyan.r, Mock.cyan.g, Mock.cyan.b, alpha))
            g.addColorStop(0.875 - 0.75 * part, Qt.rgba(Mock.purple.r, Mock.purple.g, Mock.purple.b, alpha))
            return g
        }
        c.reset()
        c.lineCap = "round"
        arc(1, base, 1.5)
        if (part <= 0)
            return
        for (const thick of [16, 12, 8]) // the soft glow
            arc(part, light(0.1), thick)
        arc(part, light(1), 3.5)
    }
}
