// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The ring around the countdown. It is an ornament and shows no progress.
Item {
    id: dial
    property bool moons: true
    property real clockSize: width * 0.152
    implicitWidth: 460
    implicitHeight: width

    Canvas {
        anchors.fill: parent
        renderTarget: Canvas.Image
        readonly property bool dark: Mock.dark
        onDarkChanged: requestPaint()
        onPaint: {
            const c = getContext("2d"), round = 2 * Math.PI
            const mint = dark ? "#83ece5" : "#168fa2", violet = dark ? "#bd9aff" : "#8864e4", pink = dark ? "#ffa0c6" : "#de5596"
            const disc = (x, y, r, fill) => { c.fillStyle = fill; c.beginPath(); c.arc(x, y, r, 0, round); c.fill() }
            const mix = (x1, y1, x2, y2, ...colors) => {
                const g = c.createLinearGradient(x1, y1, x2, y2)
                colors.forEach((color, i) => g.addColorStop(i / (colors.length - 1), color))
                return g
            }
            c.reset()
            c.scale(width / 460, height / 460)
            c.translate(230, 230)
            c.strokeStyle = violet
            c.lineWidth = 1.2
            for (const [r, alpha] of [[222, 0.27], [202, 0.42]]) {
                c.globalAlpha = alpha
                c.beginPath()
                c.arc(0, 0, r, 0, round)
                c.stroke()
            }
            c.globalAlpha = 1
            const rim = mix(-167, -156, 116, 165, mint, violet, pink)
            disc(0, 0, 184.5, rim)
            disc(0, 0, 179.5, dark ? "#211942" : "#faf7ff")
            for (let i = 0; i < 120; ++i)
                disc(193 * Math.sin(i * Math.PI / 60), -193 * Math.cos(i * Math.PI / 60), i % 5 ? 1.4 : 2.7, rim)
            if (!dial.moons)
                return
            for (const [x, y, r, from, to] of [[157, -157, 19, "#ffe0b6", "#ef62bb"], [-187, 77, 12, "#91ffea", "#6872ea"], [154, 131, 8, "#f2adff", "#8366ec"]])
                disc(x, y, r, mix(x - r, y - r, x + r, y + r, from, to))
        }
    }
    Column {
        anchors.centerIn: parent
        width: parent.width * 0.68
        spacing: dial.width * 0.012
        Txt {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            caps: true
            text: !Mock.server ? Mock.t("Last known time", "Letzte bekannte Zeit") : Mock.t("Time left", "Restzeit")
        }
        Txt {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.NoWrap
            text: Mock.clock
            size: dial.clockSize
            bold: true
            font.letterSpacing: -dial.clockSize * 0.028
            color: Mock.server ? Mock.ink : Mock.soft
        }
        Txt {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            strong: true
            size: Math.max(15, dial.width * 0.04)
            color: Mock.timerTone
            text: Mock.timerWord
        }
    }
}
