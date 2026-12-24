// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Still decoration behind the shell: haze, orbits, stars and planets. It is painted once per
// size and theme. Lengths are those of a 1100 x 650 window, smaller windows crop it.
Canvas {
    id: sky
    required property bool dark
    readonly property var night: ({orbit: "#bd9aff", spark: "#fcf8ff", dust: "#ffa0c6", peach: "#ffa0c6", mint: "#83ece5"})
    readonly property var day: ({orbit: "#8864e4", spark: "#8864e4", dust: "#b8357e", peach: "#de5596", mint: "#168fa2"})

    enabled: false
    Accessible.ignored: true
    renderTarget: Canvas.Image
    onDarkChanged: requestPaint()

    function tint(color, alpha) {
        const c = Qt.color(color)
        return Qt.rgba(c.r, c.g, c.b, alpha)
    }

    function glow(ctx, x, y, radius, color, alpha) {
        const haze = ctx.createRadialGradient(x, y, 0, x, y, radius)
        haze.addColorStop(0, tint(color, alpha))
        haze.addColorStop(1, tint(color, 0))
        ctx.fillStyle = haze
        ctx.fillRect(x - radius, y - radius, 2 * radius, 2 * radius)
    }

    function disc(ctx, x, y, radius) {
        ctx.beginPath()
        ctx.arc(x, y, radius, 0, 2 * Math.PI)
    }

    function planet(ctx, x, y, radius, from, to) {
        glow(ctx, x, y, radius * 2.3, from, dark ? 0.28 : 0.16)
        const light = ctx.createLinearGradient(x - radius, y - radius, x + radius, y + radius)
        light.addColorStop(0, from)
        light.addColorStop(1, to)
        ctx.fillStyle = light
        disc(ctx, x, y, radius)
        ctx.fill()
    }

    function sparkle(ctx, x, y, reach, color) {
        ctx.fillStyle = color
        ctx.beginPath()
        ctx.moveTo(x, y - reach)
        for (const [dx, dy] of [[1, 0], [0, 1], [-1, 0], [0, -1]])
            ctx.quadraticCurveTo(x, y, x + dx * reach, y + dy * reach)
        ctx.fill()
    }

    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const tones = dark ? night : day
        const x = width / 2, y = height / 2
        glow(ctx, x, y, 520, tones.orbit, dark ? 0.2 : 0.16)
        glow(ctx, width, height, 430, tones.peach, dark ? 0.2 : 0.17)
        glow(ctx, width * 0.88, 0, 380, tones.mint, dark ? 0.12 : 0.15)

        ctx.lineWidth = 1
        ctx.strokeStyle = tint(tones.orbit, dark ? 0.42 : 0.4)
        for (const radius of [359, 461, 488]) {
            disc(ctx, x, y, radius)
            ctx.stroke()
        }
        // A fixed scatter: the same sky at every start.
        let seed = 1601
        const next = () => (seed = (seed * 1103 + 12289) % 65536) / 65536
        for (let i = 0; i < 110; ++i) {
            ctx.fillStyle = tint(i % 3 ? tones.dust : tones.orbit, 0.3 + 0.5 * next())
            disc(ctx, next() * width, next() * height, 0.7 + next())
            ctx.fill()
        }
        planet(ctx, x - 398, y - 131, 48, "#ffd3b5", "#e25fb0")
        planet(ctx, x + 326, y + 158, 32, "#83f3ec", "#8a6cf0")
        planet(ctx, x + 385, y - 243, 13, "#ffc98f", "#ff8f7d")
        for (const [dx, dy, reach] of [[-315, 65, 17], [398, -87, 20], [-458, 164, 8]])
            sparkle(ctx, x + dx, y + dy, reach, tones.spark)
    }
}
