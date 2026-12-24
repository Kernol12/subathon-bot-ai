// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// What happens to the actions of a milestone that is completed now.
Choices {
    label: Mock.t("What should happen to its actions?", "Was soll mit den Aktionen geschehen?")
    choices: [
        {name: Mock.t("Run", "Ausführen"), note: Mock.t("They start now, in their order.", "Sie starten jetzt, der Reihe nach.")},
        {name: Mock.t("Defer", "Zurückstellen"), note: Mock.t("They wait until someone releases them.", "Sie warten, bis jemand sie freigibt.")},
        {name: Mock.t("Skip", "Überspringen"), note: Mock.t("They do not run.", "Sie werden nicht ausgeführt.")}
    ]
}
