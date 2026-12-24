// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The last request for new rates failed.
Notice {
    visible: !Mock.ratesOk && Mock.server
    Layout.fillWidth: true
    kind: "bad"
    title: Mock.t("The request at 14:21 failed", "Der Abruf um 14:21 Uhr ist fehlgeschlagen")
    text: Mock.t("Frankfurter did not answer. The rates from 00:00 stay in use, they are 14 hours old. The next attempt follows at 15:21.",
                 "Frankfurter hat nicht geantwortet. Die Kurse von 00:00 Uhr gelten weiter, sie sind 14 Stunden alt. Der nächste Versuch folgt um 15:21 Uhr.")
}
