// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The small line drawings, on a 24 x 24 grid.
Canvas {
    id: glyph
    property string shape
    property color ink: Mock.ink
    implicitWidth: 18
    implicitHeight: 18
    Accessible.ignored: true
    renderTarget: Canvas.Image
    onInkChanged: requestPaint()
    onShapeChanged: requestPaint()

    onPaint: {
        const c = getContext("2d")
        c.reset()
        c.scale(width / 24, height / 24)
        c.strokeStyle = c.fillStyle = ink
        c.lineWidth = 1.7
        c.lineCap = c.lineJoin = "round"
        const ring = (x, y, r) => { c.beginPath(); c.arc(x, y, r, 0, 2 * Math.PI); c.stroke() }
        const ball = (x, y, r) => { c.beginPath(); c.arc(x, y, r, 0, 2 * Math.PI); c.fill() }
        const path = (...p) => { c.beginPath(); p.forEach(([x, y], i) => i ? c.lineTo(x, y) : c.moveTo(x, y)); c.stroke() }
        const box = (x, y, w, h) => path([x, y], [x + w, y], [x + w, y + h], [x, y + h], [x, y], [x + 0.1, y])
        const draw = {
            timer: () => { ring(12, 13, 8); path([12, 13], [12, 8.5]); path([9.5, 2.5], [14.5, 2.5]) },
            milestones: () => { path([6, 21], [6, 3.5], [18, 3.5], [15, 8], [18, 12.5], [6, 12.5]) },
            connections: () => { ring(6, 12, 3.4); ring(18, 12, 3.4); path([9.5, 12], [14.5, 12]) },
            links: () => { box(3, 4.5, 18, 12.5); path([8.5, 21], [15.5, 21]); path([9.5, 8], [14.5, 10.8], [9.5, 13.5]) },
            settings: () => { path([3, 7], [12, 7]); path([18.5, 7], [21, 7]); ring(15.2, 7, 2.6)
                              path([3, 17], [5.5, 17]); path([12, 17], [21, 17]); ring(8.7, 17, 2.6) },
            rates: () => { path([4, 8], [19.5, 8], [15.5, 4]); path([20, 16], [4.5, 16], [8.5, 20]) },
            users: () => { ring(12, 7.5, 4); c.beginPath(); c.arc(12, 21.5, 7.5, Math.PI * 1.04, Math.PI * 1.96); c.stroke() },
            lock: () => { box(5, 11, 14, 9.5); c.beginPath(); c.arc(12, 9, 4.2, Math.PI, 2 * Math.PI); c.stroke(); path([7.8, 9], [7.8, 11]); path([16.2, 9], [16.2, 11]) },
            play: () => { c.beginPath(); c.moveTo(5, 2); c.lineTo(21, 12); c.lineTo(5, 22); c.fill() },
            pause: () => { c.fillRect(4, 2, 6, 20); c.fillRect(14, 2, 6, 20) },
            down: () => path([5, 9], [12, 16], [19, 9]),
            next: () => path([9, 5], [16, 12], [9, 19]),
            back: () => path([15, 5], [8, 12], [15, 19]),
            close: () => { path([6, 6], [18, 18]); path([18, 6], [6, 18]) },
            check: () => path([5, 12.5], [10, 17.5], [19, 7]),
            alert: () => { path([12, 5], [12, 13.5]); ball(12, 19, 1.5) },
            dot: () => ball(12, 12, 4)
        }[shape]
        if (draw)
            draw()
    }
}
