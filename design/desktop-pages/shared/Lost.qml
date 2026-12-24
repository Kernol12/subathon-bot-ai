// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Shown on every page while the server does not answer.
Notice {
    visible: !Mock.server
    Layout.fillWidth: true
    kind: "bad"
    title: Mock.t("The server has not answered since 14:32", "Der Server antwortet seit 14:32 Uhr nicht")
    text: Mock.t("You see the last known state. The timer may keep running on the server. Changes are possible again once it answers.",
                 "Du siehst den letzten bekannten Stand. Der Timer läuft auf dem Server vielleicht weiter. Änderungen gehen erst wieder, wenn er antwortet.")
    action: Mock.t("Try again", "Erneut versuchen")
    onPressed: Mock.server = true
}
