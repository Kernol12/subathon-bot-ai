// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Language and appearance, stacked. They change only this person's view.
ColumnLayout {
    property real size: 13
    spacing: 8
    Segments {
        Layout.fillWidth: true
        fill: true
        size: parent.size
        choices: ["English", "Deutsch"]
        current: Mock.german ? 1 : 0
        onChosen: index => Mock.german = index === 1
    }
    Segments {
        Layout.fillWidth: true
        fill: true
        size: parent.size
        choices: ["System", Mock.t("Light", "Hell"), Mock.t("Dark", "Dunkel")]
        current: Mock.appearance
        onChosen: index => Mock.appearance = index
    }
}
