// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The gradient of the main button and of the filled part of a bar: a bright thin edge from
// cyan to purple around a muted fill.
Rectangle {
    radius: 6
    gradient: Gradient {
        orientation: Gradient.Horizontal
        GradientStop { position: 0; color: tones.cyan }
        GradientStop { position: 1; color: tones.purple }
    }
    OrbitTones { id: tones; dark: palette.window.hslLightness < 0.5 }
    Rectangle {
        anchors.fill: parent
        anchors.margins: 1.5
        radius: 4.5
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: tones.cyanDim }
            GradientStop { position: 1; color: tones.purpleDim }
        }
    }
}
