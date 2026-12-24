// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The signed-in person at the top right; opens language, appearance and signing out.
Btn {
    id: account
    readonly property bool inside: Mock.entry === ""
    text: inside ? Mock.me : Mock.t("Language and appearance", "Sprache und Darstellung")
    small: true
    onClicked: mine.visible ? mine.close() : mine.open()
    Popup {
        id: mine
        x: account.width - width
        y: account.height + 6
        width: 232
        padding: 12
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle { radius: Mock.corner + 2; color: Mock.panel; border.color: Mock.edge }
        contentItem: ColumnLayout {
            spacing: 10
            Fact { visible: account.inside; label: Mock.myRole; value: Mock.me }
            Prefs { Layout.fillWidth: true }
            Btn {
                visible: account.inside
                Layout.fillWidth: true
                small: true
                text: Mock.t("Sign out", "Abmelden")
                onClicked: { mine.close(); Mock.entry = "signin" }
            }
        }
    }
}
