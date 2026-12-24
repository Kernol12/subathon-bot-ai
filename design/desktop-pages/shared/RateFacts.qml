// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Where the rates come from and how old they are.
ColumnLayout {
    id: facts
    spacing: 14
    Pick {
        label: Mock.t("Source", "Quelle")
        choices: ["Frankfurter", "ExchangeRate-API", "Open Exchange Rates"]
    }
    Fact { across: true; label: Mock.t("Rates from", "Kurse vom"); value: Mock.published }
    Fact { across: true; label: Mock.t("Last fetched", "Zuletzt abgerufen"); value: Mock.fetched }
    Fact { across: true; label: Mock.t("Next fetch", "Nächster Abruf"); value: Mock.nextFetch }
    Btn { edits: true; text: Mock.t("Fetch now", "Jetzt abrufen"); onClicked: Mock.ratesOk = true }
}
