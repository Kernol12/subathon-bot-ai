// SPDX-License-Identifier: GPL-3.0-or-later
// #1983: what tst_pages.qml and desktop_client_qml_rules/tst_rules.qml share. No function here has a name
// that begins with test_: both files would run it.
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    when: windowShown

    property var win
    property var now: ({})
    readonly property string origin: "http://127.0.0.1"
    readonly property var everything: ["api.login.v1", "api.timer-lifecycle.v1", "api.milestone-progress.v1",
        "api.provider-status.v1", "api.setup-status.v1", "api.setup-trial.v1", "api.overlay-links.v1"]
    readonly property var titles: ({
        en: {Timer: "Timer", Milestones: "Milestones", Connections: "Connections", Links: "Overlay links", Server: "Server"},
        de: {Timer: "Timer", Milestones: "Meilensteine", Connections: "Verbindungen", Links: "Overlay-Links", Server: "Server"}})
    readonly property var pages: Object.keys(titles.en)
    // The Tab stops of every page.
    readonly property var always: pages.map(page => "menu" + page).concat("signOut", "appearanceSystem", "appearanceLight", "appearanceDark", "formatChoice", "languageChoice")

    function cleanup() {
        win = null
        orbit.close()
    }

    // Answers the reads that are due and lets the layout finish.
    function settle() {
        wait(0)
        for (const [asked, reply, answer] of [["setupPending", "setupReply", now.setup], ["pending", "answer", now.progress],
                                              ["providersPending", "serviceReply", now.services], ["linksPending", "linksRead", now.links]])
            if (answer !== undefined && orbit[asked]())
                orbit[reply](...[].concat(answer))
        verify(waitForPolish(win))
    }

    function choose(language, darkTheme = false) {
        verify(orbit.languageModel().setLanguage(language))
        orbit.appearanceModel().appearance = darkTheme ? AppearanceModel.Dark : AppearanceModel.Light
        settle()
    }

    function enter(options = {}) {
        const o = Object.assign({capabilities: everything, timer: "paused", language: "en", darkTheme: false, files: false}, options)
        now = {}
        win = orbit.launch(o.capabilities, o.files)
        verify(!!win && win.visible)
        win.width = 940
        win.height = 600
        orbit.timer(o.timer)
        choose(o.language, o.darkTheme)
        win.requestActivate()
        tryVerify(() => win.active)
        compare(entries(), [], "no menu before sign-in")
        item("address").text = origin
        press("connectButton")
        signIn()
        now = Object.assign({setup: 1, progress: 2, services: ["connected", "setup_required"], links: "none"}, options)
        settle()
    }
    function signIn() {
        item("username").text = "u".repeat(8)
        item("password").text = "p".repeat(8)
        press("signIn")
    }

    function item(name) {
        const found = findChild(win.contentItem, name)
        verify(!!found, "missing: " + name)
        return found
    }
    function shown(name) {
        const found = item(name)
        verify(found.visible, "not shown: " + name)
        return found
    }
    function hidden(...names) { return names.every(name => !findChild(win.contentItem, name)?.visible) }
    // The pages that have an entry in the menu.
    function entries() { return pages.filter(page => !hidden("menu" + page)) }
    function press(name) {
        verify(shown(name).enabled, "disabled: " + name)
        item(name).forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Space)
        settle()
    }
    function go(page) {
        press("menu" + page)
        compare(shown("pageTitle").text, titles[orbit.languageModel().language][page])
    }
    function labels(root = win.contentItem) {
        return !root.visible ? [] : Array.from(root.children).reduce((found, child) => found.concat(labels(child)),
            (root instanceof Text || root instanceof TextEdit) && root.text ? [root] : [])
    }
    function texts(root) { return labels(root).map(label => label.text) }
    function view() {
        let up = item("guidedSetup")
        while (up.contentY === undefined)
            up = up.parent
        return up
    }
    function upper(target) { return target.mapToItem(win.contentItem, 0, 0).y }
    function tabTo(name) {
        for (let i = 0; i < 60 && win.activeFocusItem !== shown(name); ++i)
            keyClick(Qt.Key_Tab)
        verify(item(name).activeFocus, "reached by Tab: " + name)
    }
    // Every Tab stop once, from the first entry of the menu on: their names, in `found` the items.
    function stops(found = []) {
        shown("menuTimer").forceActiveFocus(Qt.TabFocusReason)
        while (found.length < 60 && win.activeFocusItem !== found[0]) {
            found.push(win.activeFocusItem)
            settle()
            verify(orbit.inView(win.activeFocusItem), "out of view: " + win.activeFocusItem.objectName)
            keyClick(Qt.Key_Tab)
        }
        verify(found.length > 1 && win.activeFocusItem === found[0], "the walk comes back to its first stop")
        return found.map(stop => stop.objectName || stop.text)
    }

    // #1664: signing out.
    readonly property var signOutWords: ({
        en: ["Sign out", "You are signed out.",
             "The server did not confirm the sign-out. You may still be signed in there. Please try again."],
        de: ["Abmelden", "Sie sind abgemeldet.",
             "Der Server hat die Abmeldung nicht bestätigt. Möglicherweise sind Sie dort noch angemeldet. Bitte versuchen Sie es erneut."]})
    function signOut(status) {
        press("signOut")
        verify(orbit.signOutReply(status), "one sign-out is on its way")
        settle()
    }

    // #1762: the page Time.
    readonly property var withTime: everything.concat("api.setup-time.v1")
    readonly property var timeStops: ["menuTimer", "menuMilestones", "menuConnections", "menuLinks", "menuTimeSettings", "menuServer"]
        .concat(always.slice(pages.length), "timeLimits", "timeZero")
    readonly property var timeWords: ({
        en: {time: "Time", limits: "Time limits", zero: "At zero", initial: "Initial time", maximum: "Maximum time", unlimited: "No limit",
             end: "Hard end (local time)", none: "No hard end", day: "Date", grace: "Grace period applies", immediate: "Ends immediately",
             period: "Grace period", again: "At the next zero", fresh: "Full period", shared: "Unused time only",
             inactive: "These settings apply only with a grace period.", loading: "Loading settings…",
             open: "The timer has not started yet. These settings are not fixed yet.", locked: "The timer has started. These settings are fixed.",
             403: "Access denied. Only the owner can view these settings.", 503: "Settings unavailable.", unusable: "Invalid settings reply.",
             edit: "Edit time limits", editZero: "Edit what happens at zero"},
        de: {time: "Zeit", limits: "Zeitgrenzen", zero: "Bei null", initial: "Anfangszeit", maximum: "Höchstzeit", unlimited: "Keine Begrenzung",
             end: "Festes Ende (Ortszeit)", none: "Kein festes Ende", day: "Datum", grace: "Nachfrist gilt", immediate: "Sofortiges Ende",
             period: "Nachfrist", again: "Beim nächsten Ablauf", fresh: "Volle Nachfrist", shared: "Nur Rest der Nachfrist",
             inactive: "Diese Einstellungen gelten nur mit Nachfrist.", loading: "Einstellungen werden geladen…",
             open: "Der Timer wurde noch nicht gestartet. Diese Einstellungen stehen noch nicht fest.", locked: "Der Timer wurde gestartet. Diese Einstellungen stehen fest.",
             403: "Zugriff verweigert. Nur der Inhaber kann diese Einstellungen sehen.", 503: "Einstellungen nicht verfügbar.", unusable: "Ungültige Antwort zu den Einstellungen.",
             edit: "Zeitgrenzen bearbeiten", editZero: "Verhalten bei null bearbeiten"}})
    // Replaces what a field holds, as a person does.
    function type(name, text) {
        shown(name).forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_A, Qt.ControlModifier)
        keyClick(Qt.Key_Delete)
        orbit.setClipboard(text)
        if (text)
            keyClick(Qt.Key_V, Qt.ControlModifier)
        settle()
        compare(item(name).text, text)
    }
    // What the page Server says about the file: the rows of U8, U11, SV1 and WV7.
    function hintRows() {
        return [{tag: "en", lock: "You can change the server file only before the timer first starts. Stop the server before editing, then restart it to load changes. After the first Start, leave the file unchanged.",
                 file: "The console steps explain how to edit the file for targets.", rules: "Once saved, rules override the server file.",
                 timer: "Timer settings", source: "Once saved, time settings override the server file.", old: "Set in the server file.",
                 trial: "Try a synthetic cheer with the current rules, initial time and maximum. The trial starts at zero points and changes nothing live. Nothing goes to Twitch or chat.",
                 excludes: "The trial excludes other events, live state including the hard end, permissions, milestones and providers.",
                 gone: ["The console steps show where the server file is and how to change it (steps 1 to 9). For rules, targets or times, change those entries instead of the ones in steps 5 and 6. The installation guide has a complete example.",
                        "Try one synthetic cheer with the server file’s rules, initial time and time limit. The trial starts with zero points. It changes nothing live and sends nothing to Twitch or chat.",
                        "The console steps explain how to edit the file for rules and targets.",
                        "The console steps show where the server file is and how to change it (steps 1 to 9). For targets or times, change those entries instead of the ones in steps 5 and 6. The installation guide has a complete example."],
                 // Without the page Time.
                 plain: ["The console steps show where the server file is and how to change it (steps 1 to 9). For targets or times, change those entries instead of the one in step 5. The installation guide has a complete example.",
                         "Try one synthetic cheer with the current rules, initial time and time limit. The trial starts with zero points. It changes nothing live and sends nothing to Twitch or chat."],
                 deadline: "The hard end has been reached. Change it on the page Time before the first Start.",
                 oldDeadline: "The hard end has been reached. Before the first Start you can change it in the server file."},
                {tag: "de", lock: "Sie können die Serverdatei nur vor dem ersten Timerstart ändern. Halten Sie den Server vor dem Bearbeiten an und starten Sie ihn danach neu, um die Änderungen zu laden. Lassen Sie die Datei nach dem ersten Start unverändert.",
                 file: "Die Konsolenanleitung erklärt, wie Sie die Datei für Ziele ändern.", rules: "Gespeicherte Regeln haben Vorrang vor der Serverdatei.",
                 timer: "Timer-Einstellungen", source: "Gespeicherte Zeiteinstellungen haben Vorrang vor der Serverdatei.", old: "In der Serverdatei festgelegt.",
                 trial: "Testen Sie einen künstlichen Cheer mit den aktuellen Regeln, der Anfangszeit und der Höchstzeit. Der Test startet bei null Punkten und ändert keine Live-Daten. Nichts geht an Twitch oder den Chat.",
                 excludes: "Der Test berücksichtigt keine anderen Ereignisse, keinen Livezustand einschließlich des festen Endes, keine Berechtigungen, Meilensteine oder Anbieter.",
                 gone: ["Die Konsolenanleitung zeigt, wo die Serverdatei liegt und wie Sie sie ändern (Schritte 1 bis 9). Für Regeln, Ziele oder Zeiten ändern Sie die entsprechenden Einträge anstelle der Einträge aus Schritt 5 und 6. Die Installationsanleitung enthält ein vollständiges Beispiel.",
                        "Testen Sie einen künstlichen Cheer mit den Regeln, der Anfangszeit und der Höchstzeit aus der Serverdatei. Der Test beginnt mit null Punkten. Er ändert nichts am Livebetrieb und sendet nichts an Twitch oder den Chat.",
                        "Die Konsolenanleitung erklärt, wie Sie die Datei für Regeln und Ziele ändern.",
                        "Die Konsolenanleitung zeigt, wo die Serverdatei liegt und wie Sie sie ändern (Schritte 1 bis 9). Für Ziele oder Zeiten ändern Sie die entsprechenden Einträge anstelle der Einträge aus Schritt 5 und 6. Die Installationsanleitung enthält ein vollständiges Beispiel."],
                 plain: ["Die Konsolenanleitung zeigt, wo die Serverdatei liegt und wie Sie sie ändern (Schritte 1 bis 9). Für Ziele oder Zeiten ändern Sie die entsprechenden Einträge anstelle des Eintrags aus Schritt 5. Die Installationsanleitung enthält ein vollständiges Beispiel.",
                         "Testen Sie einen künstlichen Cheer mit den aktuellen Regeln, der Anfangszeit und der Höchstzeit. Der Test beginnt mit null Punkten. Er ändert nichts am Livebetrieb und sendet nichts an Twitch oder den Chat."],
                 deadline: "Das feste Ende ist erreicht. Ändern Sie es vor dem ersten Start auf der Seite „Zeit“.",
                 oldDeadline: "Das feste Ende ist erreicht. Vor dem ersten Start können Sie es in der Serverdatei ändern."}]
    }
    // By mouse, once it is in view.
    function click(name) {
        shown(name).forceActiveFocus(Qt.TabFocusReason)
        settle()
        mouseClick(item(name))
        settle()
    }

    // What the page Server says below the rules and the targets, and how often it names the file.
    function checkSources(row, said, files) {
        const below = page => said[said.indexOf(titleIn(row.tag, page)) + 2]
        compare([below("Rules"), below("Milestones"), said.filter(text => text === row.old).length], [row.rules, row.old, files])
    }
    function titleIn(language, page) { return page === "Rules" ? ruleWords[language].title : titles[language][page] }
    // The other hints on the page Server, and none that sends the owner to the file.
    function checkHints(row) {
        const said = texts(item("guidedSetup")), at = text => said.indexOf(text)
        compare([said[at(row.lock) + 1], said[at(row.timer) + 2], said[at(row.excludes) - 1]], [row.file, row.source, row.trial])
        checkSources(row, said, 1)
        compare(row.gone.concat(row.plain, row.oldDeadline).filter(text => texts().includes(text)), [])
    }

    // #1784: the page Rules.
    readonly property var withRules: withTime.concat("api.setup-rules.v1")
    readonly property var ruleWords: ({
        en: {title: "Rules", on: "On", off: "Off", none: "None", previous: "Previous rules", next: "Next rules",
             priority: "Priority", group: "Group", excludes: "Excludes", actions: "What this rule changes",
             order: "Only one eligible rule per group can run. Higher priority wins, then list order.",
             minute: "Time: +0:01:00", both: "Time: -0.40 ms\nPoints: 1.20e+03 millionths of a point",
             empty: "No rules are in use.", future: "This app cannot display these rules.",
             when: ["When", "Subscription", "If", "Subscription tier equal to “1000”", "Or", "Cheer", "If", "Bits at least 100"]},
        de: {title: "Regeln", on: "Ein", off: "Aus", none: "Keine", previous: "Vorherige Regeln", next: "Weitere Regeln",
             priority: "Priorität", group: "Gruppe", excludes: "Schließt aus", actions: "Was diese Regel ändert",
             order: "Je Gruppe kann nur eine zulässige Regel gelten. Die höhere Priorität entscheidet, dann die Reihenfolge.",
             minute: "Zeit: +0:01:00", both: "Zeit: -0.40 ms\nPunkte: 1.20e+03 Millionstel eines Punkts",
             empty: "Es sind keine Regeln eingerichtet.", future: "Diese App kann diese Regeln nicht anzeigen.",
             when: ["Wann", "Abonnement", "Falls", "Abostufe gleich „1000“", "Oder", "Cheer", "Falls", "Bits mindestens 100"]}})
    function rulesTexts(picture) {
        verify(!picture || orbit.capture("rules-" + picture), "picture")
        return texts(item("rulesPanel"))
    }
    // Opens the page with this answer to every read.
    function enterRules(answer, options = {}) {
        enter(Object.assign({capabilities: withRules, timer: "ready", setup: 0}, options))
        shown("timerPanel")
        orbit.rules(answer)
        press("menuRules")
    }
    function begin(rules, time, options) {
        enterRules(rules, options)
        verify(texts(item("rulesPanel")).length > 9, "the rules are there")
        compare(rulesTexts()[0], rules === "G" ? "1. Subscription or cheer" : "1. Alpha")
        orbit.time(time)
        settle()
        shown("rulesSwitch")
    }
}
