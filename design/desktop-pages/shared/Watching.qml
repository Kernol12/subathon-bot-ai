// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Shown on a page that the signed-in user may read but not change.
Notice {
    visible: Mock.observer && Mock.server && Mock.allowed(Mock.page)
    Layout.fillWidth: true
    text: Mock.t("Your role Observer lets you watch this page. It does not let you change anything.",
                 "Mit der Rolle Beobachter kannst du diese Seite ansehen, aber nichts ändern.")
}
