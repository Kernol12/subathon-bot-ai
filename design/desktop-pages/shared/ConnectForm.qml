// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The access data of one service. A saved secret is never shown again, only replaced.
ColumnLayout {
    id: form
    required property string service
    readonly property bool twitch: service === "twitch"
    readonly property string state0: twitch ? Mock.twitch : Mock.elements
    readonly property bool saved: state0 !== "off"
    spacing: 16
    Txt {
        Layout.fillWidth: true
        soft: true
        text: form.twitch
            ? Mock.t("Register an application on Twitch with this return address. Then enter its two values here.",
                     "Registriere bei Twitch eine Anwendung mit dieser Rückgabeadresse. Trage danach ihre beiden Werte hier ein.")
            : Mock.t("You find both values in your StreamElements account under the channel settings.",
                     "Beide Werte findest du in deinem StreamElements-Konto in den Kanaleinstellungen.")
    }
    RowLayout {
        visible: form.twitch
        Layout.fillWidth: true
        spacing: 10
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Math.max(44, address.implicitHeight + 22)
            radius: 16
            color: Mock.lift
            Txt {
                id: address
                x: 15
                width: parent.width - 30
                anchors.verticalCenter: parent.verticalCenter
                wrapMode: Text.WrapAnywhere
                size: 14
                text: "https://server.example/twitch-return"
            }
        }
        Btn { small: true; text: Mock.t("Copy", "Kopieren") }
    }
    Field {
        label: form.twitch ? Mock.t("Client ID of the application", "Client-ID der Anwendung") : Mock.t("Channel ID", "Kanal-ID")
        text: "EXAMPLE-ID-NOT-REAL"
    }
    Field {
        secret: true
        label: form.twitch ? Mock.t("Client secret", "Client-Geheimnis") : Mock.t("Access token (JWT)", "Zugriffstoken (JWT)")
        text: form.saved ? "" : "EXAMPLE-NOT-REAL"
        placeholder: form.saved ? Mock.t("Saved, not shown", "Gespeichert, nicht sichtbar") : ""
        hint: form.saved ? Mock.t("Leave it empty to keep the saved value.", "Lass das Feld leer, um den gespeicherten Wert zu behalten.")
                         : Mock.t("Stored encrypted on your server and never shown again.", "Wird verschlüsselt auf deinem Server gespeichert und nie wieder angezeigt.")
    }
    Txt {
        visible: form.twitch
        Layout.fillWidth: true
        size: 14
        soft: true
        text: Mock.t("Twitch then opens in your browser and asks for your consent.", "Danach öffnet sich Twitch im Browser und fragt nach deiner Zustimmung.")
    }
    FormKeys {
        text: form.saved ? Mock.t("Save and connect", "Speichern und verbinden") : Mock.t("Connect", "Verbinden")
        onAccepted: {
            if (form.twitch) Mock.twitch = "connected"
            else Mock.elements = "connected"
            Mock.view = ""
        }
        onCancelled: Mock.view = ""
    }
}
