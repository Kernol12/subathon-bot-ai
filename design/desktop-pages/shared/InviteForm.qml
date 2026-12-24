// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// An invitation, first the choice, then its link that is shown once.
ColumnLayout {
    id: form
    readonly property bool made: Mock.view === "invited"
    spacing: 12
    Choices {
        id: role
        visible: !form.made
        label: Mock.t("Role of the new person", "Rolle der neuen Person")
        current: 1
        choices: Mock.roles.map(r => ({name: r.name, note: r.can}))
    }
    Pick {
        visible: !form.made
        label: Mock.t("Valid for", "Gültig für")
        choices: [Mock.t("48 hours", "48 Stunden"), Mock.t("24 hours", "24 Stunden"), Mock.t("7 days", "7 Tage")]
        hint: Mock.t("The link works for one person and only once.", "Der Link gilt für eine Person und nur einmal.")
    }
    FormKeys {
        visible: !form.made
        text: Mock.t("Make invitation", "Einladung erstellen")
        onAccepted: Mock.view = "invited"
        onCancelled: Mock.view = ""
    }

    Rectangle {
        visible: form.made
        Layout.fillWidth: true
        implicitHeight: address.implicitHeight + 14
        radius: Mock.corner
        color: Mock.well
        border.width: 1
        border.color: Mock.accent
        Txt {
            id: address
            x: 10
            y: 7
            width: parent.width - 20
            wrapMode: Text.WrapAnywhere
            strong: true
            text: "https://server.example/invite/EXAMPLE-LINK-NOT-REAL"
        }
    }
    Txt {
        visible: form.made
        Layout.fillWidth: true
        soft: true
        text: Mock.t("You see this link only once. Copy it and send it to the person yourself.", "Du siehst diesen Link nur einmal. Kopiere ihn und schicke ihn der Person selbst.")
    }
    Fact { visible: form.made; across: true; label: Mock.t("Role", "Rolle"); value: Mock.roles[role.current].name }
    Fact { visible: form.made; across: true; label: Mock.t("Valid until", "Gültig bis"); value: Mock.day("14 Mar 2027", "14.03.2027", "14:35") }
    Flow {
        visible: form.made
        Layout.fillWidth: true
        spacing: 8
        Btn { kind: "main"; text: Mock.t("Copy link", "Link kopieren") }
        Btn { text: Mock.t("Done, hide it", "Fertig, ausblenden"); onClicked: Mock.view = "" }
        Btn { kind: "danger"; edits: true; text: Mock.t("Revoke", "Widerrufen"); onClicked: Mock.view = "" }
    }
}
