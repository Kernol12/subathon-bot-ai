// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A labelled drop-down.
ColumnLayout {
    id: pick
    property string label
    property string hint
    property var choices: []
    property int current: 0
    spacing: 6
    Layout.fillWidth: true

    Txt { visible: pick.label.length > 0; Layout.fillWidth: true; size: 14; strong: true; text: pick.label }
    ComboBox {
        id: box
        Layout.fillWidth: true
        implicitWidth: 120
        implicitHeight: 44
        enabled: Mock.canEdit
        model: pick.choices
        currentIndex: pick.current
        onActivated: index => pick.current = index
        font.pixelSize: 15
        Accessible.name: pick.label
        contentItem: Text {
            leftPadding: 15
            rightPadding: 34
            text: box.displayText
            textFormat: Text.PlainText
            font: box.font
            color: box.enabled ? Mock.ink : Mock.soft
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
        indicator: Glyph {
            x: box.width - width - 15
            y: (box.height - height) / 2
            width: 14
            height: 14
            shape: "down"
            ink: Mock.soft
        }
        background: Rectangle {
            radius: 16
            color: Mock.well
            border.width: box.visualFocus ? 2 : 1
            border.color: box.visualFocus || box.hovered ? Mock.accent : Mock.line
        }
        delegate: ItemDelegate {
            id: entry
            required property string modelData
            required property int index
            width: ListView.view.width
            padding: 12
            contentItem: Text {
                text: entry.modelData
                textFormat: Text.PlainText
                font.pixelSize: 15
                wrapMode: Text.Wrap
                color: entry.highlighted ? Mock.accentInk : Mock.ink
            }
            highlighted: box.highlightedIndex === index
            background: Rectangle { radius: 12; color: entry.highlighted ? Mock.accent : "transparent" }
        }
        popup: Popup {
            y: box.height + 4
            width: box.width
            padding: 6
            implicitHeight: Math.min(contentItem.implicitHeight + 12, 300)
            contentItem: ListView {
                clip: true
                implicitHeight: contentHeight
                model: box.popup.visible ? box.delegateModel : null
                currentIndex: box.highlightedIndex
            }
            background: Rectangle { radius: 16; color: Mock.panel; border.color: Mock.line }
        }
    }
    Txt { visible: pick.hint.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: pick.hint }
}
