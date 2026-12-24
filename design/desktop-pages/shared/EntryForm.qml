// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Before the pages: first the address of the server, then the person.
Panel {
    id: form
    readonly property bool first: Mock.entry === "server"
    readonly property bool sound: /^https:\/\/[^\s\/]+\/?$/.test(address.text.trim())
    property bool tried: false
    implicitWidth: 360
    pad: 20
    gap: 14

    Txt {
        Layout.fillWidth: true
        size: 18
        bold: true
        text: form.first ? Mock.t("Connect to your server", "Mit dem Server verbinden") : Mock.t("Sign in", "Anmelden")
    }
    Field {
        id: address
        visible: form.first
        always: true
        label: Mock.t("Server address", "Serveradresse")
        text: "https://server.example"
        error: form.tried && !form.sound ? Mock.t("Enter a valid server address. Use HTTPS for remote servers.", "Bitte eine gültige Serveradresse eingeben. Für entfernte Server HTTPS verwenden.") : ""
        onEdited: form.tried = false
    }
    Btn {
        visible: form.first
        Layout.fillWidth: true
        kind: "main"
        text: Mock.t("Connect", "Verbinden")
        onClicked: {
            form.tried = true
            if (form.sound) Mock.entry = "signin"
        }
    }

    RowLayout {
        visible: !form.first
        spacing: 10
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Dot { kind: "good"; text: Mock.t("Connected", "Verbunden") }
            Txt { Layout.fillWidth: true; size: 13; soft: true; text: "server.example" }
        }
        Btn { small: true; text: Mock.t("Other server", "Anderer Server"); onClicked: Mock.entry = "server" }
    }
    Hairline { visible: !form.first }
    Field { visible: !form.first; always: true; label: Mock.t("Username", "Benutzername"); text: "demo-owner" }
    Field { visible: !form.first; always: true; secret: true; label: Mock.t("Password", "Passwort"); text: "EXAMPLE" }
    Toggle {
        visible: !form.first
        always: true
        label: Mock.t("Stay signed in", "Angemeldet bleiben")
        hint: Mock.t("For up to 30 days instead of 24 hours", "Bis zu 30 Tage statt 24 Stunden")
    }
    Btn { visible: !form.first; Layout.fillWidth: true; kind: "main"; text: Mock.t("Sign in", "Anmelden"); onClicked: Mock.entry = "" }
    Btn { visible: !form.first; Layout.fillWidth: true; text: Mock.t("Sign in with Twitch", "Mit Twitch anmelden"); onClicked: Mock.entry = "" }
}
