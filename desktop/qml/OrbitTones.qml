// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Every colour of the program, each in dark and light. ShellWindow fills the window's palette
// from here; only the dial, the gradient, the bar's outline and the word "Paused" use the names
// directly.
QtObject {
    required property bool dark

    readonly property color ground: tone("#1c1b1e", "#e9e9eb")
    readonly property color panel: tone("#232226", "#f7f7f8")
    readonly property color well: tone("#19181b", "#ffffff")
    readonly property color lift: tone("#323136", "#dcdee3")
    readonly property color ink: tone("#f1f0f3", "#1c1b1f")
    readonly property color soft: tone("#b7b5bd", "#50505a")
    readonly property color accent: tone("#52bfe0", "#0b6685")
    readonly property color edge: tone("#7d7c85", "#7f818a")
    readonly property color line: tone("#39383d", "#cfd0d4")
    readonly property color good: tone("#74d1a0", "#176543")
    readonly property color bad: tone("#ff9f9f", "#ab2329")
    readonly property color warn: tone("#e8ba6c", "#7a4d00")
    readonly property color track: tone("#55545b", "#b4b6bc")
    readonly property color cyan: tone("#22aad0", "#0c86aa")
    readonly property color purple: tone("#a94bb3", "#8c3a94")
    readonly property color cyanDim: tone("#123d47", "#cfeaf2")
    readonly property color purpleDim: tone("#3f2142", "#ecd6ee")

    function tone(night, day) { return dark ? night : day }
}
