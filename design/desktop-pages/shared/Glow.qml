// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The dark fill of the gradient with its bright thin edge: the filled part of a bar, the main button.
Canvas {
    id: glow
    renderTarget: Canvas.Image
    readonly property bool dark: Mock.dark
    onDarkChanged: requestPaint()
    onPaint: {
        const c = getContext("2d")
        const across = (from, to) => {
            const g = c.createLinearGradient(0, 0, width, 0)
            g.addColorStop(0, from)
            g.addColorStop(1, to)
            return g
        }
        c.reset()
        c.beginPath()
        c.roundedRect(0.75, 0.75, width - 1.5, height - 1.5, Mock.corner - 0.75, Mock.corner - 0.75)
        c.fillStyle = across(Mock.cyanDim, Mock.purpleDim)
        c.fill()
        c.strokeStyle = across(Mock.cyan, Mock.purple)
        c.lineWidth = 1.5
        c.stroke()
    }
}
