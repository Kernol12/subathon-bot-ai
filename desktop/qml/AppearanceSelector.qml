// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The three appearance choices in AppearanceModel order: System, Light, Dark. Choosing one
// sets `appearance.appearance`, which applies immediately. With `room` they fill that width up to a few
// pixels: with a fraction in the padding, rounding could leave a word less than its width and break it.
Row {
    id: selector
    property var appearance: null
    property real room: 0

    readonly property var labels: [qsTrId("appearance.system"), qsTrId("appearance.light"),
                                   qsTrId("appearance.dark")]
    readonly property real words: labels.reduce((sum, label) => sum + Math.ceil(metrics.advanceWidth(label)), 0)

    Retranslation {}
    FontMetrics { id: metrics; font.pixelSize: 14; font.bold: true }
    spacing: room ? 6 : 10

    Repeater {
        model: ["appearanceSystem", "appearanceLight", "appearanceDark"]
        OrbitButton {
            required property int index
            required property string modelData
            objectName: modelData
            compact: true
            horizontalPadding: selector.room ? Math.max(2, Math.floor((selector.room - 2 * selector.spacing - selector.words) / 6)) : 14
            checkable: true
            autoExclusive: true
            checked: selector.appearance?.appearance === index
            Accessible.role: Accessible.RadioButton
            text: selector.labels[index]
            onClicked: if (selector.appearance) selector.appearance.appearance = index
        }
    }
}
