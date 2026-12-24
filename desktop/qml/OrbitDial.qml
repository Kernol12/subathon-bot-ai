// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The still ring around the countdown: an opaque face with a mint, violet and pink rim, minute
// dots, orbits and planets. It shows no progress and is painted once per size and theme.
// Lengths are those of a 460 x 460 dial around its centre.
Canvas {
    id: dial
    required property bool dark

    enabled: false
    Accessible.ignored: true
    renderTarget: Canvas.Image
    onDarkChanged: requestPaint()

    onPaint: {
        const ctx = getContext("2d")
        const mint = dark ? "#83ece5" : "#168fa2", violet = dark ? "#bd9aff" : "#8864e4"
        const pink = dark ? "#ffa0c6" : "#de5596"
        const disc = (x, y, radius, fill) => {
            ctx.fillStyle = fill
            ctx.beginPath()
            ctx.arc(x, y, radius, 0, 2 * Math.PI)
            ctx.fill()
        }
        const blend = (gradient, ...colors) => {
            colors.forEach((color, i) => gradient.addColorStop(i / (colors.length - 1), color))
            return gradient
        }
        ctx.reset()
        ctx.scale(width / 460, height / 460)
        ctx.translate(230, 230)

        ctx.strokeStyle = violet
        for (const [radius, alpha] of [[222, 0.27], [202, 0.42]]) {
            ctx.globalAlpha = alpha
            ctx.lineWidth = 1.2
            ctx.beginPath()
            ctx.arc(0, 0, radius, 0, 2 * Math.PI)
            ctx.stroke()
        }
        ctx.globalAlpha = 1
        const rim = blend(ctx.createLinearGradient(-167, -156, 116, 165), mint, violet, pink)
        disc(0, 0, 184.5, rim)
        disc(0, 0, 179.5, dark ? "#211942" : "#faf7ff")
        for (let i = 0; i < 120; ++i) {
            const turn = i * Math.PI / 60
            disc(193 * Math.sin(turn), -193 * Math.cos(turn), i % 5 ? 1.4 : 2.7, rim)
        }
        for (const [x, y, radius, from, to] of [[157, -157, 19, "#ffe0b6", "#ef62bb"], [-187, 77, 12, "#91ffea", "#6872ea"],
                                                [154, 131, 8, "#f2adff", "#8366ec"]])
            disc(x, y, radius, blend(ctx.createLinearGradient(x - radius, y - radius, x + radius, y + radius), from, to))
        ctx.fillStyle = dark ? "#fcf8ff" : violet
        for (const [x, y, reach] of [[-206, -122, 13], [214, 74, 10]]) {
            ctx.beginPath()
            ctx.moveTo(x, y - reach)
            for (const [dx, dy] of [[1, 0], [0, 1], [-1, 0], [0, -1]])
                ctx.quadraticCurveTo(x, y, x + dx * reach, y + dy * reach)
            ctx.fill()
        }
    }
}
