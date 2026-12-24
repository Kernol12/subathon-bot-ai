// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// In place of a page that the signed-in user may not use.
Panel {
    id: denied
    pad: 40
    gap: 12
    implicitWidth: 520
    Planet { Layout.alignment: Qt.AlignHCenter; Layout.bottomMargin: 8; implicitWidth: 76; implicitHeight: 76; page: Mock.page; shape: "lock" }
    Txt {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        size: 24
        bold: true
        text: Mock.t("You may not use this page", "Du darfst diese Seite nicht verwenden")
    }
    Txt {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        soft: true
        text: Mock.t("You are signed in as %1 with the role %2. “%3” needs a permission that this role does not have. The owner or an administrator can give it to you.",
                     "Du bist als %1 mit der Rolle %2 angemeldet. „%3“ braucht eine Berechtigung, die diese Rolle nicht hat. Der Inhaber oder ein Administrator kann sie dir geben.")
              .arg(Mock.me).arg(Mock.myRole).arg(Mock.pageName)
    }
    Btn {
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: 10
        kind: "main"
        text: Mock.t("Back to the timer", "Zurück zum Timer")
        onClicked: Mock.go("timer")
    }
}
