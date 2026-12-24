// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The still sky: haze, orbits around (centerX, centerY), dust, sparkles and planets.
Canvas {
    id: sky
    property real centerX: width / 2
    property real centerY: height / 2
    property var orbits: [380, 470, 498]
    property var planets: []   // [x, y, radius, from, to]
    property var sparkles: []  // [x, y, reach]
    readonly property bool dark: Mock.dark
    enabled: false
    Accessible.ignored: true
    renderTarget: Canvas.Image
    onDarkChanged: requestPaint()
    onCenterXChanged: requestPaint()
    onCenterYChanged: requestPaint()
    onOrbitsChanged: requestPaint()
    onPlanetsChanged: requestPaint()
    onSparklesChanged: requestPaint()

    onPaint: {
        const c = getContext("2d"), round = 2 * Math.PI
        const tint = (color, alpha) => { const k = Qt.color(color); return Qt.rgba(k.r, k.g, k.b, alpha) }
        const glow = (x, y, r, color, alpha) => {
            const haze = c.createRadialGradient(x, y, 0, x, y, r)
            haze.addColorStop(0, tint(color, alpha))
            haze.addColorStop(1, tint(color, 0))
            c.fillStyle = haze
            c.fillRect(x - r, y - r, 2 * r, 2 * r)
        }
        const orbit = dark ? "#bd9aff" : "#8864e4", mint = dark ? "#83ece5" : "#168fa2"
        const peach = dark ? "#ffa0c6" : "#de5596", dust = dark ? "#ffa0c6" : "#b8357e"
        c.reset()
        glow(centerX, centerY, 520, orbit, dark ? 0.2 : 0.15)
        glow(width, height, 430, peach, dark ? 0.18 : 0.15)
        glow(width * 0.88, 0, 380, mint, dark ? 0.12 : 0.14)
        c.lineWidth = 1
        c.strokeStyle = tint(orbit, dark ? 0.36 : 0.36)
        for (const r of orbits) {
            c.beginPath()
            c.arc(centerX, centerY, r, 0, round)
            c.stroke()
        }
        let seed = 1650
        const next = () => (seed = (seed * 1103 + 12289) % 65536) / 65536
        for (let i = 0; i < 110; ++i) {
            c.fillStyle = tint(i % 3 ? dust : orbit, 0.25 + 0.45 * next())
            c.beginPath()
            c.arc(next() * width, next() * height, 0.7 + next() * 0.9, 0, round)
            c.fill()
        }
        for (const [x, y, r, from, to] of planets) {
            glow(x, y, r * 2.3, from, dark ? 0.26 : 0.16)
            const light = c.createLinearGradient(x - r, y - r, x + r, y + r)
            light.addColorStop(0, from)
            light.addColorStop(1, to)
            c.fillStyle = light
            c.beginPath()
            c.arc(x, y, r, 0, round)
            c.fill()
        }
        c.fillStyle = dark ? "#fcf8ff" : "#8864e4"
        for (const [x, y, reach] of sparkles) {
            c.beginPath()
            c.moveTo(x, y - reach)
            for (const [dx, dy] of [[1, 0], [0, 1], [-1, 0], [0, -1]])
                c.quadraticCurveTo(x, y, x + dx * reach, y + dy * reach)
            c.fill()
        }
    }
}
