// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The still ring around the countdown: a thin grey circle, open at the bottom, with a bright line
// from cyan to purple on it. The line is the time left as a share of the maximum, or the whole circle
// while no maximum is known. Painted only for another size, theme or degree.
Canvas {
    id: dial
    required property bool dark
    property int sweep: -1 // degrees of the line, 0 to 270; below zero: no maximum is known
    readonly property int drawn: sweep < 0 ? 270 : sweep

    enabled: false
    Accessible.ignored: true
    renderTarget: Canvas.Image
    onDarkChanged: requestPaint()
    onDrawnChanged: requestPaint()
    OrbitTones { id: tones; dark: dial.dark }

    onPaint: {
        const ctx = getContext("2d"), middle = width / 2
        const arc = (color, thick, degrees) => {
            ctx.strokeStyle = color
            ctx.lineWidth = thick
            ctx.beginPath()
            ctx.arc(middle, middle, middle - 9, 0.75 * Math.PI, (0.75 + degrees / 180) * Math.PI)
            ctx.stroke()
        }
        // Runs along the line, from cyan at the lower left to purple at its end.
        const light = alpha => {
            const gradient = ctx.createConicalGradient(middle, middle, -Math.PI / 2)
            gradient.addColorStop(0.875, Qt.alpha(tones.cyan, alpha))
            gradient.addColorStop(0.875 - dial.drawn / 360, Qt.alpha(tones.purple, alpha))
            return gradient
        }
        ctx.reset()
        ctx.lineCap = "round"
        arc(tones.track, 1.5, 270)
        if (dial.drawn === 0)
            return
        for (const thick of [16, 12, 8]) // the soft glow
            arc(light(0.1), thick, dial.drawn)
        arc(light(1), 3.5, dial.drawn)
    }
}
