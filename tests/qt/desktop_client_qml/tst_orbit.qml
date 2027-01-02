// SPDX-License-Identifier: GPL-3.0-or-later
// #1601, #1656, #1663: the look of the shipped window, connecting, first setup, recovery and sign-in.
// Rows A-J are the examples table of the pull request. All values are synthetic.
import QtQuick
import QtQuick.Controls.Basic
import QtTest
import Subathon.Desktop

TestCase {
    name: "OrbitWindow"
    when: windowShown

    property var win
    readonly property string origin: "http://127.0.0.1"
    readonly property var both: ["api.login.v1", "api.owner-setup.v1"]
    readonly property var everything: both.concat(["api.timer-lifecycle.v1", "api.milestone-progress.v1",
        "api.provider-status.v1", "api.setup-status.v1", "api.setup-trial.v1"])
    readonly property var dark: ({page: "#1c1b1e", panel: "#232226", input: "#19181b", accent: "#52bfe0", ink: "#f1f0f3"})
    readonly property var light: ({page: "#e9e9eb", panel: "#f7f7f8", input: "#ffffff", accent: "#0b6685", ink: "#1c1b1f"})
    readonly property string created: "Owner created. Sign in with the new username and password."

    function cleanup() {
        win = null
        orbit.close()
    }

    // The default window is tall enough to keep every control in reach of the mouse.
    function open(capabilities = both, width = 1100, height = 1100) {
        win = orbit.launch(capabilities)
        verify(!!win && win.visible && width >= 940 && height >= 600)
        win.width = width
        win.height = height
        choose("en", false)
        win.requestActivate()
        tryVerify(() => win.active)
    }

    function choose(language, darkTheme) {
        verify(orbit.languageModel().setLanguage(language))
        orbit.appearanceModel().appearance = darkTheme ? AppearanceModel.Dark : AppearanceModel.Light
        settle()
    }

    function settle() { wait(20) }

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

    function hidden(...names) {
        return names.every(name => !findChild(win.contentItem, name)?.visible)
    }

    function click(name) {
        verify(shown(name).enabled, "disabled: " + name)
        settle()
        mouseClick(item(name))
        settle()
    }

    // The keyboard reaches a control at any window size.
    function press(name, key = Qt.Key_Space) {
        verify(shown(name).enabled, "disabled: " + name)
        item(name).forceActiveFocus(Qt.TabFocusReason)
        keyClick(key)
        settle()
    }

    function go(page) { press("menu" + page) }

    function texts(root = win.contentItem) {
        if (!root.visible)
            return []
        let found = root instanceof Text ? [root.text] : []
        for (const child of root.children)
            found = found.concat(texts(child))
        return found
    }

    function names(controls) { return controls.map(name => orbit.nameOf(shown(name))) }

    function connectTo(address = origin) {
        item("address").text = address
        press("connectButton")
    }

    function fill(code, name = "u".repeat(8), secret = "p".repeat(8)) {
        shown("setupCode").text = code
        shown("setupUsername").text = name
        shown("setupPassword").text = secret
    }

    function signIn() {
        shown("username").text = "u".repeat(8)
        shown("password").text = "p".repeat(8)
        press("signIn")
    }

    function codes() {
        return Array.from(item("recoveryCodes").children).filter(
            child => child.objectName === "recoveryCode" && child.visible)
    }

    // Brings a fresh window to one state and returns what must then be visible.
    function reach(state, picture = "") {
        const setup = {"setup-refused": 503, "setup-failed": 400, "setup-no-answer": 0, "recovery": 200, "acknowledged": 200}
        const login = {"login-refused": 403, "login-unavailable": 503, "login-failed": 400, "signed-in": 200, "scrolled": 200}
        const negotiate = {"offline": 0, "mismatch": 409}
        const served = {"login-only": ["api.login.v1"], "setup-only": ["api.owner-setup.v1"], "neither": []}
        if (state === "invalid")
            connectTo("ftp://127.0.0.1")
        if (["initial", "invalid", "connect"].includes(state)) {
            if (state === "connect")
                item("address").text = origin
            return state === "invalid" ? ["addressError"] : ["address", "connectButton"]
        }
        if (state in negotiate)
            orbit.script("negotiate", negotiate[state])
        if (state in served)
            orbit.serve(served[state])
        orbit.postName = state === "connecting" ? picture : ""
        connectTo()
        if (state in setup) {
            orbit.script("owner-setup", setup[state])
            fill("0".repeat(26))
            press("setUp")
            if (state === "recovery")
                return ["recoveryCodes", "copyCodes", "copyCodesNote", "codesSaved"]
            if (state === "acknowledged")
                press("codesSaved")
            return ["setupMessage", "signIn"]
        }
        if (state in login) {
            orbit.script("login", login[state])
            signIn()
            if (login[state] !== 200)
                return ["message", "signIn"]
            tryVerify(() => orbit.setupPending() && orbit.pending() && orbit.providersPending())
            verify(orbit.setupReply(0) && orbit.answer(1) && orbit.answerProviders(true))
            settle()
            for (const [page, part] of [["Timer", "timerPanel"], ["Milestones", "milestonePanel"], ["Connections", "providerPanel"], ["Server", "message"]]) {
                go(page)
                shown(part)
                compare(orbit.problems(win.contentItem), "", page)
            }
            shown("guidedSetup")
            verify(hidden("twitch"), "on Server")
            if (state === "signed-in")
                return ["message", "guidedSetup"]
            press("consoleJump")
            return ["providerPanel"]
        }
        if (state === "reconnecting") {
            orbit.loseServer()
            orbit.nextAttempt()
        }
        if (state === "revealed" || state === "short-code") {
            fill("0".repeat(state === "revealed" ? 26 : 25))
            press(state === "revealed" ? "codeToggle" : "setUp")
        }
        if (state === "focus")
            shown("setupUsername").forceActiveFocus(Qt.TabFocusReason)
        return {"offline": ["retry", "address"], "mismatch": ["address", "connectButton"], "reconnecting": ["address"],
                "revealed": ["codeToggle"], "short-code": ["setupCodeError"], "login-only": ["signIn"],
                "setup-only": ["setUp", "message"], "neither": ["message"]}[state] ?? ["signIn", "setUp"]
    }

    // A. Every screen and state in the plain colours: text at least 4.5:1, nothing cut off.
    // The tag is the picture name (screens in all combinations and sizes, other states once).
    function test_A_states_data() {
        const rows = []
        const add = (state, width, height, language, darkTheme) => rows.push({
            tag: [state, width + "x" + height, language, darkTheme ? "dark" : "light"].join("-"),
            state, width, height, language, darkTheme})
        for (const screen of ["connect", "setup-only", "connected", "recovery", "signed-in"]) {
            for (let i = 0; i < 4; ++i)
                add(screen, 940, 600, i % 2 ? "de" : "en", i > 1)
            add(screen, 1100, 650, "de", true)
            add(screen, 1100, 650, "en", false)
        }
        // "setup-only" is above already and only keeps its place, so that the others keep theirs.
        ["initial", "invalid", "connecting", "offline", "reconnecting", "mismatch", "login-only", "setup-only",
         "neither", "revealed", "short-code", "setup-refused", "setup-failed", "setup-no-answer", "acknowledged",
         "login-refused", "login-unavailable", "login-failed", "focus", "scrolled"].forEach(
            (state, i) => state === "setup-only" || add(state, 940, 600, i % 2 ? "de" : "en", i % 4 > 1))
        return rows
    }

    function test_A_states(row) {
        open(["signed-in", "scrolled"].includes(row.state) ? everything : both, row.width, row.height)
        choose(row.language, row.darkTheme)
        const surfaces = [orbit.surface(shown("addressLabel")), orbit.surface(shown("address"))]
        reach(row.state, row.tag).forEach(shown)
        settle()
        const colors = row.darkTheme ? dark : light
        compare([win.color, ...surfaces].map(String), [colors.page, colors.panel, colors.input])
        compare(orbit.problems(win.contentItem), "")
        verify(hidden("twitch"))
        if (row.state === "connecting") {
            compare(orbit.postStatus, row.language === "de" ? "Verbindung wird hergestellt" : "Connecting")
            compare(orbit.postProblems, "")
        } else {
            verify(orbit.capture(row.tag), "picture")
        }
    }

    // A. Tab reaches every control, scrolls it into view, marks it and says its name.
    function test_A_keyboard_data() {
        const forms = ["username", "password", "signIn", "setupCode", "codeToggle", "setupUsername", "setupPassword", "setUp"]
        return [{tag: "connect-940", state: "connect", width: 940, height: 600, darkTheme: true, controls: ["address", "connectButton"]},
                {tag: "forms-940", state: "connected", width: 940, height: 600, darkTheme: false, controls: forms},
                {tag: "forms-1100", state: "connected", width: 1100, height: 650, darkTheme: true, controls: forms},
                {tag: "recovery-940", state: "recovery", width: 940, height: 600, darkTheme: true,
                 controls: ["recoveryCode", "copyCodes", "codesSaved"]}]
    }

    function test_A_keyboard(row) {
        open(both, row.width, row.height)
        choose("de", row.darkTheme)
        reach(row.state)
        const accent = row.darkTheme ? dark.accent : light.accent
        const reached = []
        let first = null, last = null, marked = 0
        for (let i = 0; i < 40 && (!last || last !== first || i === 1); ++i) {
            keyClick(Qt.Key_Tab)
            settle()
            const now = win.activeFocusItem
            verify(!!now)
            if (last)
                verify(orbit.framePixels(last, accent) < marked, "no focus mark: " + last.objectName)
            first = first ?? now
            last = now
            marked = orbit.framePixels(now, accent)
            reached.push(now.objectName)
            verify(orbit.inView(now), "out of view: " + now.objectName)
            verify(orbit.nameOf(now).length > 0, "no accessible name: " + now.objectName)
        }
        for (const name of ["appearanceSystem", "appearanceLight", "appearanceDark", "languageChoice"].concat(row.controls))
            verify(reached.includes(name), "not reached: " + name)
    }

    // A. Theme and language by keyboard, live, with names; hover and the list stay legible.
    function test_A_liveChoices() {
        // Offscreen has no hover effects of its own; a control asks for them when it is made.
        const hints = Application.styleHints, usual = hints.useHoverEffects
        hints.useHoverEffects = true
        open()
        hints.useHoverEffects = usual
        const appearance = orbit.appearanceModel()
        const choices = ["appearanceSystem", "appearanceLight", "appearanceDark", "languageChoice"]
        press("appearanceDark")
        compare(appearance.appearance, AppearanceModel.Dark)
        verify(item("appearanceDark").checked)
        compare(String(win.color), dark.page)
        press("appearanceSystem")
        for (const systemDark of [true, false]) {
            appearance.setSystemDark(systemDark)
            compare(String(win.color), systemDark ? dark.page : light.page)
        }
        compare(names(choices), ["System", "Light", "Dark", "Language"])
        press("languageChoice", Qt.Key_Down)
        compare(orbit.languageModel().language, "de")
        compare(names(choices), ["System", "Hell", "Dunkel", "Sprache"])
        for (const darkTheme of [false, true]) {
            choose("en", darkTheme)
            for (const name of choices.concat("connectButton")) {
                mouseMove(shown(name))
                settle()
                compare(orbit.problems(item(name)), "", name)
            }
            // The main button is the last one hovered; released outside, it does nothing.
            const button = item("connectButton"), ink = (darkTheme ? dark : light).ink
            const outline = () => [0, 1, 2].filter(y => String(orbit.pixel(button, button.width / 2, y)) === ink).length
            const hovered = outline()
            mousePress(button)
            settle()
            const pressed = outline()
            mouseMove(button, button.width / 2, -60, -1, Qt.LeftButton)
            mouseRelease(button, button.width / 2, -60)
            compare([hovered, pressed], [1, 2], "outline of the main button")
            press("languageChoice")
            const popup = item("languageChoice").popup
            tryVerify(() => popup.opened)
            compare(orbit.problems(popup.contentItem), "")
            popup.close()
        }
    }

    SignalSpy { id: picked; signalName: "activated" }

    // U1 (#501). Choosing by keyboard saves the language, also the one that is shown already.
    function test_A_savedLanguage() {
        const rows = [[0, "English", "en", "Language"], [1, "Deutsch", "de", "Sprache"]]
        const [detected, other] = orbit.germanSystem() ? rows.reverse() : rows
        const check = ([index, text, code, name], file = "[General]\nlanguage=" + code + "\n") => {
            const choice = shown("languageChoice")
            compare([choice.currentIndex, choice.currentText, orbit.languageModel().language, orbit.nameOf(choice)],
                    [index, text, code, name])
            compare(orbit.preferencesFile(), file)
        }
        const show = fresh => {
            win = orbit.openWithPreferences(fresh)
            verify(!!win)
            win.requestActivate()
            tryVerify(() => win.active)
        }
        const chosen = () => picked.signalArguments.map(values => values[0])
        console.info("the computer says: " + detected[2])
        show(true)
        check(detected, "no file")
        const choice = picked.target = shown("languageChoice")
        press("languageChoice")
        tryVerify(() => choice.popup.opened)
        compare(choice.highlightedIndex, detected[0])
        keyClick(Qt.Key_Return)
        tryVerify(() => !choice.popup.visible)
        compare(chosen(), [detected[0]])
        check(detected)
        press("languageChoice", detected[0] ? Qt.Key_Up : Qt.Key_Down)
        compare(chosen(), [detected[0], other[0]])
        check(other)
        picked.target = null
        orbit.close()
        show(false)
        check(other)
    }

    // S1-S6 (#2045): where the choices are saved, and the notice when that fails. The examples table is
    // in the pull request; every profile is new.
    readonly property var notSaved: ({
        en: "This choice could not be saved. It lasts until the program closes.",
        de: "Diese Auswahl konnte nicht gespeichert werden. Sie gilt, bis das Programm geschlossen wird."})
    readonly property string detected: orbit.germanSystem() ? "de" : "en"

    // Opens the smallest window with this preferences file, on request signed in.
    function start(path, signedIn = false, capabilities = both) {
        orbit.close()
        win = orbit.launchAt(capabilities, path)
        verify(!!win)
        win.width = 940
        win.height = 600
        win.requestActivate()
        tryVerify(() => win.active)
        if (signedIn)
            enter()
        verify(hidden("saveNotice"), "no notice on opening")
    }
    function enter() {
        connectTo()
        signIn()
        shown("pageTitle")
    }
    // Chooses by keyboard in the list, also the entry that is shown already.
    function pick(code) {
        const choice = shown("languageChoice"), index = ["en", "de"].indexOf(code)
        press("languageChoice")
        tryVerify(() => choice.popup.opened)
        if (choice.highlightedIndex !== index)
            keyClick(index ? Qt.Key_Down : Qt.Key_Up)
        keyClick(Qt.Key_Return)
        tryVerify(() => !choice.popup.visible)
        chosen(code)
        verify(waitForPolish(win))
    }
    function chosen(code, theme = orbit.appearanceModel().appearance) {
        compare([orbit.languageModel().language, item("languageChoice").currentIndex, orbit.appearanceModel().appearance],
                [code, code === "de" ? 1 : 0, theme])
    }
    // The notice is the first thing on the page, whole, legible and as wide as the page.
    function noticed(code) {
        const notice = shown("saveNotice"), title = item("pageTitle")
        const top = part => part.mapToItem(win.contentItem, 0, 0).y
        compare([notice.text, orbit.nameOf(notice)], [notSaved[code], notSaved[code]])
        compare(notice.width, title.width)
        verify(title.visible ? top(notice) + notice.height <= top(title)
                             : top(notice) >= top(shown("languageChoice")) + item("languageChoice").height
                               && top(notice) + notice.height <= top(shown("addressLabel")), "place")
        verify(orbit.inView(notice), "in view")
        compare(orbit.problems(win.contentItem), "")
        compare([orbit.profileEntries(), orbit.preferencesFile("blocked")], [["blocked"], "stop"])
    }

    function test_S1_programFolder() {
        verify(orbit.newProfile(["Mein Büro", "profile"]))
        const file = "Mein Büro/data/preferences.ini"
        const path = orbit.choosePath(true, orbit.inProfile("Mein Büro"), orbit.inProfile("profile"))
        compare(path, orbit.inProfile(file))
        start(path)
        compare(orbit.profileEntries(), ["Mein Büro", "profile"])
        press("appearanceDark")
        pick("de")
        verify(hidden("saveNotice"))
        compare(orbit.profileEntries(), ["Mein Büro", "Mein Büro/data", file, "profile"])
        compare(orbit.preferencesFile(file), "[General]\nappearance=dark\nlanguage=de\n")
        start(path)
        chosen("de", AppearanceModel.Dark)
        orbit.close()
        verify(orbit.moveFolder("Mein Büro", "Umzug"))
        start(orbit.choosePath(true, orbit.inProfile("Umzug"), orbit.inProfile("profile")))
        chosen("de", AppearanceModel.Dark)
        compare(orbit.profileEntries(), ["Umzug", "Umzug/data", "Umzug/data/preferences.ini", "profile"])
    }

    function test_S2_noFolder() {
        verify(orbit.newProfile(["profile"]))
        compare(["", "app"].map(program => orbit.choosePath(true, program, orbit.inProfile("profile"))), ["", ""])
        start("")
        press("appearanceDark")
        pick("de")
        chosen("de", AppearanceModel.Dark)
        verify(hidden("saveNotice"))
        compare(orbit.profileEntries(), ["profile"])
    }

    function test_S3_linux() {
        verify(orbit.newProfile(["app", "config"]))
        const file = "config/subathon-desktop/preferences.ini", path = orbit.inProfile(file)
        compare(orbit.choosePath(false, orbit.inProfile("app"), orbit.inProfile("config/subathon-desktop")), path)
        start(path)
        press("appearanceLight")
        pick("en")
        verify(hidden("saveNotice"))
        compare(orbit.profileEntries(), ["app", "config", "config/subathon-desktop", file])
        compare(orbit.preferencesFile(file), "[General]\nappearance=light\nlanguage=en\n")
    }

    function test_S4_themeNotSaved() {
        for (const signedIn of [false, true]) {
            verify(orbit.newProfile([], true))
            start(orbit.inProfile("blocked/preferences.ini"), signedIn, everything)
            chosen(detected, AppearanceModel.System)
            press("appearanceDark")
            chosen(detected, AppearanceModel.Dark)
            compare(String(win.color), dark.page)
            noticed(detected)
            if (!signedIn) {
                enter()
                noticed(detected)
            }
            // The page with the setup is longer than the window. It moves away, the notice does not.
            tryVerify(() => orbit.setupPending())
            verify(orbit.setupReply(0))
            press("menuServer")
            const title = shown("pageTitle")
            let view = title
            while (view.contentY === undefined)
                view = view.parent
            keyClick(Qt.Key_PageDown)
            settle()
            verify(title.mapToItem(view, 0, title.height).y <= 0, "scrolled")
            verify(orbit.inView(shown("saveNotice")), "in view on a scrolled page")
        }
        verify(orbit.unblock())
        press("appearanceLight")
        verify(hidden("saveNotice"), "saved")
        compare(orbit.preferencesFile("blocked/preferences.ini"), "[General]\nappearance=light\n")
    }

    function test_S5_languageNotSaved() {
        const other = detected === "de" ? "en" : "de"
        for (const signedIn of [false, true]) {
            verify(orbit.newProfile([], true))
            start(orbit.inProfile("blocked/preferences.ini"), signedIn)
            for (const code of [detected, other]) {
                pick(code)
                noticed(code)
            }
        }
        start(orbit.inProfile("blocked/preferences.ini"))
        chosen(detected)
        pick(detected)
        verify(orbit.unblock())
        press("appearanceLight")
        compare(shown("saveNotice").text, notSaved[detected], "the language is still not saved")
        pick(detected)
        verify(hidden("saveNotice"), "saved")
    }

    // Q1-Q3 (#501): the format of numbers and dates beside the language. The examples table is in the pull request.
    readonly property var formats: ({
        en: ["Numbers and dates", "Default", "English (US)", "German (Germany)"],
        de: ["Zahlen und Daten", "Standard", "Englisch (USA)", "Deutsch (Deutschland)"]})
    readonly property var allOffers: everything.concat(["rates", "credited-support", "overlay-links", "setup-time", "setup-rules", "contribution-review"].map(name => "api." + name + ".v1"))

    // The chosen format in the model, in the closed list and for a screen reader.
    function formatIs(index, code = "en") {
        const choice = shown("formatChoice"), [label, ...names] = formats[code]
        compare([orbit.languageModel().formatChoice, choice.currentIndex, choice.displayText, orbit.nameOf(choice), orbit.describe(choice)],
                [["", "en_US", "de_DE"][index], index, [names[0], "1.5", "1,5"][index], label, names[index]])
    }
    // The opened list: every entry whole and legible, and all of it in the window.
    function formatList(code = "en") {
        const popup = item("formatChoice").popup, list = popup.contentItem
        tryVerify(() => popup.opened)
        compare([texts(list), orbit.problems(list), orbit.inView(list)], [formats[code].slice(1), "", true])
        return Array.from(list.contentItem.children).filter(entry => entry.text)
    }
    // Chooses by keyboard, also the entry that is shown already.
    function pickFormat(index) {
        press("formatChoice")
        const choice = item("formatChoice")
        formatList()
        for (let i = 0; i < 2 && choice.highlightedIndex !== index; ++i)
            keyClick(choice.highlightedIndex < index ? Qt.Key_Down : Qt.Key_Up)
        keyClick(Qt.Key_Return)
        tryVerify(() => !choice.popup.visible)
        formatIs(index)
        verify(waitForPolish(win))
    }

    function test_Q1_format() {
        verify(orbit.newProfile([]))
        const path = orbit.inProfile("preferences.ini"), file = format => "[General]\nappearance=dark\nformatLocale=" + format + "\nlanguage=en\n"
        start(path)
        pick("en")
        for (const [code, darkTheme] of [["de", false], ["en", false], ["de", true], ["en", true]]) {
            choose(code, darkTheme)
            const before = orbit.preferencesFile()
            mouseClick(shown("formatChoice"))
            formatList(code)
            keyClick(Qt.Key_End)
            keyClick(Qt.Key_Escape)
            formatIs(0, code)
            compare([orbit.preferencesFile(), orbit.problems(win.contentItem)], [before, ""], "only opened")
        }
        mouseClick(item("formatChoice"))
        mouseClick(formatList()[2])
        formatIs(2)
        compare(orbit.preferencesFile(), file("de_DE"))
        // At the foot of the fullest menu, and with the focus back at the top.
        start(path, true, allOffers)
        press("signOut")
        verify(orbit.signOutReply(503))
        const stops = ["menuRates", "menuServer", "signOut", "signOutMessage", "appearanceDark", "formatChoice", "languageChoice"]
        for (const code of ["de", "en"]) {
            choose(code, true)
            formatIs(2, code)
            const [rates, server, out, message, theme, format, language] = stops.map(name => shown(name).mapToItem(win.contentItem, 0, 0, item(name).width, item(name).height))
            compare([rates.height, server.bottom < out.y, message.bottom < theme.y, theme.bottom < format.y, format.y === language.y, format.right < language.x, language.right <= 12 + 199],
                    [21, true, true, true, true, true, true])
            press("appearanceDark")
            for (const [key, name] of [[Qt.Key_Tab, "formatChoice"], [Qt.Key_Tab, "languageChoice"], [Qt.Key_Backtab, "formatChoice"]]) {
                const list = item(name), text = list.contentItem, unmarked = orbit.framePixels(list, dark.accent)
                keyClick(key)
                compare([win.activeFocusItem.objectName, orbit.inView(list), text.leftPadding + text.contentWidth + text.rightPadding <= text.width], [name, true, true])
                verify(orbit.framePixels(list, dark.accent) > unmarked, "focus mark: " + name)
            }
            keyClick(Qt.Key_Space)
            formatList(code)
            keyClick(Qt.Key_Escape)
            compare(orbit.problems(win.contentItem), "")
        }
        orbit.expireSession()
        settle()
        compare([win.activeFocusItem.objectName, hidden("menuServer")], ["formatChoice", true])
        pickFormat(0)
        compare(orbit.preferencesFile(), file(""))
        start(path)
        formatIs(0)
        verify(orbit.newProfile([]))
        start(orbit.inProfile("preferences.ini"))
        formatIs(0, detected)
        compare(orbit.preferencesFile(), "no file")
    }

    function test_Q2_formatNotSaved() {
        for (const [lost, again, other] of [["formatLocale", () => pickFormat(2), () => pick("en")], ["language", () => pick("en"), () => pickFormat(2)]]) {
            verify(orbit.newProfile([], true))
            const file = "blocked/preferences.ini"
            start(orbit.inProfile(file))
            pick("en")
            if (lost === "formatLocale") {
                pickFormat(2)
                noticed("en")
                enter()
                noticed("en")
            }
            verify(orbit.unblock())
            press("appearanceLight")
            other()
            formatIs(2)
            compare([shown("saveNotice").text, orbit.preferencesFile(file).includes(lost)], [notSaved.en, false], lost)
            again()
            compare([hidden("saveNotice"), orbit.preferencesFile(file)], [true, "[General]\nappearance=light\nformatLocale=de_DE\nlanguage=en\n"])
        }
    }

    function test_Q3_formatOfTargets() {
        const machine = orbit.fixLocale(true)
        try {
            start("", true, ["api.login.v1", "api.setup-milestones.v1"])
            choose("en", false)
            shown("formatChoice")
            go("Milestones")
            orbit.targets("G")
            settle()
            click("savedTarget1")
            press("milestoneEdit")
            const input = shown("milestonePoints"), second = item("savedTarget1"), setup = win.milestoneSetup
            orbit.setClipboard("251,25")
            input.selectAll()
            keyClick(Qt.Key_V, Qt.ControlModifier)
            // The points on the line, for a screen reader and how often on the page; the other line, the chosen one and the draft.
            const all = () => [texts(second)[0], orbit.nameOf(second), texts(item("targetsPage")).filter(text => text === texts(second)[0]).length,
                               orbit.nameOf(item("savedTarget0")), orbit.selectedOf(second), input.text, setup.draft.canSave, setup.messageIds.length]
            for (const [index, points] of [[1, "250.5"], [2, "250,5"], [1, "250.5"], [2, "250,5"]]) {
                pickFormat(index)
                compare(all(), [points, points + ", Milestone 2", 2, "100, First", true, "251,25", true, 0])
            }
            const reads = orbit.targetsGiven("G")
            tryVerify(() => orbit.targetsGiven("G") > reads)
            compare([setup.draft.canSave, setup.messageIds.length], [true, 0], "the same targets again are no change")
            press("milestoneDiscard")
            press("milestoneRemove")
            compare(all().slice(0, 3), ["250,5", "250,5, Milestone 2", 3])
            compare(orbit.targetsSaves().length, 0)
        } finally {
            compare(orbit.fixLocale(false), machine, "the locale is back")
        }
    }

    function test_S6_caches() {
        const [usual, linux, windows, host] = startupCaches
        compare([linux, windows, host], ["unset, shaders", "aot, no shaders", Qt.platform.os === "windows" ? "aot, no shaders" : usual])
    }

    // F1, F2, F5 (#2049): the built-in font. The examples table is in the pull request. The sums are our own.
    readonly property var pinned: ({
        "NotoSans-Regular.ttf": "621572 478c558ea716033cd60c03438f628dfa75694dcf6b5f6d505a2f05fd2b4f3823",
        "NotoSans-Bold.ttf": "631484 1df075a380fc7cb898acf64c1f7b3b4dd780de3caa860178bf929de35817a913",
        "OFL.txt": "4396 cee9892f9f0cc8fe882c9e9537ee6a89621d86ee7ceaf70b02e2b2b1c25c061a"})

    function test_F1_builtInFont() {
        open()
        for (const name in pinned)
            compare(orbit.fontFile(name), pinned[name], name)
        const [system, failed, usual] = startupFonts
        compare(failed.slice(0, 3), [false, system[1], 0], "one font is missing: nothing has changed")
        compare(failed[3], ["The built-in font did not load. The font of the system is used."])
        compare([usual[0], usual[2], usual[3]], [true, 2, []])
        for (const [name, weight] of [["NotoSans-Regular.ttf", 400], ["NotoSans-Bold.ttf", 700]]) {
            const face = orbit.selectedFace(weight)
            compare(face.slice(0, 2), ["Noto Sans", String(weight)])
            compare(face, orbit.builtInFace(name), name)
        }
    }

    function test_F2_drawnFont() {
        const regular = ["Noto Sans", "400", "ec92e0c65c4dbe91f5e7874b83c81eef8aedc263d7ba7d1c2123352bdfe3dcfb"]
        const bold = ["Noto Sans", "700", "78ef67d8a33589f5d0432b2531accbcfc18b8c8de3084bbe147e0c338f695061"]
        const check = () => {
            compare(shown("addressLabel").font.weight, 700, "requested weight")
            compare(orbit.drawnFaces(shown("addressLabel")), bold.concat("14"))
            compare(orbit.drawnFaces(shown("address")), regular.concat("16"))
            compare(orbit.drawnFaces(shown("appearanceDark").contentItem), bold.concat("14"))
        }
        const before = orbit.registeredFonts()
        for (const time of ["first", "again"]) {
            open(both, 940, 600)
            item("address").text = origin
            check()
            choose("de", true)
            compare([shown("addressLabel").text, shown("appearanceDark").text], ["Serveradresse", "Dunkel"])
            check()
            verify(orbit.capture("built-in-font-" + time), "picture")
            orbit.close()
        }
        compare(orbit.registeredFonts(), before)
    }

    // F5. The theme buttons alone, in every whole width with room for the words, two gaps of 6 and 2 at each side of a word.
    Component { id: themeButtons; AppearanceSelector {} }
    function test_F5_wholeWords() {
        const row = createTemporaryObject(themeButtons, this), faults = []
        for (const code of ["en", "de"]) {
            verify(languageModel.setLanguage(code))
            const drawn = Array.from(row.children).filter(child => child.contentItem).map(button => button.contentItem)
            compare(drawn.map(label => label.text), code === "de" ? ["System", "Hell", "Dunkel"] : ["System", "Light", "Dark"])
            const least = drawn.reduce((sum, label) => sum + Math.ceil(label.implicitWidth) + 4, 12)
            verify(least <= 240, "at least one width")
            for (let room = Math.max(199, least); room <= 240; ++room) {
                row.room = room
                verify(waitForPolish(row))
                faults.push(...drawn.filter(label => label.lineCount !== 1).map(label => [room, label.text, code].join(" ")))
                if (row.width > room)
                    faults.push(room + " too wide " + code)
            }
        }
        languageModel.setLanguage("en")
        compare(faults.join(", "), "")
    }

    // B. The card tells the actual connection state only; every way on stays reachable.
    function test_B_connect() {
        open()
        for (const word of ["Connected", "Connecting", "Disconnected"])
            verify(!texts().includes(word), word)
        const left = shown("addressLabel").mapToItem(win.contentItem, 0, 0).x
        const right = shown("connectButton").mapToItem(win.contentItem, item("connectButton").width, 0).x
        const labels = names(["address", "connectButton"])
        const offers = []
        const status = expected => {
            settle()
            verify(texts().includes(expected), expected)
            compare(!hidden("retry"), expected === "Disconnected")
            compare(!hidden("signIn"), expected === "Connected")
            offers.push(!hidden("twitch"))
        }
        item("address").text = "ftp://127.0.0.1"
        press("address", Qt.Key_Return)
        compare(shown("addressError").text, "Enter a valid server address. Use HTTPS for remote servers.")
        compare(orbit.posts(), 0)
        keyClick(Qt.Key_Backspace)
        verify(hidden("addressError"))
        orbit.script("negotiate", 0)
        item("address").text = origin
        press("address", Qt.Key_Return)
        compare(orbit.postStatus, "Connecting")
        status("Disconnected")
        verify(!item("address").readOnly)
        orbit.serve(both)
        press("retry")
        status("Connected")
        orbit.loseServer()
        orbit.nextAttempt()
        status("Reconnecting")
        orbit.serve(both)
        orbit.nextAttempt()
        status("Connected")
        compare(offers, [false, false, false, false], "no Twitch sign-in")
        compare(labels, ["Server address", "Connect"])
        verify(Math.abs(left + right - win.width) <= 2 && right - left <= 514, "centred card")
    }

    // B. The accepted address stays in the strip as text to mark and copy, also after sign-in.
    function openStrip(state) {
        open(state === "signed-in" ? everything : both, 940, 600)
        reach(state)
        orbit.setClipboard("untouched")
        const holds = parent => parent.visible && (parent.text === origin ? parent
            : Array.from(parent.children).reduce((found, child) => found || holds(child), null))
        const address = holds(win.contentItem)
        verify(!!address, "the address is shown")
        return address
    }

    function test_B_addressMouse_data() { return [{tag: "connected"}, {tag: "signed-in"}] }

    function test_B_addressMouse(row) {
        const address = openStrip(row.tag)
        mouseDrag(address, 2, address.height / 2, address.width / 2, 0)
        const part = address.selectedText ?? ""
        verify(part.length > 0 && part.length < origin.length && origin.includes(part), "part marked with the mouse")
        compare(orbit.copiedLine(), "untouched")
        keyClick(Qt.Key_C, Qt.ControlModifier)
        compare(orbit.copiedLine(), part)
    }

    function test_B_addressKeyboard_data() { return [{tag: "connected"}, {tag: "signed-in"}] }

    function test_B_addressKeyboard(row) {
        const address = openStrip(row.tag)
        item("languageChoice").forceActiveFocus(Qt.TabFocusReason)
        settle()
        const unmarked = orbit.framePixels(address, light.accent)
        keyClick(Qt.Key_Tab)
        settle()
        verify(win.activeFocusItem === address, "Tab reaches the address")
        verify(orbit.framePixels(address, light.accent) > unmarked, "focus mark")
        verify(orbit.inView(address))
        compare(orbit.nameOf(address), "Server address")
        compare(orbit.problems(win.contentItem), "")
        keyClick(Qt.Key_A, Qt.ControlModifier)
        settle()
        compare(address.selectedText, origin, "all marked")
        verify(orbit.capture("address-940x600-" + row.tag), "picture")
        keyClick(Qt.Key_C, Qt.ControlModifier)
        compare(orbit.copiedLine(), origin)
        orbit.setClipboard("other")
        keyClick(Qt.Key_X)
        keyClick(Qt.Key_Backspace)
        keyClick(Qt.Key_V, Qt.ControlModifier)
        compare(address.text, origin, "read-only")
        verify(orbit.languageModel().setLanguage("de"))
        compare(orbit.nameOf(address), "Serveradresse")
        orbit.loseServer()
        compare(item("address").text, origin, "accepted address kept")
    }

    function test_B_mismatch_data() { return [{tag: "409"}, {tag: "422"}] }

    function test_B_mismatch(row) {
        open()
        orbit.script("negotiate", Number(row.tag))
        connectTo()
        verify(texts().includes("Incompatible server"))
        verify(texts().includes("Use a client and server release that support each other."))
        verify(hidden("signIn", "setUp", "retry"))
        verify(hidden("twitch"), "no Twitch sign-in")
        compare(orbit.posts(), 1)
        orbit.serve(both)
        connectTo("http://127.0.0.1:8080")
        verify(texts().includes("Connected"))
        compare(orbit.posts(), 2)
    }

    // C. Only the advertised forms, side by side with room, else sign-in first.
    function test_C_forms_data() {
        return [{tag: "both", login: true, setup: true}, {tag: "login", login: true, setup: false},
                {tag: "setup", login: false, setup: true}, {tag: "neither", login: false, setup: false}]
    }

    function test_C_forms(row) {
        open(both.filter((id, i) => i ? row.setup : row.login))
        connectTo()
        compare([orbit.posts(), orbit.posts("negotiate")], [1, 1])
        compare(!hidden("signIn"), row.login)
        compare(!hidden("setUp"), row.setup)
        compare(texts().includes("Sign-in is not available on this server right now."), !row.login)
        verify(hidden("twitch") && !texts().includes("Sign in with Twitch"), "no Twitch sign-in")
        if (row.login)
            compare(names(["username", "password", "signIn"]), ["Username", "Password", "Sign in"])
        if (row.setup) {
            compare(names(["setupCode", "setupUsername", "setupPassword", "setUp"]),
                    ["Setup code", "Username", "Password", "Create owner"])
            verify(shown("setupHint").text.includes("15 minutes"))
        }
        if (!row.login || !row.setup)
            return
        const at = name => shown(name).mapToItem(win.contentItem, 0, 0)
        for (const width of [win.width, win.minimumWidth]) {
            win.width = width
            settle()
            verify(at("setupTitle").x > at("signIn").x + item("signIn").width, width + ": side by side")
            fuzzyCompare(at("setupTitle").y, at("title").y, 1)
        }
        verify(orbit.languageModel().setLanguage("de"))
        verify(shown("setupHint").text.includes("15 Minuten"))
    }

    // D. Showing the code is a choice; it ends with a submit, a new connection or sign-in.
    function test_D_revealCode_data() { return [{tag: "submit"}, {tag: "replace"}, {tag: "leave"}] }

    function test_D_revealCode(row) {
        open()
        connectTo()
        const value = "0".repeat(26)
        fill(value)
        const code = item("setupCode"), toggle = shown("codeToggle")
        const state = shownCode => {
            compare(code.echoMode, shownCode ? TextInput.Normal : TextInput.Password)
            compare(toggle.text, shownCode ? "Hide code" : "Show code")
            compare(orbit.nameOf(toggle), toggle.text)
            compare(item("setupPassword").echoMode, TextInput.Password)
        }
        state(false)
        click("codeToggle")
        state(true)
        press("codeToggle")
        state(false)
        press("codeToggle")
        state(true)
        verify(code.text === value, "same code")
        if (row.tag === "submit") {
            orbit.codeField = code
            orbit.script("owner-setup", 503)
            click("setUp")
            verify(orbit.codeMaskedOnPost, "masked before the request")
        } else if (row.tag === "replace") {
            orbit.loseServer()
            orbit.serve(both)
            connectTo("http://127.0.0.1:8080")
        } else {
            signIn()
        }
        verify(code.text === "" && item("setupPassword").text === "", "secrets cleared")
        state(false)
    }

    // D. A shown code can be compared as a whole: all 26 characters, as drawn, inside the field.
    function verifyWholeCode() {
        const code = shown("setupCode"), toggle = shown("codeToggle")
        compare(code.echoMode, TextInput.Normal)
        // Positions count from the inner left edge and move with the scrolled text.
        const start = code.positionToRectangle(0).x, end = code.positionToRectangle(26).x
        const inner = code.width - code.leftPadding - code.rightPadding
        verify(end > start && start >= -1 && end <= inner + 1, win.width + " px: code drawn from "
               + Math.round(start) + " to " + Math.round(end) + " in " + Math.round(inner) + " px")
        verify(orbit.inView(code) && orbit.inView(toggle), win.width + " px: field and button in view")
    }

    function showCode(language, width, height) {
        open(both, width, height)
        choose(language, language === "de")
        connectTo()
        fill("W".repeat(26))
        shown("codeToggle").forceActiveFocus(Qt.TabFocusReason)
        click("codeToggle")
    }

    function test_D_wholeCode_data() {
        return [["de", 940, 600], ["de", 1100, 650], ["en", 940, 600]].map(([language, width, height]) => (
            {tag: "code-" + width + "x" + height + "-" + language, language, width, height}))
    }

    function test_D_wholeCode(row) {
        showCode(row.language, row.width, row.height)
        verifyWholeCode()
        compare(orbit.problems(win.contentItem), "")
        verify(orbit.capture(row.tag), "picture")
    }

    // D. The same while an open window grows.
    function test_D_wholeCodeWidening() {
        showCode("de", 940, 1100)
        for (let width = 940; width <= 1100; width += 20) {
            win.width = width
            settle()
            verifyWholeCode()
        }
    }

    // E. Only spaces, CR and LF around the code go; everything else is sent as entered.
    function test_E_exactBytes_data() {
        return [{tag: "padded", code: "ab".repeat(13), around: " \r\n"},
                {tag: "scalars", code: "0".repeat(25) + "\u{1F600}", around: ""}]
    }

    function test_E_exactBytes(row) {
        open()
        connectTo()
        const name = "U" + "u".repeat(7), secret = " " + "p".repeat(8) + " "
        fill("", name, secret)
        orbit.setClipboard(row.around + row.code + row.around)
        item("setupCode").paste()
        click("setUp")
        compare(orbit.posts("owner-setup"), 1)
        verify(orbit.setupSent(row.code, name, secret), "the exact request")
    }

    // F. Without exactly 26 characters nothing is sent and nothing entered is lost.
    function test_F_wrongLength_data() {
        return [{tag: "empty", code: ""}, {tag: "25", code: "0".repeat(25)}, {tag: "27", code: "0".repeat(27)},
                {tag: "padded-25", code: " " + "0".repeat(25)}, {tag: "tab", code: "\t" + "0".repeat(26)},
                {tag: "scalars", code: "0".repeat(24) + "\u{1F600}"}]
    }

    function test_F_wrongLength(row) {
        open()
        connectTo()
        fill(row.code)
        const code = item("setupCode")
        for (const echo of [TextInput.Password, TextInput.Normal]) {
            if (echo === TextInput.Normal)
                press("codeToggle")
            click("setUp")
            compare(orbit.posts("owner-setup"), 0)
            compare(shown("setupCodeError").text, "The setup code must have 26 characters.")
            verify(code.text === row.code && item("setupUsername").text === "u".repeat(8)
                   && item("setupPassword").text === "p".repeat(8), "entries kept")
            compare(code.echoMode, echo)
        }
        verify(orbit.languageModel().setLanguage("de"))
        compare(item("setupCodeError").text, "Der Einrichtungscode muss 26 Zeichen lang sein.")
        code.text = "0".repeat(25)
        code.forceActiveFocus()
        code.cursorPosition = 25
        keyClick(Qt.Key_0)
        verify(hidden("setupCodeError"), "no stale error while correcting")
        click("setUp")
        compare(orbit.posts("owner-setup"), 1)
        verify(hidden("setupCodeError"))
    }

    // G. The server's one refusal stays as it is; an interior space is the server's to judge.
    function test_G_refused() {
        open()
        connectTo()
        const value = "0".repeat(13) + " " + "0".repeat(12)
        fill(value)
        compare(names(["setupCode", "setUp"]), ["Setup code", "Create owner"])
        press("codeToggle")
        compare(names(["setupCode", "codeToggle"]), ["Setup code", "Hide code"])
        orbit.script("owner-setup", 503)
        click("setUp")
        compare(orbit.posts("owner-setup"), 1)
        verify(orbit.setupSent(value, "u".repeat(8), "p".repeat(8)), "the exact request")
        compare(shown("setupMessage").text, "Setup not possible: check the code, or issue a new one on the server console.")
        verify(hidden("setupCodeError"))
        compare(item("setupCode").echoMode, TextInput.Password)
        verify(shown("signIn").enabled && shown("setUp").enabled)
    }

    function createOwner() {
        open()
        connectTo()
        orbit.setClipboard("untouched")
        fill("0".repeat(26))
        click("setUp")
        compare(codes().length, 8)
    }

    // H. Codes are marked and copied by hand or all at once, never by themselves.
    function test_H_copyCodes() {
        createOwner()
        const expected = Array.from({length: 8}, (_, digit) => String(digit).repeat(26))
        compare(codes().map(code => code.text), expected)
        compare(orbit.copiedLine(), "untouched")
        for (const code of codes()) {
            verify(code instanceof TextEdit && code.readOnly && code.selectByMouse, "selectable text")
            const name = orbit.nameOf(code)
            verify(name.length > 0 && !name.includes(code.text), "a name without the code")
        }
        verify(hidden("signIn", "setUp"), "codes first")
        const third = codes()[2]
        mouseDrag(third, 2, third.height / 2, 60, 0)
        const part = third.selectedText
        verify(part.length > 0 && part.length < 26, "part of a code marked")
        compare(orbit.copiedLine(), "untouched")
        keyClick(Qt.Key_C, Qt.ControlModifier)
        compare(orbit.copiedLine(), part)
        const labels = () => ["copyCodes", "copyCodesNote"].map(name => shown(name).text)
        compare(labels(), ["Copy all eight codes", "Copied codes may remain in clipboard history."])
        click("copyCodes")
        compare(orbit.copiedLine(), expected.join("\n"))
        verify(orbit.languageModel().setLanguage("de"))
        compare(labels(), ["Alle acht Codes kopieren", "Kopierte Codes können im Verlauf der Zwischenablage bleiben."])
    }

    // I. Once confirmed or lost the codes are gone, and the clipboard is the user's.
    function test_I_codesGone_data() {
        return [{tag: "saved", lost: false, copied: false}, {tag: "saved-copied", lost: false, copied: true},
                {tag: "lost", lost: true, copied: false}, {tag: "lost-copied", lost: true, copied: true}]
    }

    function test_I_codesGone(row) {
        createOwner()
        if (row.copied) {
            click("copyCodes")
            verify(orbit.copiedLine() !== "untouched")
            orbit.setClipboard("untouched")
        }
        if (!row.lost)
            click("codesSaved")
        orbit.loseServer()
        for (const connected of [false, true]) {
            if (connected) {
                orbit.serve(both)
                orbit.nextAttempt()
                shown("signIn")
            }
            settle()
            compare(codes().length, 0)
            verify(hidden("copyCodes", "copyCodesNote", "codesSaved") && !item("copyCodes").enabled)
            compare(orbit.copiedLine(), "untouched")
        }
        compare(orbit.posts("owner-setup"), 1)
    }

    // J. "Owner created" leads to the first sign-in and is over with it.
    function test_J_afterSetup() {
        createOwner()
        click("codesSaved")
        orbit.loseServer()
        orbit.serve(everything)
        orbit.nextAttempt()
        choose("en", true)
        compare(shown("setupMessage").text, created)
        orbit.script("login", 403)
        signIn()
        compare(shown("message").text, "Sign-in refused. Check the username and password.")
        compare(shown("setupMessage").text, created)
        orbit.script("login", 200)
        signIn()
        for (const [page, part] of [["Timer", "timerPanel"], ["Milestones", "milestonePanel"], ["Connections", "providerPanel"], ["Server", "guidedSetup"]]) {
            go(page)
            shown(part)
            verify(!texts().includes(created), "over with the first sign-in")
        }
        verify(texts().includes("Signed in") && hidden("signIn", "setUp"))
        orbit.expireSession()
        settle()
        verify(shown("signIn").enabled && hidden("timerPanel"))
        verify(!texts().includes(created), "stays dismissed")
        compare(String(win.color), dark.page)
    }
}
