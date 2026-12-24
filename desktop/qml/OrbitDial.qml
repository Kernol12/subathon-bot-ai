// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The still ring around the countdown: a thin grey circle, open at the bottom, with a bright line
// from cyan to purple on it. The line covers the whole circle and shows no progress, because the
// server sends no maximum time. Painted once per size and theme.
Canvas {
    id: dial
    required property bool dark

    enabled: false
    Accessible.ignored: true
    renderTarget: Canvas.Image
    onDarkChanged: requestPaint()
    OrbitTones { id: tones; dark: dial.dark }

    onPaint: {
        const ctx = getContext("2d"), middle = width / 2
        const arc = (color, thick) => {
            ctx.strokeStyle = color
            ctx.lineWidth = thick
            ctx.beginPath()
            ctx.arc(middle, middle, middle - 9, 0.75 * Math.PI, 2.25 * Math.PI)
            ctx.stroke()
        }
        // Runs along the line, from cyan at the lower left to purple at the lower right.
        const light = alpha => {
            const gradient = ctx.createConicalGradient(middle, middle, -Math.PI / 2)
            gradient.addColorStop(0.875, Qt.alpha(tones.cyan, alpha))
            gradient.addColorStop(0.125, Qt.alpha(tones.purple, alpha))
            return gradient
        }
        ctx.reset()
        ctx.lineCap = "round"
        arc(tones.track, 1.5)
        for (const thick of [16, 12, 8]) // the soft glow
            arc(light(0.1), thick)
        arc(light(1), 3.5)
    }
}
