// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// A rate typed in by hand in place of the fetched one.
ColumnLayout {
    id: form
    readonly property real value: Number(rate.text.replace(",", "."))
    readonly property bool sound: value > 0
    spacing: 12
    Txt {
        Layout.fillWidth: true
        soft: true
        text: Mock.t("Fetched: 1 EUR = %1 USD. Time and points already given do not change.",
                     "Abgerufen: 1 EUR = %1 USD. Bereits vergebene Zeit und Punkte ändern sich nicht.").arg(Mock.dec("1.1000"))
    }
    Field {
        id: rate
        label: Mock.t("1 EUR is worth", "1 EUR entspricht")
        unit: "USD"
        text: Mock.dec("1.2500")
        error: form.sound ? "" : Mock.t("Enter a number above zero.", "Gib eine Zahl über null ein.")
        hint: Mock.t("Then 1 USD = %1 EUR. Rates between other currencies follow from this.", "Dann gilt 1 USD = %1 EUR. Kurse zwischen anderen Währungen folgen daraus.")
              .arg(Mock.dec((1 / form.value).toFixed(4)))
    }
    Choices {
        label: Mock.t("Use it", "Verwenden")
        choices: [
            {name: Mock.t("Until the next successful fetch", "Bis zum nächsten erfolgreichen Abruf")},
            {name: Mock.t("Until I remove it", "Bis ich ihn entferne")}
        ]
    }
    FormKeys {
        ready: form.sound
        text: Mock.t("Save rate", "Kurs speichern")
        onAccepted: {
            Mock.manualRate = true
            Mock.view = ""
        }
        onCancelled: Mock.view = ""
    }
}
