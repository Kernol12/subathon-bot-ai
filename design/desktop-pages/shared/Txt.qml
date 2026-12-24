// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Body text. `caps` is the small spaced heading of Orbit.
Text {
    property bool soft: false
    property bool caps: false
    property bool strong: false
    property bool bold: false
    property real size: caps ? 13 : 15
    textFormat: Text.PlainText
    wrapMode: Text.Wrap
    color: caps ? Mock.accent : soft ? Mock.soft : Mock.ink
    font.pixelSize: size
    font.weight: caps || bold ? Font.Bold : strong ? Font.DemiBold : Font.Normal
    font.capitalization: caps ? Font.AllUppercase : Font.MixedCase
    font.letterSpacing: caps ? 1.4 : 0
}
