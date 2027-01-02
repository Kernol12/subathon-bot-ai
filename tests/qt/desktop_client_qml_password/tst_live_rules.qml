// SPDX-License-Identifier: GPL-3.0-or-later
// #1944: the page Rules while the event runs, in the shipped window. Rows Q1 and Q2 are in the examples table of
// its pull request. PageCase.qml holds what the files for the pages share.
import QtQuick
import QtTest
import Subathon.Desktop
import "../desktop_client_qml_pages"

PageCase {
    name: "LiveRules"
    readonly property var offers: withRules.concat("api.live-rules.v1")
    readonly property var said: ({
        en: {title: "Unsaved change", edits: "Your edits", discard: "Discard edits", run: "Try change", save: "Save", saved: "Changes saved.", finished: "Finished",
             notice: "After you save, the new rules apply only to support the server records from then on. Earlier support keeps its rules, even while on hold.",
             trial: "The server checks your change and tries one test cheer with the initial time and zero points. The test skips milestones and other events. Nothing is saved or sent to Twitch or chat.",
             start: "The event has started. Discard this draft and try your change again with the current rules.",
             conflict: "The server refused the change. Check the current rules and the timer before trying again.",
             wait: "You can’t change the rules right now. Check the timer.",
             result: ["Trial result · No live changes", "Bits", "100", "Matched rules", "0", "Time change after the cap", "0:00:00", "Time after the trial", "1:00:00", "Score change (points)", "0", "Time limited by the cap", "No"]},
        de: {title: "Ungespeicherte Änderung", edits: "Ihre Eingaben", discard: "Eingaben verwerfen", run: "Änderung testen", save: "Speichern", saved: "Änderungen gespeichert.", finished: "Beendet",
             notice: "Nach dem Speichern gelten die neuen Regeln nur für Unterstützung, die der Server ab dann erfasst. Für früher erfasste Unterstützung gelten die bisherigen Regeln weiter, auch wenn sie noch auf Prüfung wartet.",
             trial: "Der Server prüft Ihre Änderung und testet einen Cheer mit der Anfangszeit und null Punkten. Der Test lässt Meilensteine und andere Ereignisse aus. Er speichert nichts und sendet nichts an Twitch oder den Chat.",
             start: "Das Event hat begonnen. Verwerfen Sie diesen Entwurf und testen Sie Ihre Änderung erneut mit den aktuellen Regeln.",
             conflict: "Der Server hat die Änderung abgelehnt. Prüfen Sie vor einem neuen Versuch die aktuellen Regeln und den Timer.",
             wait: "Sie können die Regeln derzeit nicht ändern. Prüfen Sie den Timer.",
             result: ["Testergebnis · Keine Änderungen am Livebetrieb", "Bits", "100", "Zutreffende Regeln", "0", "Zeitänderung nach Begrenzung", "0:00:00", "Zeit nach dem Test", "1:00:00", "Änderung des Punktestands (Punkte)", "0", "Zeit durch Höchstzeit begrenzt", "Nein"]}})
    readonly property string rule: "1. Subscription or cheer"
    readonly property string draftIntro: "The server checks whether you may make this change and tries it with one test cheer. The test begins with the initial time and zero points. It does not look at the current event, milestones or other events. Nothing is saved or sent to Twitch or your chat."
    property string machine
    function initTestCase() { machine = orbit.fixLocale(true) }
    function cleanupTestCase() { compare(orbit.fixLocale(false), machine, "the locale is back") }

    function open(options) {
        enterRules("live G", Object.assign({capabilities: offers}, options))
        orbit.timeZone(false)
        orbit.languageModel().formatChoice = "" // as the language
        settle()
    }
    function card() { return texts(shown("rulesTrial")) }
    // The draft of G switched off, and what stands below it.
    function draft(language, intro, ...below) {
        const w = said[language]
        return [w.title, rule, ruleWords[language].off, intro, w.discard, "Bits", w.run].concat(...below)
    }
    function tried(language) { return [...said[language].result, rule, ruleWords[language].off, said[language].notice, said[language].save] }
    // The focus stands on the page, where one can see it, and not in the menu.
    function focused(why) {
        let up = win.activeFocusItem
        verify(!!up && orbit.inView(up), why + ": out of view")
        while (up && up !== item("rulesPanel") && up !== item("rulesTrial"))
            up = up.parent
        verify(!!up, why + ": " + win.activeFocusItem.objectName)
    }
    // By keyboard alone: to `name` by Tab, then Space.
    function use(name) {
        shown(name)
        tabTo(name)
        keyClick(Qt.Key_Space)
        settle()
    }
    // Opens the switch of G, types the Bits and sends them.
    function send() {
        use("rulesSwitch")
        for (const key of "100")
            keyClick(key)
        use("rulesRun")
        verify(orbit.draftPending(), "a trial is out")
    }
    function accept() {
        verify(orbit.draftAnswer("G off"))
        settle()
        verify(shown("rulesSave").enabled)
    }
    function read(name) {
        orbit.rules(name)
        settle()
    }
    function timer(state, done) {
        orbit.timer(state)
        tryVerify(done, 3000)
        settle()
    }

    function test_Q1_start() {
        const w = said.en, frozen = draft("en", draftIntro, w.start)
        for (const pending of [false, true]) {
            open({timer: "ready", setup: 0})
            orbit.time("G")
            settle()
            send()
            if (!pending)
                accept()
            orbit.rules("hold")
            tryVerify(orbit.rulesPending, 3000)
            const asked = orbit.timerAnswers()
            timer("running", () => orbit.timerAnswers() > asked)
            read("live G")
            compare(card(), frozen, "the same rules, but after the Start")
            compare([item("rulesRun").enabled, item("rulesDiscard").enabled, hidden("rulesSave"), orbit.draftsLate("G off")], [false, true, true, pending ? 1 : 0])
            settle()
            compare([card(), orbit.rulesLate("Pair"), item("rulesBits").text], [frozen, 1, ""])
            focused("after the Start")
            use("rulesDiscard")
            item("rulesBits").forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Z, Qt.ControlModifier)
            compare([item("rulesBits").text, hidden("rulesDiscard")], ["", true])
            send()
            verify(hidden("rulesSave"), "only the new answer counts")
            accept()
            compare(card(), draft("en", w.trial, tried("en")))
            if (!pending) {
                cleanup()
                continue
            }
            // Without a word of the timer nothing can be changed, and the trial does not come back.
            timer("503", () => card().includes(w.wait))
            compare([card(), item("rulesRun").enabled], [draft("en", w.trial, w.wait), false])
            use("rulesDiscard")
            verify(card().includes(w.wait) && hidden("rulesSwitch", "rulesInsert"))
            timer("running", () => !hidden("rulesSwitch"))
            verify(!card().includes(w.wait))
            timer("finished", () => hidden("rulesSwitch"))
            verify(card().includes(w.finished) && shown("rulesRun").enabled)
        }
        compare([orbit.drafts(), orbit.ruleSaves()], [Array(2).fill("100 " + rule + " off"), []])
    }

    // R1944D-2: the owner goes on before the focus that the rules left behind is passed on. Nothing takes it back.
    function test_Q3_elsewhere_data() { return [{tag: "menu", name: "menuServer"}, {tag: "page", name: "setupToggle"}] }
    function test_Q3_elsewhere(row) {
        open({timer: "running", setup: 1})
        send()
        accept()
        orbit.rules("hold")
        use("rulesSave")
        compare(win.activeFocusItem.objectName, "rulesBits")
        verify(orbit.ruleSaveAnswer("409 conflict"))
        let passed = false
        Qt.callLater(() => passed = true) // after what the answer has put off
        if (row.tag === "page")
            win.picked = "server"
        const target = shown(row.name)
        target.forceActiveFocus(Qt.TabFocusReason)
        verify(target.activeFocus && !passed, "the owner was faster")
        tryVerify(() => passed)
        settle()
        compare(win.activeFocusItem.objectName, row.name)
        read("live G")
        compare([win.activeFocusItem.objectName, hidden("rulesPanel")], [row.name, row.tag === "page"])
    }

    // Page by page down to the end: all of it is legible, drawn whole and beside nothing else.
    function readThrough(expected, why) {
        const flick = view(), panel = shown("rulesTrial")
        flick.contentY = 0
        settle()
        let drawn = []
        for (let at = -1; at !== flick.contentY;) {
            at = flick.contentY
            const seen = orbit.survey(win.contentItem)
            compare(seen.problems, "", why)
            drawn = drawn.concat(seen.drawn)
            keyClick(Qt.Key_PageDown)
            settle()
        }
        compare(expected.filter(text => !drawn.includes(text)), [], why + ": every text was drawn")
        compare([texts(panel), flick.contentWidth <= flick.width + 0.5], [expected, true], why)
        const spots = labels(panel).map(label => label.mapToItem(panel, 0, 0, label.width, label.height))
        verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), why + ": no text over another")
        const save = item("rulesSave")
        verify(orbit.inView(save) && save.mapToItem(flick, 0, save.height).y <= flick.height - 20, why + ": room below the last control")
        for (let at = -1; at !== flick.contentY;) {
            at = flick.contentY
            keyClick(Qt.Key_PageUp)
            settle()
        }
        compare(flick.contentY, 0)
    }

    function test_Q2_grace() {
        open({capabilities: offers.concat("api.setup-milestones.v1"), timer: "paused-grace", setup: 1})
        orbit.time("G locked")
        orbit.targets("G locked")
        settle()
        send()
        accept()
        const panel = item("rulesTrial"), save = item("rulesSave"), sizes = labels(panel).map(label => label.font.pixelSize)
        for (const language of ["de", "en"])
            for (const dark of [true, false]) {
                choose(language, dark)
                for (const scale of [1, 1.5]) {
                    labels(panel).forEach((label, i) => label.font.pixelSize = Math.round(sizes[i] * scale))
                    settle()
                    readThrough(draft(language, said[language].trial, tried(language)), [language, dark, scale].join(" "))
                }
                labels(panel).forEach((label, i) => label.font.pixelSize = sizes[i])
                compare([orbit.nameOf(save), orbit.describe(save)], [said[language].save, said[language].notice])
            }
        orbit.appearanceModel().appearance = AppearanceModel.System
        settle()
        compare([orbit.survey(win.contentItem).problems, card()], ["", draft("en", said.en.trial, tried("en"))])
        const ink = win.dark ? "#52bfe0" : "#0b6685"
        save.forceActiveFocus(Qt.MouseFocusReason)
        settle()
        const plain = orbit.framePixels(save, ink)
        for (const name of ["rulesRun", "rulesBits", "rulesDiscard"]) {
            keyClick(Qt.Key_Backtab)
            compare(win.activeFocusItem.objectName, name, "the way back")
        }
        tabTo("rulesSave")
        settle()
        verify(orbit.framePixels(save, ink) > plain, "focus mark")

        const store = () => {
            orbit.rules("hold")
            use("rulesSave")
            focused("while it is saved")
        }
        store()
        verify(orbit.ruleSaveAnswer("409 conflict"))
        settle()
        compare([card(), rulesTexts()], [[said.en.conflict], [timeWords.en.loading]])
        focused("without rules")
        compare([win.activeFocusItem.text, orbit.nameOf(win.activeFocusItem)], Array(2).fill(timeWords.en.loading))
        verify(orbit.framePixels(win.activeFocusItem, ink) > 0, "the waiting line shows its focus")
        read("live G")
        for (const language of ["de", "en"]) {
            choose(language)
            compare([card(), item("rulesBits").text, hidden("rulesSave")], [draft(language, said[language].trial, said[language].conflict), "100", true])
        }
        focused("after the refusal")
        use("rulesRun")
        accept()
        store()
        verify(orbit.ruleSaveAnswer("saved 7273"))
        settle()
        compare([card(), rulesTexts()], [[said.en.saved], [timeWords.en.loading]])
        focused("before the new read")
        read("G saved")
        compare([rulesTexts().slice(0, 2), card().pop(), shown("rulesSwitch").text], [[rule, "Off"], said.en.saved, "Try switching on"])
        focused("with the new rules")
        compare([orbit.ruleSaves(), orbit.drafts().length], [Array(2).fill(rule + " off from 0"), 2])

        // The milestones still name the settings of the Start, and the rules stay as they were saved.
        use("menuMilestones")
        tryVerify(() => orbit.targetsGiven("G locked") > 0, 3000)
        settle()
        verify(hidden("milestoneEdit", "milestoneAdd", "milestoneSave") && texts(shown("targetsPage")).includes("The timer has started. These settings are fixed."))
        orbit.rules("hold")
        use("menuRules")
        read("G saved")
        compare([rulesTexts().slice(0, 2), win.activeFocusItem.objectName], [[rule, "Off"], "menuRules"])
    }
}
