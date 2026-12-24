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
    spacing: 4
    Layout.fillWidth: true

    Txt { visible: pick.label.length > 0; Layout.fillWidth: true; strong: true; text: pick.label }
    ComboBox {
        id: box
        Layout.fillWidth: true
        implicitWidth: 120
        implicitHeight: 34
        enabled: Mock.canEdit
        model: pick.choices
        currentIndex: pick.current
        onActivated: index => pick.current = index
        font.pixelSize: 14
        Accessible.name: pick.label
        contentItem: Text {
            leftPadding: 10
            rightPadding: 28
            text: box.displayText
            textFormat: Text.PlainText
            font: box.font
            color: box.enabled ? Mock.ink : Mock.soft
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
        indicator: Glyph {
            x: box.width - width - 10
            y: (box.height - height) / 2
            width: 12
            height: 12
            shape: "down"
            ink: Mock.soft
        }
        background: Rectangle {
            radius: Mock.corner
            color: Mock.well
            border.width: box.visualFocus ? 2 : 1
            border.color: box.visualFocus || box.hovered ? Mock.accent : box.enabled ? Mock.edge : Mock.line
        }
        delegate: ItemDelegate {
            id: entry
            required property string modelData
            required property int index
            width: ListView.view.width
            padding: 8
            contentItem: Text {
                text: entry.modelData
                textFormat: Text.PlainText
                font.pixelSize: 14
                wrapMode: Text.Wrap
                color: Mock.ink
            }
            highlighted: box.highlightedIndex === index
            background: Rectangle { radius: Mock.corner - 2; color: entry.highlighted ? Mock.lift : "transparent" }
        }
        popup: Popup {
            y: box.height + 4
            width: box.width
            padding: 4
            implicitHeight: Math.min(contentItem.implicitHeight + 8, 300)
            contentItem: ListView {
                clip: true
                implicitHeight: contentHeight
                model: box.popup.visible ? box.delegateModel : null
                currentIndex: box.highlightedIndex
            }
            background: Rectangle { radius: Mock.corner; color: Mock.panel; border.color: Mock.edge }
        }
    }
    Txt { visible: pick.hint.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: pick.hint }
}
