// SPDX-License-Identifier: GPL-3.0-or-later
// #1663: the menu at the side and its pages in the shipped window. Rows P01-P14 are the examples
// table of the pull request; P11 is in tst_overlay_links.qml. Every answer is scripted.
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    name: "Pages"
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

    function cleanup() {
        win = null
        orbit.close()
    }

    function feed() {
        if (now.setup !== undefined && orbit.setupPending())
            orbit.setupReply(now.setup)
        if (now.progress && orbit.pending())
            orbit.answer(now.progress)
        if (now.services && orbit.providersPending())
            orbit.serviceReply(...now.services)
        if (now.links && orbit.linksPending())
            orbit.linksRead(now.links)
    }
    // Answers the reads that are due and lets the layout finish.
    function settle() {
        wait(0)
        feed()
        verify(waitForPolish(win))
    }

    function choose(language, darkTheme = false) {
        verify(orbit.languageModel().setLanguage(language))
        orbit.appearanceModel().appearance = darkTheme ? AppearanceModel.Dark : AppearanceModel.Light
        settle()
    }

    function enter(options = {}) {
        const o = Object.assign({capabilities: everything, timer: "paused", language: "en", darkTheme: false}, options)
        now = {}
        win = orbit.launch(o.capabilities)
        verify(!!win && win.visible)
        win.width = 940
        win.height = 600
        orbit.timer(o.timer)
        choose(o.language, o.darkTheme)
        win.requestActivate()
        tryVerify(() => win.active)
        verify(pages.every(page => hidden("menu" + page)), "no menu before sign-in")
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
    function top(target) { return target.mapToItem(win.contentItem, 0, 0).y }
    // Every Tab stop once, from the first entry of the menu on.
    function stops() {
        const found = []
        shown("menuTimer").forceActiveFocus(Qt.TabFocusReason)
        while (found.length < 60 && win.activeFocusItem !== found[0]) {
            found.push(win.activeFocusItem)
            settle()
            verify(orbit.inView(win.activeFocusItem), "out of view: " + win.activeFocusItem.objectName)
            keyClick(Qt.Key_Tab)
        }
        return found.map(stop => stop.objectName || stop.text)
    }

    function test_P01_size() {
        win = orbit.launch(everything)
        compare([win.minimumWidth, win.minimumHeight], [940, 600])
        compare([win.width, win.height], [1080, 700])
    }

    // P02. The five pages in their order, only while somebody is signed in, and Timer first.
    function test_P02_menu_data() { return [{tag: "en"}, {tag: "de"}] }
    function test_P02_menu(row) {
        enter({language: row.tag})
        const entries = pages.map(page => shown("menu" + page))
        compare(entries.map(entry => entry.text), Object.values(titles[row.tag]))
        verify(entries.every((entry, i) => !i || top(entry) >= top(entries[i - 1]) + 34), "one below the other")
        compare(shown("pageTitle").text, "Timer")
        go("Connections")
        orbit.expireSession()
        settle()
        verify(pages.every(page => hidden("menu" + page)) && hidden("pageTitle", "menuTime"))
        signIn()
        compare(shown("pageTitle").text, "Timer")
        shown("timerPanel")
    }

    // P03. What the server does not offer has no entry; the first one left is the start.
    function test_P03_offers_data() {
        return [{tag: "Links", without: "api.overlay-links.v1", start: "Timer"},
                {tag: "Timer", without: "api.timer-lifecycle.v1", start: "Milestones"},
                {tag: "Milestones", without: "api.milestone-progress.v1", start: "Timer"},
                {tag: "Connections stays", without: "api.provider-status.v1", start: "Timer"}]
    }
    function test_P03_offers(row) {
        enter({capabilities: everything.filter(id => id !== row.without)})
        const offered = pages.filter(page => !hidden("menu" + page))
        compare(offered, pages.filter(page => page !== row.tag))
        compare(shown("pageTitle").text, row.start)
        for (const page of offered) {
            go(page)
            verify(texts(view().contentItem).length > 1, "empty: " + page)
            compare(hidden("menuTimeState"), page === "Timer" || row.tag === "Timer")
        }
    }

    // P04. Every part of the program is on exactly one page.
    function test_P04_parts() {
        enter({timer: "ready", setup: 0})
        const parts = {Timer: ["timerPanel", "timerStart", "openSetup"], Milestones: ["milestonePanel"],
                       Connections: ["connectionSummary", "providerPanel"], Links: ["overlayPanel", "timer-make"],
                       Server: ["message", "guidedSetup", "trialBits"]}
        const all = Object.values(parts).reduce((sum, some) => sum.concat(some))
        for (const page of pages) {
            go(page)
            compare(all.filter(name => !hidden(name)), parts[page], page)
            compare(texts(view().contentItem).includes(origin), page === "Server", page + ": address")
            compare(texts().includes("Before you begin"), page === "Connections", page + ": console steps")
            shown("appearanceSystem")
            shown("languageChoice")
        }
    }

    // P05. By mouse and by keyboard; a page starts at its top and hides no Tab stop.
    function test_P05_use_data() { return [{tag: "mouse"}, {tag: "keys"}] }
    function test_P05_use(row) {
        enter()
        go("Timer")
        for (const page of ["Milestones", "Connections", "Links", "Server", "Timer"]) {
            const entry = shown("menu" + page)
            if (row.tag === "mouse") {
                mouseClick(entry)
            } else {
                for (let i = 0; i < 12 && win.activeFocusItem !== entry; ++i)
                    keyClick(Qt.Key_Tab)
                keyClick(Qt.Key_Space)
            }
            settle()
            compare([shown("pageTitle").text, view().contentY], [titles.en[page], 0])
            verify(entry.activeFocus, "focus on the entry")
            if (page === "Connections")
                view().contentY = 300
        }
        const always = pages.map(page => "menu" + page).concat("appearanceSystem", "appearanceLight", "appearanceDark", "languageChoice")
        compare(stops(), always.concat("timerResume"))
        go("Milestones")
        compare(stops(), always)
        go("Server")
        compare(stops(), always.concat(origin, "setupToggle"))
    }

    // P06. For screen readers: a page tab named after its page, one of them chosen.
    function test_P06_names_data() { return [{tag: "en"}, {tag: "de"}] }
    function test_P06_names(row) {
        enter({language: row.tag})
        for (const page of pages) {
            go(page)
            compare(pages.map(other => orbit.tabOf(item("menu" + other))), pages.map(other => other === page ? "chosen" : "open"))
            const entry = item("menu" + page), focused = orbit.framePixels(entry, "#0b6685")
            compare(orbit.nameOf(entry), titles[row.tag][page])
            entry.focus = false
            settle()
            verify(focused > orbit.framePixels(entry, "#0b6685"), "focus mark: " + page)
        }
    }

    // P07. The menu says what the dial says. Without a fact it shows no time at all.
    function test_P07_time_data() {
        const unknown = ["Time unknown", "Zeit unbekannt"]
        return [
            {tag: "running", time: ["1:00:00", "0:59:59", "0:59:58"], words: ["Running", "Läuft"]},
            {tag: "paused", time: ["0:59:58"], words: ["Paused", "Pausiert"]},
            {tag: "grace", time: ["0:02:00", "0:01:59", "0:01:58"], words: ["In grace period", "In der Nachfrist"]},
            {tag: "awaiting", time: ["0:00:00"], words: ["Awaiting finish confirmation", "Warten auf Bestätigung des Endes"]},
            {tag: "finished", time: ["0:00:00"], words: ["Finished", "Beendet"]},
            {tag: "ready", words: ["Ready", "Bereit"]},
            {tag: "hold", words: unknown}, {tag: "403", words: unknown}, {tag: "503", words: unknown}, {tag: "400", words: unknown},
            {tag: "too old", from: "paused", to: "hold", words: unknown}]
    }
    function test_P07_time(row) {
        enter({timer: row.from ?? row.tag})
        verify(hidden("menuTime", "menuTimeState"), "the dial has it on Timer")
        go("Milestones")
        if (row.to) {
            compare(shown("menuTime").text, "0:59:58")
            orbit.timer(row.to)
            tryVerify(() => { settle(); return hidden("menuTime") }, 6000)
        }
        compare(hidden("menuTime"), !row.time)
        verify(!row.time || row.time.includes(item("menuTime").text), item("menuTime").text)
        compare(shown("menuTimeState").text, row.words[0])
        choose("de")
        compare(shown("menuTimeState").text, row.words[1])
        compare(orbit.look(item("menuTimeState")), "")
    }

    // P08. After a loss the known time stays for three seconds and then no page has it.
    function test_P08_loss() {
        enter({timer: "running"})
        go("Milestones")
        const time = shown("menuTime"), first = time.text
        tryVerify(() => time.text !== first && /^0:59:5\d$/.test(time.text), 3000, "goes down")
        orbit.loseServer()
        settle()
        verify(time.visible, "recent time stays")
        tryCompare(shown("menuTimeState"), "text", "Time unknown", 5000)
        for (const page of pages) {
            go(page)
            verify(!texts().some(text => /\d:\d\d/.test(text)), "no old time on " + page)
        }
        orbit.timer("paused")
        orbit.serve(everything)
        orbit.nextAttempt()
        settle()
        compare([shown("menuTime").text, item("menuTimeState").text], ["0:59:58", "Paused"])
    }

    // P09. Until the first Start, Timer has one line that leads to the setup.
    function test_P09_setup_data() {
        return [{tag: "open", setup: 0, line: true}, {tag: "blocked", setup: 2, line: true}, {tag: "folded", setup: 0, line: true},
                {tag: "started", setup: 1}, {tag: "no status", setup: 503}]
    }
    function test_P09_setup(row) {
        enter({timer: "ready", setup: row.setup})
        if (row.tag === "folded") {
            go("Server")
            press("setupToggle")
            go("Timer")
        }
        compare(!hidden("openSetup"), !!row.line)
        compare(texts().includes("The guided setup is still open."), !!row.line)
        if (!row.line)
            return
        compare(orbit.nameOf(item("openSetup")), "Open setup")
        verify(orbit.languageModel().setLanguage("de"))
        verify(texts().includes("Die geführte Einrichtung ist noch offen.") && item("openSetup").text === "Einrichtung öffnen")
        press("openSetup")
        compare(shown("pageTitle").text, "Server")
        verify(shown("guidedSetup") && item("menuServer").activeFocus)
    }

    // P10. Leaving the page covers a new link and closes an open question; nothing is sent.
    function test_P10_link() {
        enter()
        go("Links")
        press("timer-make")
        verify(orbit.linkIssued(1))
        now.links = "active 1"
        settle()
        const field = shown("timer-link"), link = orbit.madeLink()
        press("timer-show")
        verify(field.text === link, "shown")
        go("Timer")
        go("Links")
        verify(/^•{8,}$/.test(shown("timer-link").text) && item("timer-show").text === "Show", "covered")
        press("timer-replace")
        shown("timer-question")
        go("Timer")
        go("Links")
        verify(hidden("timer-question", "timer-confirm"))
        press("timer-copy")
        verify(orbit.copiedLine() === link, "still there")
        press("timer-close")
        verify(hidden("timer-link"))
        compare(orbit.linkCommands(), ["issue 0"])
    }

    // P12. Every page at the smallest size: all of it legible, reached and in view.
    function test_P12_usable_data() {
        return [{tag: "en-light"}, {tag: "en-dark", darkTheme: true}, {tag: "de-light"}, {tag: "de-dark", darkTheme: true}]
    }
    function test_P12_usable(row) {
        enter({language: row.tag.slice(0, 2), darkTheme: !!row.darkTheme, timer: "running", setup: 0})
        const flick = view()
        for (const page of pages) {
            go(page)
            verify(flick.contentWidth <= flick.width + 0.5, page + ": nothing sideways")
            const drawn = new Set()
            for (let y = 0, end = false; !end; y += flick.height - 40) {
                end = y >= flick.contentHeight - flick.height
                flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
                settle()
                const seen = orbit.survey(win.contentItem)
                compare(seen.problems, "", page + " at " + y)
                seen.drawn.forEach(text => drawn.add(text))
            }
            compare(texts().filter(text => !drawn.has(text) && !/^\d+:\d\d:\d\d$/.test(text)), [], page + ": every text was drawn")
            verify(stops().length >= 9)
            for (const [width, height] of [[1080, 700], [940, 600]]) {
                win.width = width
                win.height = height
                go(page)
                verify(orbit.capture(["page", page.toLowerCase(), width + "x" + height, row.tag].join("-")), "picture")
            }
        }
    }

    // P13. Without the server the page stays and says so once, with Retry beside it.
    function test_P13_lost_data() { return pages.map(page => ({tag: page})) }
    function test_P13_lost(row) {
        enter()
        go(row.tag)
        orbit.loseServer()
        settle()
        compare(shown("pageTitle").text, titles.en[row.tag])
        const state = labels(view().contentItem).filter(label => label.text === "Disconnected"), retry = shown("retry")
        compare([state.length, view().contentY], [1, 0])
        verify(orbit.inView(state[0]) && orbit.inView(retry) && retry.text === "Retry")
        compare(top(retry) < top(state[0]) + state[0].height, row.tag !== "Server", "beside it")
        compare(!hidden("address"), row.tag === "Server", "the whole card")
        verify(orbit.capture("lost-" + row.tag.toLowerCase()), "picture")
        orbit.serve(everything)
        press("retry")
        verify(hidden("retry") && !texts(view().contentItem).includes("Disconnected"))
        compare(shown("pageTitle").text, titles.en[row.tag])
    }

    // P14. The red mark, only while a present fact asks for the owner.
    function test_P14_mark_data() {
        return [{tag: "setup", services: ["connected", "setup_required"], mark: true},
                {tag: "disconnected", services: ["disconnected", "connected"], mark: true},
                {tag: "connected", services: ["connected", "connected"]}, {tag: "connecting", services: ["connecting", "connected"]},
                {tag: "unavailable", services: ["503"]}]
    }
    function test_P14_mark(row) {
        enter({services: row.services})
        const entry = shown("menuConnections")
        compare(!hidden("menuAttention"), !!row.mark)
        compare(orbit.describe(entry), row.mark ? "Needs attention" : "")
        choose("de")
        compare(orbit.describe(entry), row.mark ? "Braucht Aufmerksamkeit" : "")
    }
}
