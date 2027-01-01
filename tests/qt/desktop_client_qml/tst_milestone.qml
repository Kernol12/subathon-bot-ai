// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtTest
import Subathon.Desktop

TestCase {
    name: "DesktopMilestone"
    when: windowShown

    property var win
    property var panel

    function cleanup() {
        panel = null
        win = null
        milestoneScenario.close()
    }

    function signedInPanel() {
        win = milestoneScenario.open()
        verify(!!win && win.visible)
        win.width = win.minimumWidth
        win.height = 1000
        verify(milestoneScenario.languageModel().setLanguage("en"))
        milestoneScenario.appearanceModel().appearance = AppearanceModel.Light
        const root = win.contentItem
        const before = findChild(root, "milestonePanel")
        verify(!before || !before.visible)
        compare(milestoneScenario.reads(), 0)
        verify(milestoneScenario.signIn())
        verify(findChild(root, "timerPanel").visible)
        findChild(root, "menuMilestones").clicked()
        panel = findChild(root, "milestonePanel")
        verify(!!panel && panel.visible, "Signed-in milestone panel")
        compare(milestoneScenario.reads(), 1)
    }

    function deliver(row) {
        tryVerify(() => milestoneScenario.pending())
        verify(milestoneScenario.answer(row))
    }

    // The controls of the program derive from the template, not from the type of Controls.
    function isButton(item) { return item instanceof T.AbstractButton }

    // Compare all visible text, including the absence of stale numbers and raw IDs.
    function inspect(item, labels) {
        if (!item.visible)
            return
        verify(!isButton(item) && !(item instanceof TextInput))
        if (item instanceof Text && item.text.length) {
            labels.push(item.text)
            verify(item.width > 0 && item.height > 0 && !item.truncated, item.text)
            verify(item.contentWidth <= item.width + 1, item.text)
            const x = item.mapToItem(win.contentItem, 0, 0).x
            verify(x >= 0 && x + item.width <= win.width + 1, item.text)
            verify(win.dark ? item.color.hslLightness > 0.6 : item.color.hslLightness < 0.4, item.text)
        }
        for (const child of item.children)
            inspect(child, labels)
    }

    function check(expected, fraction) {
        wait(30)
        const labels = []
        inspect(panel, labels)
        const fixed = milestoneScenario.languageModel().language === "en"
            ? ["Milestones", "Editing and actions are unavailable."]
            : ["Meilensteine", "Bearbeitung und Aktionen sind nicht verfügbar."]
        compare(labels.sort(), fixed.concat(expected).sort())
        const bar = findChild(panel, "milestoneBar")
        if (fraction === undefined) {
            verify(!bar || !bar.visible)
        } else {
            verify(!!bar && bar.visible && bar.width > 0 && bar.height > 0)
            compare(bar.position, fraction)
        }
    }

    function points(value) {
        return String(value)
    }

    function test_U1_liveReadOnlyPanel() {
        signedInPanel()
        const entry = findChild(win.contentItem, "menuMilestones")
        verify(entry.visible && isButton(entry), "a button is found where there is one")
        const pair = ["Score", "Completed", "1/2", "Between targets", "Last target reached",
                      points(1000), "Milestone 1", "Next target", points(2000), "Milestone 2", "Points to go"]
        deliver(2)
        check(pair.concat([points(1500), points(500), "50%"]), 0.5)
        deliver(4)
        check(pair.concat([points(800), points(1200), "Deficit", points(200), "0%"]), 0)
        deliver(1)
        check(["Score", points(250), "Completed", "0/2", "Before first target",
               "Next target", points(1000), "Milestone 1", "Points to go", points(750), "25%"], 0.25)
        deliver(3)
        check(["Score", points(2000), "Completed", "2/2", "All targets completed",
               "Last target reached", points(2000), "Milestone 2"])
        deliver(5)
        check(["Score", points(500), "Completed", "0/0", "No targets"])
    }

    function bilingual(en, de, fraction) {
        const reads = milestoneScenario.reads()
        verify(milestoneScenario.languageModel().setLanguage("en"))
        check(en, fraction)
        verify(milestoneScenario.languageModel().setLanguage("de"))
        check(de, fraction)
        compare(milestoneScenario.reads(), reads)
    }

    function test_U2_languageAndAppearance() {
        signedInPanel()
        bilingual(["Loading progress…"], ["Fortschritt wird geladen…"])
        deliver(4)
        const values = [points(800), "1/2", points(1000), points(2000), points(1200), points(200), "0%"]
        const german = values.concat(["Punktestand", "Erreicht", "Zwischen zwei Zielen", "Meilenstein 1", "Meilenstein 2",
            "Zuletzt erreichtes Ziel", "Nächstes Ziel", "Noch benötigte Punkte", "Fehlbetrag"])
        bilingual(values.concat(["Score", "Completed", "Between targets", "Last target reached",
                  "Next target", "Points to go", "Deficit", "Milestone 1", "Milestone 2"]), german, 0)
        const reads = milestoneScenario.reads()
        milestoneScenario.appearanceModel().appearance = AppearanceModel.Dark
        verify(win.color.hslLightness < 0.4)
        check(german, 0)
        milestoneScenario.appearanceModel().setSystemDark(true)
        milestoneScenario.appearanceModel().appearance = AppearanceModel.System
        milestoneScenario.appearanceModel().setSystemDark(false)
        verify(win.color.hslLightness > 0.6)
        check(german, 0)
        compare(milestoneScenario.reads(), reads)
        deliver(1)
        check(["Punktestand", points(250), "Erreicht", "0/2", "Vor dem ersten Ziel",
               "Nächstes Ziel", points(1000), "Meilenstein 1", "Noch benötigte Punkte", points(750), "25%"], 0.25)
        deliver(3)
        check(["Punktestand", points(2000), "Erreicht", "2/2", "Alle Ziele erreicht",
               "Zuletzt erreichtes Ziel", points(2000), "Meilenstein 2"])
        deliver(5)
        check(["Punktestand", points(500), "Erreicht", "0/0", "Keine Ziele"])
        deliver(403)
        bilingual(["Access to milestone progress denied."], ["Zugriff auf den Meilensteinfortschritt verweigert."])
        deliver(400)
        bilingual(["Invalid progress response."], ["Ungültige Antwort zum Fortschritt."])
        deliver(503)
        bilingual(["Milestone progress unavailable."], ["Meilensteinfortschritt nicht verfügbar."])
    }
}
