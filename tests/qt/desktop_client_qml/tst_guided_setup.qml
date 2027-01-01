// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtTest
import Subathon.Desktop

TestCase {
    name: "GuidedSetup"
    when: windowShown
    property var win
    property var panel
    readonly property string checking: "Guided setup · Checking setup…"
    readonly property string started: "Guided setup · The timer has already started"
    readonly property string deadline: "The hard end has been reached. Before the first Start you can change it in the server file."
    readonly property string permission: "The server does not allow this account to start the timer. This app cannot change that."
    readonly property string unavailable: "Setup status is temporarily unavailable."
    readonly property string scoreChange: "Score change (points)"
    readonly property string scoreChangeGerman: "Änderung des Punktestands (Punkte)"

    function cleanup() {
        panel = null
        win = null
        milestoneScenario.close()
        orbit.close()
    }

    function item(name) { return findChild(win.contentItem, name) }

    // The texts in order. Every visible button, also a disabled one, adds its name to `names`.
    function texts(root, inspect = false, names = []) {
        if (!root || !root.visible)
            return []
        if (root instanceof T.AbstractButton)
            names.push(root.objectName)
        if (root instanceof TextInput)
            return [root.text]
        if (root instanceof Text) {
            if (inspect) {
                verify(!root.truncated && root.contentWidth <= root.width + 1, root.text)
                const x = root.mapToItem(win.contentItem, 0, 0).x
                verify(x >= 0 && x + root.width <= win.width + 1, root.text)
                verify(root.color.hslLightness > 0.6, root.text)
            }
            return [root.text]
        }
        let result = []
        for (const child of root.children)
            result = result.concat(texts(child, inspect, names))
        return result
    }
    function buttons(root = panel) {
        const names = []
        texts(root, false, names)
        return names
    }

    // The visible text right after a visible caption.
    function valueOf(words, caption) {
        const index = words.indexOf(caption)
        verify(index >= 0, caption)
        return words[index + 1]
    }

    function signIn() {
        verify(milestoneScenario.signIn())
        click("menuServer")
    }

    // The texts of all pages together; afterwards Server is open.
    function everywhere() {
        return ["menuTimer", "menuConnections", "menuServer"].filter(name => item(name).visible)
            .reduce((found, name) => { click(name); return found.concat(texts(win.contentItem)) }, [])
    }

    function open(status = true, trial = true, panels = false) {
        win = milestoneScenario.openGuide(status, trial, panels)
        verify(!!win && win.visible)
        win.width = win.minimumWidth
        win.height = win.minimumHeight
        verify(milestoneScenario.languageModel().setLanguage("en"))
        panel = item("guidedSetup")
        compare(texts(panel), [])
        signIn()
        if (status)
            compare([texts(panel), buttons()], [[checking], []])
    }

    function answer(code) {
        tryVerify(() => milestoneScenario.setupPending())
        verify(milestoneScenario.setupReply(code))
        wait(50)
    }

    function click(name) {
        const button = item(name)
        verify(button.visible && button.enabled)
        button.clicked()
        wait(40)
    }

    function test_M_first_data() {
        return [{tag:"missing", status:false, trial:false}, {tag:"trial", status:false, trial:true},
                {tag:"error", status:true, trial:false}, {tag:"both", status:true, trial:true}]
    }
    function test_M_first(row) {
        open(row.status, row.trial)
        if (row.status)
            answer(503)
        const notice = row.status ? unavailable : "This server does not offer setup status."
        const body = texts(panel)
        if (!row.trial)
            compare(body, [notice])
        else {
            verify(body.includes(notice) && body.includes("Hide setup"))
            click("runTrial")
            verify(milestoneScenario.trialReply(true))
            verify(texts(panel).includes("+0:01:00"))
        }
    }

    function test_M_steps() {
        open(true, true, true)
        answer(0)
        const before = texts(panel)
        let index = -1
        for (const step of ["Owner account", "Public URL", "Setup language", "Time zone",
                            "Reporting currency", "Services", "Timer settings", "Rules",
                            "Milestones", "Scene publication", "Full simulation", "Start"]) {
            index = before.indexOf(step, index + 1)
            verify(index >= 0, step)
        }
        compare(before[before.indexOf("Full simulation") + 1], "Not available yet")
        verify(before.includes("No limit") && before.includes("Hide setup"))
        verify(before.includes("Console steps are unavailable. Check the Connections page."))
        verify(!before.includes("Show console steps"))
        verify(before.includes("No blockers reported. The server checks again when you start."))
        verify(before.includes("Check the Timer page. Start is not available right now."))
        verify(milestoneScenario.answerProviders(true))
        tryVerify(() => texts(panel).includes("Show console steps"))
        compare(buttons(), ["setupToggle", "consoleJump", "runTrial"])
        click("setupToggle")
        answer(2)
        click("menuTimer")
        const start = item("timerStart")
        const live = texts(item("timerPanel"))
        compare(live.slice(live.indexOf(start.text) - 3, live.indexOf(start.text)),
                ["Start blockers", deadline, permission])
        compare(everywhere().filter(s => s === deadline).length, 1)
        tryVerify(() => texts(panel).includes(unavailable))
        verify(!everywhere().includes(permission))
        answer(503)
        verify(texts(panel).includes("Show setup") && texts(panel).includes(unavailable))
        answer(2)
        verify(texts(panel).includes("Show setup"))
        click("menuTimer")
        verify(texts(item("timerPanel")).includes(deadline))
        click("menuServer")
        click("setupToggle")
        click("consoleJump")
        const guide = item("consoleGuide")
        tryVerify(() => Math.abs(guide.mapToItem(win.contentItem, 0, 0).y - 20) < 2)
        const all = everywhere().join("\n")
        compare(all.split("Before you begin").length, 2)
        verify(all.includes("Twitch 1.") && all.includes("StreamElements 1."))
        milestoneScenario.loseServer()
        compare(texts(panel), [])
        click("menuConnections")
        verify(guide.visible)
        verify(milestoneScenario.reconnectGuide(false))
        answer(2)
        verify(!item("menuTimer").visible)
        click("menuServer")
        compare(texts(item("setupBlockers")), ["Start blockers", deadline, permission])
        compare(everywhere().filter(s => s === permission).length, 1)
        verify(texts(panel).includes("Hide setup"))
    }

    function test_N_trial() {
        open()
        answer(0)
        verify(texts(panel).includes("Timer controls are unavailable."))
        answer(1)
        compare(texts(panel), [started, "Show setup"])
        compare(buttons(), ["setupToggle"])
        click("setupToggle")
        click("runTrial")
        verify(texts(panel).includes("Running trial…"))
        verify(milestoneScenario.trialReply(true))
        const input = item("trialBits")
        input.forceActiveFocus()
        answer(1)
        verify(input.activeFocus)
        const en = texts(panel)
        for (const value of ["Hide setup", "Trial only · Twitch cheer",
             "The trial excludes other events, live state including the hard end, permissions, milestones and providers.",
             "Trial result · No live changes", "100", "1", "+0:01:00", "1:01:00", "No"])
            verify(en.includes(value), value)
        compare(valueOf(en, scoreChange), "0")
        verify(milestoneScenario.languageModel().setLanguage("de"))
        milestoneScenario.appearanceModel().appearance = AppearanceModel.Dark
        wait(80)
        const names = [], de = texts(panel, true, names)
        compare(names, ["setupToggle", "runTrial"])
        compare(valueOf(de, scoreChangeGerman), "0")
        verify(de.includes("Nein") && input.activeFocus)
        click("runTrial")
        verify(milestoneScenario.trialReply(false))
        verify(!texts(panel).includes(scoreChangeGerman))
        verify(milestoneScenario.languageModel().setLanguage("en"))
        verify(texts(panel).includes("Trial only · A rule needs information this cheer does not provide."))
    }

    function test_N1_session() {
        open()
        answer(1)
        compare(texts(panel), [started, "Show setup"])
        tryVerify(() => texts(panel).includes(unavailable))
        for (const code of [503, 200, 403]) {
            answer(code)
            const notice = code === 503 ? unavailable : code === 403
                ? "Setup status is restricted to the signed-in owner." : "The server sent an invalid setup status."
            compare(texts(panel), ["Guided setup", "Show setup", notice])
        }
        answer(1)
        compare(texts(panel), [started, "Show setup"])
        click("setupToggle")
        answer(401)
        compare(texts(panel), [])
        signIn()
        compare(texts(panel), [checking])
        answer(1)
        compare(texts(panel), [started, "Show setup"])
        click("setupToggle")
        click("runTrial")
        verify(milestoneScenario.trialReply(true))
        compare(valueOf(texts(panel), scoreChange), "0")
        milestoneScenario.loseServer()
        compare(texts(panel), [])
        compare(item("trialBits").text, "")
        verify(milestoneScenario.reconnectGuide(false))
        verify(!texts(panel).includes(checking))
        answer(1)
        answer(1)
        verify(texts(panel).includes("Hide setup") && !texts(panel).includes(scoreChange))
        milestoneScenario.loseServer()
        verify(milestoneScenario.reconnectGuide(true))
        signIn()
        compare(texts(panel), [checking])
        answer(1)
        compare(texts(panel), [started, "Show setup"])
        cleanup()
        open()
        answer(0)
        verify(texts(panel).includes("Hide setup") && !texts(panel).includes(scoreChange))
    }

    // G1 (#1702, #1817): the setup page names Connections first. The console steps stay the other way
    // for Twitch only, and StreamElements is optional.
    function test_G1_link_data() {
        return [{tag: "en", state: "At least one service is configured",
                 facts: ["Twitch", "Return address set", "Yes", "Broadcaster linked", "Unknown", "StreamElements", "Configured", "No", "Token stored", "Unknown"],
                 link: "Check Connections to link Twitch. If that option is missing, use the server console. StreamElements is optional. If Connections offers it, you can enter the token there.",
                 help: "If the shell prompt returns early, input appears or you are unsure which program is waiting, stop. Keep the browser and terminal private. Never put a private value in a command, a message or a log. In the desktop app, use only the dedicated field."},
                {tag: "de", state: "Mindestens ein Dienst ist eingerichtet",
                 facts: ["Twitch", "Rücksprungadresse vorhanden", "Ja", "Kanal verknüpft", "Unbekannt", "StreamElements", "Konfiguriert", "Nein", "Token gespeichert", "Unbekannt"],
                 link: "Öffnen Sie „Verbindungen“, um Twitch zu verknüpfen. Fehlt diese Option, verwenden Sie die Serverkonsole. StreamElements ist optional. Wird es unter „Verbindungen“ angeboten, können Sie das Token dort eingeben.",
                 help: "Erscheint die Eingabeaufforderung zu früh, wird Ihre Eingabe sichtbar oder ist unklar, welches Programm wartet, halten Sie an. Halten Sie Browser und Terminal privat. Geben Sie private Werte niemals in Befehle, Nachrichten oder Protokolle ein. Verwenden Sie in der Desktop-App nur das dafür vorgesehene Feld."}]
    }
    function test_G1_link(row) {
        win = orbit.openGuide(true, false, true)
        verify(orbit.languageModel().setLanguage(row.tag) && orbit.signIn())
        verify(orbit.answerProviders(true) && orbit.setupReply(3))
        click("menuServer")
        click("setupToggle")
        const page = texts(item("guidedSetup"))
        compare(buttons(item("guidedSetup")), ["setupToggle", "consoleJump"])
        compare([row.state, row.link].map(text => page.includes(text)), [true, true])
        const from = page.indexOf("Twitch") // #1712: the same words as on Connections
        compare(page.slice(from, from + row.facts.length), row.facts)
        win.reveal(item("consoleJump"))
        verify(orbit.capture("guide-setup-" + row.tag), "picture")
        click("consoleJump")
        compare(texts(item("consoleGuide")).includes(row.help), true)
        // The commands that the page shows.
        const edits = root => !root.visible ? [] : root instanceof TextEdit ? [root.text]
            : Array.from(root.children).reduce((found, child) => found.concat(edits(child)), [])
        const commands = edits(item("consoleGuide"))
        for (const command of ["application", "link", "complete"])
            verify(commands.includes("/opt/subathon/bin/subathon-server twitch-" + command + " --runtime-directory /run/subathon-server"), command)
        compare(commands.filter(command => command.includes("streamelements")), [])
    }
}
