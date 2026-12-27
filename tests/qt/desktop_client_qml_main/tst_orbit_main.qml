// SPDX-License-Identifier: GPL-3.0-or-later
// #1602, #1656, #1663: the look of the signed-in pages. Rows A-M are the examples table of the
// pull request. The window is the shipped one; every server answer is scripted and synthetic.
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    id: suite
    name: "OrbitMain"
    when: windowShown

    property var win
    // What the server says now; null leaves the read open.
    property var now: ({setup: null, progress: null, services: null})
    property int turn: 0

    readonly property string origin: "http://127.0.0.1"
    readonly property var everything: ["api.login.v1", "api.timer-lifecycle.v1", "api.milestone-progress.v1",
        "api.provider-status.v1", "api.setup-status.v1", "api.setup-trial.v1"]
    readonly property var known: ["connected", "setup_required"]
    readonly property var dark: ({page: "#1c1b1e", panel: "#232226", input: "#19181b", dial: "#232226", track: "#55545b",
                                  accent: "#52bfe0", good: "#74d1a0", alert: "#ff9f9f", warn: "#e8ba6c",
                                  cyan: "#22aad0", cyanDim: "#123d47", purpleDim: "#3f2142"})
    readonly property var light: ({page: "#e9e9eb", panel: "#f7f7f8", input: "#ffffff", dial: "#f7f7f8", track: "#b4b6bc",
                                   accent: "#0b6685", ink: "#1c1b1f", soft: "#50505a", good: "#176543", alert: "#ab2329", warn: "#7a4d00",
                                   cyan: "#0c86aa", cyanDim: "#cfeaf2", purpleDim: "#ecd6ee"})
    readonly property var pages: ["Timer", "Milestones", "Connections", "Server"]
    readonly property var actions: ["timerStart", "timerPause", "timerResume", "timerRetry"]
    // The room for text inside the ring as a share of the dial's half width.
    readonly property real face: 0.78
    readonly property string deadline: "The hard end has been reached. Before the first Start you can change it in the server file."
    readonly property string permission: "The server does not allow this account to start the timer. This app cannot change that."
    readonly property string firstCommand: "sudo cat /etc/subathon/server/server.json"

    SignalSpy { id: paints; signalName: "painted" }

    function cleanup() {
        win = null
        paints.target = null
        orbit.close()
    }

    function without(...ids) { return everything.filter(id => !ids.includes(id)) }

    // A signed-in window whose first reads are answered, never smaller than a user can make it.
    function enter(options = {}) {
        const o = Object.assign({capabilities: everything, width: 940, height: 600, language: "en", darkTheme: false,
                                 page: "Timer", timer: "paused", setup: 1, progress: 2, services: known, twitch: null, address: origin}, options)
        now = {setup: null, progress: null, services: null}
        win = orbit.launch(o.capabilities)
        verify(!!win && win.visible && o.width >= 940 && o.height >= 600)
        win.width = o.width
        win.height = o.height
        orbit.timer(o.timer)
        choose(o.language, o.darkTheme)
        win.requestActivate()
        tryVerify(() => win.active)
        item("address").text = o.address
        press("connectButton")
        item("username").text = "u".repeat(8)
        item("password").text = "p".repeat(8)
        press("signIn")
        now = {setup: o.setup, progress: o.progress, services: o.services, twitch: o.twitch}
        settle()
        if (o.page !== "Timer")
            go(o.page)
    }

    function go(page) { press("menu" + page) }

    // The texts of all pages together; afterwards the same page is open.
    function everywhere() {
        const offered = pages.filter(page => !hidden("menu" + page))
        const open = offered.find(page => orbit.tabOf(item("menu" + page)) === "chosen")
        const found = offered.reduce((sum, page) => { go(page); return sum.concat(texts(view().contentItem)) }, [])
        go(open)
        return found
    }

    function feed() {
        if (now.setup !== null && orbit.setupPending())
            orbit.setupReply(now.setup)
        if (now.progress !== null && orbit.pending())
            orbit.answer(now.progress)
        if (now.services !== null && orbit.providersPending())
            orbit.serviceReply(...now.services)
        if (now.twitch && orbit.twitchPending())
            orbit.twitchRead(now.twitch)
    }

    // Runs due polls, answers them and lets the layout finish.
    function settle() {
        wait(0)
        feed()
        verify(waitForPolish(win))
    }

    function take(answered) {
        verify(answered)
        settle()
    }

    // Waits for the next read of each part and gives it the new answer.
    function tell(changes) {
        const asked = {setup: () => orbit.setupPending(), progress: () => orbit.pending(), services: () => orbit.providersPending(), twitch: orbit.twitchPending}
        for (const part in changes)
            tryVerify(asked[part])
        now = Object.assign({}, now, changes)
        settle()
    }

    function choose(language, darkTheme) {
        verify(orbit.languageModel().setLanguage(language))
        orbit.appearanceModel().appearance = darkTheme ? AppearanceModel.Dark : AppearanceModel.Light
        settle()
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

    function press(name, key = Qt.Key_Space) {
        verify(shown(name).enabled, "disabled: " + name)
        item(name).forceActiveFocus(Qt.TabFocusReason)
        keyClick(key)
        settle()
    }

    function click(name) {
        verify(shown(name).enabled, "disabled: " + name)
        scrollTo(item(name), 200)
        mouseClick(item(name))
        settle()
    }

    // Visible texts in order: labels, button captions and commands.
    function labels(root) {
        if (!root || !root.visible)
            return []
        return Array.from(root.children).reduce((found, child) => found.concat(labels(child)),
            (root instanceof Text || root instanceof TextEdit) && root.text ? [root] : [])
    }
    function texts(root = win.contentItem) { return labels(root).map(label => label.text) }
    function commands() { return labels(item("consoleGuide")).filter(label => label instanceof TextEdit) }
    // The guide's Loader stays "visible" when empty, so its 19 commands tell whether it shows.
    function guided() { return commands().length === 19 }
    function names(controls) { return controls.map(name => orbit.nameOf(shown(name))) }
    function sent() { return Array.from(orbit.commands()) }
    function usable() { return actions.filter(name => item(name).visible && item(name).enabled) }

    // How often each of these texts shows on all pages together.
    function once(...expected) {
        const all = everywhere()
        for (const text of expected)
            compare(all.filter(other => other === text).length, 1, text)
    }

    function view() {
        let up = item("guidedSetup")
        while (up && up.contentY === undefined)
            up = up.parent
        verify(!!up, "scroll view")
        return up
    }

    function scrollTo(target, margin = 20) {
        const flick = view(), top = target.mapToItem(flick.contentItem, 0, 0).y - margin
        flick.contentY = Math.max(0, Math.min(top, flick.contentHeight - flick.height))
        settle()
    }

    function at(target) {
        const corner = target.mapToItem(win.contentItem, 0, 0)
        return {x: corner.x, y: corner.y, right: corner.x + target.width, bottom: corner.y + target.height}
    }

    // Scrolls to a text and tells why it cannot be read there; empty when it can. A poll may
    // replace rows, so the text is looked up again after scrolling.
    function look(text, root = win.contentItem) {
        const find = () => {
            const found = labels(root).find(label => label.text === text)
            verify(!!found, "text not shown: " + text)
            return found
        }
        settle()
        scrollTo(find(), 100)
        return orbit.look(find())
    }

    function legible(root, ...expected) {
        for (const text of expected)
            compare(look(text, root), "", text)
    }

    // The rounded section that holds an item.
    function card(target) {
        while (target && !(target.radius > 0))
            target = target.parent
        verify(!!target, "a rounded section")
        return target
    }

    function pill(name) {
        const button = shown(name)
        verify(button.height >= 38 && button.background.radius === 6, "button: " + name)
        verify(button.text.length > 0 && orbit.nameOf(button) === button.text, "name: " + name)
    }

    function faceColor(dial) { return String(orbit.pixel(dial, dial.width / 2, dial.height * (1 - 0.7) / 2)) }

    // A pixel on the ring's line, clockwise from the right; the line runs from 135 to 405 degrees.
    function ringPixel(dial, degrees) {
        const middle = dial.width / 2, turn = degrees * Math.PI / 180
        return orbit.pixel(dial, middle + (middle - 9) * Math.cos(turn), middle + (middle - 9) * Math.sin(turn))
    }
    function near(seen, tone) {
        const want = Qt.color(tone)
        return ["r", "g", "b"].every(part => Math.abs(seen[part] - want[part]) <= 8 / 255)
    }
    // The ring is drawn, in the colours of this look.
    function ringed(dial, colors) { tryVerify(() => near(ringPixel(dial, 140), colors.cyan), 5000, "ring in " + colors.cyan) }

    // The drawn text, corners included, stays inside the ring.
    function onFace(dial, label) {
        const box = at(label), ring = at(dial), middle = (box.x + box.right) / 2
        fuzzyCompare(middle, (ring.x + ring.right) / 2, 1.5, "centred: " + label.text)
        const across = label.contentWidth / 2, center = (ring.y + ring.bottom) / 2
        const down = Math.max(Math.abs(box.y - center), Math.abs(box.bottom - center))
        verify(Math.hypot(across, down) <= face * dial.width / 2, "inside the ring: " + label.text)
    }

    // The focus mark, compared at one place: with and without the focus, nothing scrolled.
    function marked(target) {
        const accent = win.dark ? dark.accent : light.accent, flick = view()
        const on = orbit.framePixels(target, accent), place = flick.contentY
        target.focus = false
        settle()
        verify(!target.activeFocus)
        const off = orbit.framePixels(target, accent)
        compare(flick.contentY, place, "compared at one place")
        target.forceActiveFocus(Qt.TabFocusReason)
        settle()
        return on > off
    }

    // One checked picture, alternating languages and themes unless told otherwise.
    function frame(name, subject, language = turn % 2 ? "de" : "en", darkTheme = turn % 4 > 1) {
        ++turn
        const before = [orbit.languageModel().language, win.dark]
        choose(language, darkTheme)
        if (subject)
            scrollTo(subject)
        compare(orbit.survey(win.contentItem).problems, "", name)
        verify(orbit.captureMain([name, win.width + "x" + win.height, language, darkTheme ? "dark" : "light"].join("-")),
               "picture " + name)
        choose(...before)
    }

    function enterBits(value) {
        const bits = shown("trialBits")
        bits.forceActiveFocus(Qt.TabFocusReason)
        bits.selectAll()
        for (const digit of value)
            keyClick(digit)
        settle()
        compare(bits.text, value)
        return bits
    }

    // Every page is centred beside the menu and at most 941 wide, nothing on top of another.
    function verifyLayout() {
        layPage("Timer", "timerPage")
        const panel = at(item("timerPanel")), own = at(card(item("timerPanel"))), beside = item("timerBeside")
        fuzzyCompare(panel.x + panel.right, own.x + own.right, 1, win.width + ": the dial in the middle of its card")
        for (const part of [beside].concat(labels(beside)))
            verify(at(part).x >= own.right, win.width + ": beside the dial's card")
        layPage("Milestones", "milestonePage")
        twoCards()
        const inner = at(shown("milestonePanel"))
        verify(inner.x >= 224 && inner.right <= win.width + 1, win.width + ": milestonePanel")
        layPage("Connections", "connectionSummary", "providerPanel")
        layPage("Server", "message", "guidedSetup")
        const address = labels(win.contentItem).find(label => label.text === origin)
        verify(at(address).bottom <= at(item("message")).y, "address above the session")
        compare([card(address).x, card(address).width], [card(item("message")).x, card(item("message")).width])
    }
    function layPage(page, ...names) {
        go(page)
        const parts = names.map(shown)
        for (const box of parts.map(part => at(part.objectName.endsWith("Page") || page === "Timer" ? part : card(part)))) {
            verify(box.right - box.x <= 942, win.width + ": at most 941")
            fuzzyCompare(box.x + box.right, 224 + win.width, 3, win.width + ": centred")
        }
        parts.forEach((part, i) => {
            const a = at(part)
            verify(a.x >= 224 && a.right <= win.width + 1, win.width + ": " + part.objectName)
            for (const other of parts.slice(i + 1).map(at))
                verify(a.right <= other.x + 1 || other.right <= a.x + 1 || a.bottom <= other.y + 1 || other.bottom <= a.y + 1,
                       win.width + ": overlap with " + part.objectName)
        })
    }

    // A. Distinct sections at every size, legible from the first line to the last.
    function test_A_screen_data() {
        const rows = []
        for (const [width, height] of [[940, 600], [1100, 650]])
            for (let i = 0; i < 4; ++i)
                rows.push({tag: [width, i % 2 ? "de" : "en", i > 1 ? "dark" : "light"].join("-"), width, height,
                           language: i % 2 ? "de" : "en", darkTheme: i > 1, pictured: width === 940 || i % 3 === 0})
        return rows
    }

    // Scrolls through the open page: all of it is legible and drawn.
    function readAll(page) {
        const flick = view(), drawn = new Set()
        go(page)
        for (let y = 0, end = false; !end; y += flick.height - 40) {
            end = y >= flick.contentHeight - flick.height
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            const seen = orbit.survey(win.contentItem)
            compare(seen.problems, "", page + " at " + y)
            seen.drawn.forEach(text => drawn.add(text))
        }
        compare(texts().filter(text => !drawn.has(text)), [], page + ": every text was drawn")
    }

    function test_A_screen(row) {
        enter({width: row.width, height: row.height, language: row.language, darkTheme: row.darkTheme, page: "Server",
               timer: "ready", setup: 0})
        const colors = row.darkTheme ? dark : light
        press("runTrial")
        take(orbit.trial("result"))
        pages.forEach(readAll)
        const sections = ["milestonePanel", "providerPanel", "guidedSetup"].map(name => card(item(name)))
        compare(new Set(sections).size, 3, "distinct sections")
        const dial = item("timerDial")
        verifyLayout()
        for (const section of sections) {
            go(pages[sections.indexOf(section) + 1])
            verify(section.visible && section.radius === 8)
            scrollTo(section)
            compare(String(orbit.pixel(section, section.width / 2, 8)), colors.panel)
        }
        scrollTo(item("trialBits"), 100)
        compare([win.color, orbit.surface(item("trialBits"))].map(String), [colors.page, colors.input])
        const run = item("runTrial")
        for (const [x, fill] of [[4, colors.cyanDim], [run.width - 5, colors.purpleDim]]) {
            const seen = orbit.pixel(run, x, run.height / 2)
            verify(near(seen, fill), "gradient at " + x + ": " + seen)
        }
        verify(shown("message") && hidden("twitch"), "on Server")
        go("Timer")
        verify(dial.visible)
        tryVerify(() => faceColor(dial) === colors.dial)
        ringed(dial, colors)
        verify(hidden("twitch") && !everywhere().some(text => /Sign in with Twitch|Mit Twitch anmelden/.test(text)), "no Twitch sign-in")
        if (!row.pictured)
            return
        frame("screen-top", null, row.language, row.darkTheme)
        for (const [name, part, page] of [["clock", "timerDial", "Timer"], ["setup", "guidedSetup", "Server"], ["trial", "trialBits", "Server"],
                ["milestone", "milestonePanel", "Milestones"], ["services", "providerPanel", "Connections"], ["console", "consoleGuide", "Connections"]]) {
            go(page)
            frame("screen-" + name, shown(part), row.language, row.darkTheme)
        }
    }

    // A. System is followed live, by the ring too, and the controls keep their names.
    function test_A_live() {
        enter()
        const dial = shown("timerDial"), controls = ["timerStart", "timerPause", "timerResume"]
        press("appearanceSystem")
        scrollTo(dial)
        for (const systemDark of [true, false]) {
            orbit.appearanceModel().setSystemDark(systemDark)
            settle()
            compare(String(win.color), systemDark ? dark.page : light.page)
            tryVerify(() => faceColor(dial) === (systemDark ? dark : light).dial)
            ringed(dial, systemDark ? dark : light)
        }
        compare(names(controls), ["Start", "Pause", "Resume"])
        go("Server")
        compare(names(["setupToggle"]), ["Show setup"])
        verify(orbit.languageModel().setLanguage("de"))
        compare(names(["setupToggle"]), ["Einrichtung anzeigen"])
        go("Timer")
        compare(names(controls), ["Starten", "Pausieren", "Fortsetzen"])
    }

    // B. The ring says what the server's timer says, and nothing before that.
    function test_B_timer_data() {
        const main = "Time left", grace = "Grace period"
        return [
            {tag: "first-read", timer: "hold", status: "", phase: "", time: [], reasons: [], enabled: []},
            {tag: "ready", timer: "ready", status: "Ready", phase: "", time: [], reasons: [], enabled: ["timerStart"]},
            {tag: "running", timer: "running", status: "Running", phase: main, time: ["1:00:00", "0:59:59", "0:59:58"],
             reasons: [], enabled: ["timerPause"], color: "good"},
            {tag: "paused", timer: "paused", status: "Paused", phase: main, time: ["0:59:58"], reasons: ["Manual pause"],
             enabled: ["timerResume"], color: "warn"},
            {tag: "grace", timer: "grace", status: "In grace period", phase: "", time: ["0:02:00", "0:01:59", "0:01:58"],
             reasons: [], enabled: ["timerPause"]},
            {tag: "awaiting", timer: "awaiting", status: "Awaiting finish confirmation", phase: main, time: ["0:00:00"],
             reasons: ["Manual pause", "Stream offline"], enabled: ["timerResume"]},
            {tag: "finished", timer: "finished", status: "Finished", phase: grace, time: ["0:00:00"], reasons: [], enabled: []},
            {tag: "denied", timer: "403", notice: "You do not have permission to view the timer."},
            {tag: "unavailable", timer: "503", notice: "Timer unavailable."},
            {tag: "invalid", timer: "400", notice: "Could not read the timer response."}
        ].map(row => Object.assign({status: "", phase: "", time: [], reasons: [], enabled: [], notice: "", color: ""}, row))
    }

    function test_B_timer(row) {
        enter({timer: row.timer})
        const panel = item("timerPanel"), status = item("timerStatus"), time = item("timerCountdown")
        const words = texts(panel)
        compare(status.text, row.status)
        compare(time.visible, row.time.length > 0)
        verify(!time.visible || row.time.includes(time.text), time.text)
        for (const phase of ["Time left", "Grace period"])
            compare(words.includes(phase), phase === row.phase, phase)
        compare(words.filter(text => ["Manual pause", "Stream offline", "Scheduled pause"].includes(text)), row.reasons)
        compare(usable(), row.enabled)
        compare(texts(item("timerBeside")), ["Next milestone", "50%", "1500 of 2000 points, 500 to go",
                                             "Connections", "Twitch", "Connected", "StreamElements", "Setup required"])
        const dial = shown("timerDial")
        verify(dial.Accessible.ignored && !dial.enabled, "decoration")
        scrollTo(dial)
        for (const text of [row.status, row.phase, time.visible ? time.text : ""].filter(text => text)) {
            const label = labels(panel).find(label => label.text === text)
            onFace(dial, label)
            compare(orbit.look(label), "", text)
        }
        if (row.color)
            compare(String(status.color), light[row.color])
        for (const text of row.reasons.concat(row.notice).filter(text => text)) {
            legible(panel, text)
            const label = labels(panel).find(label => label.text === text)
            verify(text === row.notice || at(label).y >= at(dial).bottom, "below the ring: " + text)
            verify([light.panel, light.input].concat(text === row.notice ? light.page : []).includes(String(orbit.surface(label))),
                   "on its surface: " + text)
        }
        frame("timer-" + row.tag, dial)
    }

    // B. A running clock changes digits only: the cyan to purple ring is never drawn again.
    function test_B_still() {
        enter({timer: "running"})
        const dial = shown("timerDial"), time = shown("timerCountdown")
        scrollTo(dial)
        tryVerify(() => faceColor(dial) === light.dial)
        const ring = degrees => ringPixel(dial, degrees)
        const within = (hue, low, high) => hue >= low && hue <= high
        tryVerify(() => within(ring(140).hslHue, 0.50, 0.57), 5000, "cyan near the start")
        verify(within(ring(400).hslHue, 0.79, 0.85), "purple near the end: " + ring(400).hslHue)
        compare(String(ring(90)), light.panel, "open at the bottom")
        const first = time.text, print = orbit.ringPrint(dial, face)
        paints.target = dial
        paints.clear()
        tryVerify(() => time.text !== first, 2000)
        verify(orbit.ringPrint(dial, face) === print, "same ring pixels")
        compare(paints.count, 0)
    }

    // C. One intent per press; an uncertain one waits for a read and the user's Retry.
    function test_C_intents() {
        enter({timer: "ready"})
        const panel = item("timerPanel"), message = item("timerMessage"), status = item("timerStatus")
        verify(hidden("timerRetry"))
        click("timerStart")
        compare(sent(), ["start"])
        compare(usable(), [])
        frame("timer-pending", panel)
        orbit.timer("running")
        take(orbit.command("started"))
        compare([message.text, status.text], ["Timer started.", "Running"])
        compare(usable(), ["timerPause"])
        compare(actions.slice(0, 3).map(name => String(item(name).contentItem.color)), [light.soft, light.ink, light.soft], "disabled text")
        press("timerPause")
        orbit.timer("paused")
        take(orbit.command("applied"))
        compare([message.text, status.text], ["Manual pause setting updated.", "Paused"])
        press("timerResume")
        orbit.timer("hold")
        take(orbit.command("unknown"))
        compare(message.text, "Command outcome unconfirmed.")
        compare(usable(), [], "no write before a read")
        verify(hidden("timerRetry"))
        frame("timer-uncertain", panel)
        orbit.timer("paused")
        settle()
        compare(usable(), ["timerRetry"])
        compare([message.text, status.text], ["Command outcome unconfirmed.", "Paused"])
        legible(panel, message.text)
        frame("timer-retry", panel)
        compare(sent(), ["start", "pause", "resume"], "nothing sent again by itself")
        const operation = orbit.operation()
        compare(names(actions), ["Start", "Pause", "Resume", "Retry"])
        actions.forEach(pill)
        click("timerRetry")
        compare(sent(), ["start", "pause", "resume", "resume"])
        compare(orbit.operation(), operation, "the original operation")
        orbit.timer("scheduled")
        take(orbit.command("applied"))
        compare(status.text, "Paused")
        verify(texts(panel).includes("Scheduled pause") && !texts(panel).includes("Manual pause"), "other holds stay")
        compare(usable(), ["timerPause"])
    }

    function test_C_refused_data() {
        return [{tag: "deadline_reached", message: "Too late to start the timer."}, {tag: "400", message: "The timer command failed."},
                {tag: "403", message: "You do not have permission to change the timer."}]
    }

    function test_C_refused(row) {
        enter({timer: "ready"})
        press("timerStart")
        take(orbit.command(row.tag))
        compare(item("timerStatus").text, "Ready")
        legible(item("timerPanel"), row.message)
        compare(usable(), ["timerStart"])
        pill("timerStart")
        frame("timer-refused-" + row.tag.replace("_", "-"), item("timerPanel"))
    }

    // D. Twelve steps with the server's states, open items, and each blocker once before Start.
    function test_D_setup_data() {
        const noTimer = without("api.timer-lifecycle.v1")
        return [
            {tag: "open-before", setup: 0, open: true, guidance: "Review the open steps. When you are ready, choose Start on the Timer page."},
            {tag: "disabled", setup: 0, open: true, timer: "hold", guidance: "Check the Timer page. Start is not available right now."},
            {tag: "no-timer", setup: 0, open: true, capabilities: noTimer, guidance: "Timer controls are unavailable."},
            {tag: "folded-before", setup: 0, toggle: true},
            {tag: "folded-after", setup: 1, timer: "paused"},
            {tag: "open-after", setup: 1, timer: "paused", toggle: true, open: true},
            {tag: "blocked-open", setup: 2, open: true, blocked: "timerPanel"},
            {tag: "blocked-folded", setup: 2, toggle: true, blocked: "timerPanel", expires: true},
            {tag: "blocked-no-timer", setup: 2, open: true, blocked: "setupBlockers", capabilities: noTimer}
        ].map(row => Object.assign({timer: "ready", capabilities: everything, toggle: false, open: false, guidance: "", blocked: ""}, row))
    }

    function test_D_setup(row) {
        enter({capabilities: row.capabilities, page: "Server", timer: row.timer, setup: row.setup})
        const panel = shown("guidedSetup"), later = "Not available yet"
        if (row.toggle)
            press("setupToggle")
        const words = texts(panel)
        verify(words.includes(row.setup === 1 ? "Guided setup · The timer has already started" : "Guided setup"))
        if (row.open) {
            let index = -1
            for (const [step, state] of [["Owner account", "Done"], ["Public URL", "Done"], ["Setup language", later], ["Time zone", later],
                    ["Reporting currency", "Done"], ["Services", "Open"], ["Timer settings", "Done"], ["Rules", "Done"],
                    ["Milestones", "Done"], ["Scene publication", later], ["Full simulation", later],
                    ["Start", row.setup === 1 ? "Done" : "Open"]]) {
                index = words.findIndex((word, i) => i > index && word === step && words[i + 1] === state)
                verify(index >= 0, step + ": " + state)
            }
        } else {
            verify(!words.includes("Owner account"))
            verify(card(panel).height <= 120, "one compact row")
            fuzzyCompare(at(labels(panel)[0]).y + labels(panel)[0].height / 2, at(item("setupToggle")).y + item("setupToggle").height / 2, 2)
        }
        const clear = "No blockers reported. The server checks again when you start."
        compare(words.includes(clear), row.guidance.length > 0)
        if (row.guidance)
            legible(panel, clear, row.guidance)
        compare(names(["setupToggle"]), [row.open ? "Hide setup" : "Show setup"])
        pill("setupToggle")
        frame("setup-" + row.tag, panel)

        const blockers = ["Start blockers", deadline, permission]
        compare(everywhere().filter(text => blockers.includes(text)), row.blocked ? blockers : row.guidance ? blockers.slice(0, 1) : [])
        if (!row.blocked)
            return
        if (row.blocked === "timerPanel")
            go("Timer")
        const place = texts(item(row.blocked)), start = place.indexOf("Start")
        compare(row.blocked === "timerPanel" ? place.slice(start - 3, start) : place, blockers)
        legible(item(row.blocked), ...blockers)
        frame("blockers-" + row.tag, item(row.blocked))
        if (row.expires) {
            now = Object.assign({}, now, {setup: null})
            tryVerify(() => !everywhere().some(text => blockers.includes(text)), 5000, "no stale blockers")
        }
    }

    // E. Without a valid status the notice stands alone, and the trial is offered on its own.
    function test_E_notice_data() {
        const absent = "This server does not offer setup status."
        return [
            {tag: "checking", setup: null, notice: "Guided setup · Checking setup…"},
            {tag: "absent", capabilities: without("api.setup-status.v1"), notice: absent, trial: true},
            {tag: "neither", capabilities: without("api.setup-status.v1", "api.setup-trial.v1"), notice: absent},
            {tag: "denied", setup: 403, notice: "Setup status is restricted to the signed-in owner.", trial: true,
             trialNotice: "Trials are restricted to the signed-in owner."},
            {tag: "invalid", setup: 200, notice: "The server sent an invalid setup status.", trial: true},
            {tag: "unavailable", setup: 503, notice: "Setup status is temporarily unavailable.", trial: true},
            {tag: "no-trial", setup: 0, capabilities: without("api.setup-trial.v1"),
             notice: "A trial cheer is not available yet on this server.", steps: true}
        ].map(row => Object.assign({capabilities: everything, trial: false, trialNotice: "", steps: false}, row))
    }

    function test_E_notice(row) {
        enter({capabilities: row.capabilities, page: "Server", setup: row.setup, timer: "ready"})
        const panel = shown("guidedSetup")
        legible(panel, row.notice)
        compare(texts(panel).includes("Owner account"), row.steps, "no invented steps")
        compare(!hidden("trialBits"), row.trial)
        compare(!hidden("setupToggle"), row.trial || row.steps)
        if (!row.trial && !row.steps)
            compare(texts(panel), [row.notice])
        if (row.trialNotice) {
            legible(panel, row.trialNotice)
        } else if (row.trial) {
            press("runTrial")
            take(orbit.trial("result"))
            legible(panel, "+0:01:00")
            pill("runTrial")
        }
        verify(card(panel) !== card(item("milestonePanel")), "a section of its own")
        frame("notice-" + row.tag, panel)
    }

    // F. Only a whole number from 1 to 1000000 is sent, exactly as entered, and nothing goes live.
    function test_F_bits() {
        enter({page: "Server", timer: "ready", setup: 0})
        const bits = shown("trialBits"), run = shown("runTrial"), panel = item("guidedSetup")
        const refusal = "Enter 1 to 1000000 Bits using digits only, without leading zeros."
        for (const value of ["0", "01", "1000001"]) {
            enterBits(value)
            verify(!texts(panel).includes(refusal), "gone while correcting")
            press("runTrial")
            compare([bits.text, orbit.trials().length], [value, 0])
            legible(panel, refusal)
        }
        frame("trial-bad-bits", bits)
        enterBits("100")
        press("runTrial")
        compare(Array.from(orbit.trials()), ["100"])
        verify(bits.readOnly && !run.enabled, "busy")
        once("Running trial…")
        frame("trial-pending", bits)
        take(orbit.trial("result"))
        verify(!bits.readOnly && run.enabled)
        const result = (heading, values) => {
            const words = texts(panel), from = words.indexOf(heading)
            verify(from >= 0, heading)
            compare(Object.keys(values).map(caption => words[words.indexOf(caption, from) + 1]), Object.values(values))
        }
        result("Trial result · No live changes", {"Bits": "100", "Matched rules": "1", "Time change after the cap": "+0:01:00",
            "Time after the trial": "1:01:00", "Score change (points)": "0", "Time limited by the cap": "No"})
        verify(orbit.languageModel().setLanguage("de"))
        compare(names(["runTrial"]), ["Test starten"])
        result("Testergebnis · Keine Änderungen am Livebetrieb", {"Bits": "100", "Zutreffende Regeln": "1",
            "Zeitänderung nach Begrenzung": "+0:01:00", "Zeit nach dem Test": "1:01:00",
            "Änderung des Punktestands (Punkte)": "0", "Zeit durch Höchstzeit begrenzt": "Nein"})
        verify(orbit.languageModel().setLanguage("en"))
        frame("trial-result", bits)
        compare([item("timerStatus").text, orbit.commands().length], ["Ready", 0], "nothing live")
        enterBits("99")
        verify(!texts(panel).includes("+0:01:00"), "no stale figures")
        verify(bits.background.radius === 6 && bits.height >= 44, "field")
        compare(names(["trialBits", "runTrial"]), ["Bits", "Run trial"])
        pill("runTrial")
    }

    function test_F_outcomes_data() {
        return [
            {tag: "missing_fact", message: "Trial only · A rule needs information this cheer does not provide."},
            {tag: "limit_reached", message: "Trial only · A simulation limit was reached."},
            {tag: "unsupported_rule", message: "Trial only · A rule could not be simulated."},
            {tag: "400", message: "The server refused the trial Bits value."},
            {tag: "403", message: "Trials are restricted to the signed-in owner."},
            {tag: "200", message: "The server sent an invalid trial result."},
            {tag: "503", message: "Trials are temporarily unavailable."}
        ]
    }

    function test_F_outcomes(row) {
        enter({page: "Server", timer: "ready", setup: 0})
        const panel = item("guidedSetup")
        press("runTrial")
        take(orbit.trial("result"))
        verify(texts(panel).includes("1:01:00"))
        press("runTrial")
        take(orbit.trial(row.tag))
        legible(panel, row.message)
        verify(!texts(panel).includes("1:01:00") && !texts(panel).includes("Matched rules"), "no figures without a result")
        pill("runTrial")
        frame("trial-" + row.tag.replace("_", "-"), item("trialBits"))
    }

    // G. The bar and its percentage only where the server gives an interval or a first target.
    function points(value) { return String(value) }

    function test_G_progress_data() {
        return [
            {tag: "m01", progress: 1, percent: "25%", position: 0.25, heads: ["Before first target", points(1000)],
             words: ["0/2", points(250), points(750)]},
            {tag: "m02", progress: 2, percent: "50%", position: 0.5, heads: ["Between targets", points(2000)],
             words: ["1/2", points(1500), points(500)]},
            {tag: "m03", progress: 3, heads: ["All targets completed"], words: ["2/2"]},
            {tag: "m04", progress: 4, percent: "0%", position: 0, heads: ["Between targets", points(2000)],
             words: ["1/2", points(800), "Deficit", points(200), points(1200)]},
            {tag: "m05", progress: 5, heads: ["No targets"], words: ["0/0", points(500)]},
            {tag: "loading", progress: null, words: ["Loading progress…"]},
            {tag: "denied", progress: 403, words: ["Access to milestone progress denied."]},
            {tag: "invalid", progress: 400, words: ["Invalid progress response."]},
            {tag: "unavailable", progress: 503, words: ["Milestone progress unavailable."]}
        ].map(row => Object.assign({percent: "", heads: []}, row))
    }

    function test_G_progress(row) {
        enter({page: "Milestones", progress: row.progress})
        const panel = shown("milestonePanel"), bar = item("milestoneBar"), words = texts(panel)
        const facts = row.words.concat("Milestones", row.percent || [])
        compare(facts.map(text => words.filter(word => word === text).length), facts.map(() => 1), "each once")
        legible(panel, ...facts)
        compare(words.filter(word => /%$|Acoustic|\d\/\d/.test(word)).length, row.heads.length ? (row.percent ? 2 : 1) : 0, "nothing invented")
        compare(words.some(word => /\d/.test(word)), row.heads.length > 0, "no stale amount")
        if (row.heads.length)
            verify(labels(panel).some(label => row.heads.includes(label.text) && label.font.bold && label.font.pixelSize >= 24), "heading")
        compare(bar.visible, row.percent.length > 0)
        verify(card(panel) !== card(item("guidedSetup")), "a section of its own")
        if (row.percent) {
            fuzzyCompare(bar.position, row.position, 0.000001)
            compare([bar.background.height, bar.background.radius], [18, 6])
            scrollTo(bar, 100)
            const middle = bar.height / 2, color = x => String(orbit.pixel(bar, x, middle))
            compare(color(bar.width - 14), light.panel)
            compare(color(bar.width * 0.12) === light.panel, row.position === 0, "filled from the left")
            verify(orbit.framePixels(bar, light.track) > 0, "outline")
            if (row.position > 0) {
                const start = orbit.pixel(bar, 4, middle).hslHue, end = orbit.pixel(bar, bar.width * row.position - 5, middle).hslHue
                verify(start >= 0.50 && start <= 0.57 && end >= 0.79 && end <= 0.85, "cyan to purple: " + start + ", " + end)
            } else {
                compare(color(4), light.panel, "nothing filled")
            }
            compare([color(-2), color(bar.width + 2)], [light.panel, light.panel], "nothing beside the bar")
        }
        frame("milestone-" + row.tag, panel)
    }

    // H. The short list repeats the two connections of the full rows and nothing else.
    function test_H_services_data() {
        return [
            {tag: "known", services: known, health: ["Connected", "Setup required"], guide: true},
            {tag: "unknown", services: ["unknown"], health: ["Unknown", "Unknown"], guide: true},
            {tag: "changing", services: ["connecting", "disconnected"], health: ["Connecting", "Disconnected"], guide: true},
            {tag: "both", services: ["disconnected", "connected"], health: ["Disconnected", "Connected"], guide: true},
            {tag: "loading", services: null, notice: "Loading provider status…"},
            {tag: "absent", capabilities: without("api.provider-status.v1"), notice: "Provider status is unavailable. This server does not offer it."},
            {tag: "denied", services: ["403"], notice: "Only the signed-in owner can view provider status."},
            {tag: "invalid", services: ["400"], notice: "The server sent an invalid provider status."},
            {tag: "unavailable", services: ["503"], notice: "Provider status is temporarily unavailable."}
        ].map(row => Object.assign({capabilities: everything, services: known, guide: false, notice: "", health: []}, row))
    }

    function services() { return texts(findChild(win.contentItem, "connectionSummary")) }

    function test_H_services(row) {
        enter({capabilities: row.capabilities, page: "Connections", services: row.services})
        const panel = shown("providerPanel"), words = texts(panel)
        compare(words.filter((word, i) => words[i - 1] === "Connection"), row.health)
        compare(commands().length, row.guide ? 19 : 0)
        if (row.notice) {
            once(row.notice)
            legible(win.contentItem, row.notice)
            verify(!services().some(word => ["Connected", "Connecting", "Disconnected", "Unknown", "Setup required"].includes(word)))
        } else {
            const summary = shown("connectionSummary")
            compare(services(), ["Services", "Twitch", row.health[0], "StreamElements", row.health[1]])
            const own = card(summary), below = card(panel), cards = Array.from(own.parent.children)
            verify(own !== below && own !== card(item("milestonePanel")), "a card of its own")
            compare(cards.indexOf(own) + 1, cards.indexOf(below), "directly above the details")
            compare([at(own).x, at(own).right, at(own).bottom + 14], [at(below).x, at(below).right, at(below).y])
            for (const page of ["Timer", "Milestones", "Server", "Connections"]) {
                go(page)
                compare(hidden("connectionSummary"), page !== "Connections", page)
            }
            for (let up = summary; up; up = up.parent)
                verify(up !== panel && up !== item("milestonePanel"), "outside both panels")
            legible(summary, ...services())
            compare(orbit.pixels(summary, light.good) > 0, row.health.includes("Connected"), "good only when connected")
        }
        verify(card(panel) !== card(item("milestonePanel")), "details in a section of their own")
        frame("services-" + row.tag, row.notice ? panel : item("connectionSummary"))
    }

    // H. Facts go with the next failed read; the guide stays unless access is denied.
    function test_H_lost() {
        enter({page: "Connections"})
        compare(services().length, 5)
        tell({services: ["503"]})
        verify(!services().includes("Connected") && guided())
        tell({services: ["403"]})
        verify(!services().includes("Connected") && commands().length === 0)
        once("Only the signed-in owner can view provider status.")
    }

    // I. A lost server leaves only recent facts, for three seconds, and no action.
    function test_I_loss() {
        enter({timer: "running"})
        const time = shown("timerCountdown"), dial = shown("timerDial")
        go("Server")
        press("setupToggle")
        press("runTrial")
        take(orbit.trial("result"))
        orbit.loseServer()
        settle()
        verify(hidden("guidedSetup", "trialBits", "setupBlockers") && !everywhere().includes("+0:01:00"), "setup and trial cleared")
        go("Connections")
        verify(texts().includes("Disconnected") && guided())
        go("Timer")
        verify(time.visible, "recent time stays")
        compare(usable(), [])
        pill("retry")
        frame("loss-offline", null)
        orbit.nextAttempt()
        settle()
        verify(texts().includes("Reconnecting") && hidden("retry"))
        frame("loss-reconnecting", null)
        // One deadline for the three facts. Without a rest tryVerify would wait its own five seconds.
        const end = Date.now() + 5000
        const rest = () => { const left = end - Date.now(); verify(left > 0, "five seconds are over"); return left }
        const over = check => tryVerify(check, rest(), "within five seconds")
        over(() => !time.visible)
        go("Connections")
        over(() => !services().includes("Connected"))
        go("Milestones")
        over(() => shown("milestonePanel") && hidden("milestoneBar"))
        console.info("test_I_loss, left of the five seconds:", rest(), "ms")
        settle()
        verify(!everywhere().some(text => /%$/.test(text) || text === "Connected"), "no false health")
        const notices = ["Timer unavailable.", "Milestone progress unavailable.", "Provider status is temporarily unavailable."]
        once(...notices)
        notices.forEach((notice, i) => { go(pages[i]); legible(win.contentItem, notice) })
        verify(guided())
        go("Timer")
        verify(dial.visible)
        frame("loss-expired", dial)
        orbit.timer("hold")
        orbit.serve(everything)
        orbit.nextAttempt()
        settle()
        verify(everywhere().includes("Connected"))
        go("Connections")
        verify(services().includes("Connected"), "on Connections")
        go("Timer")
        compare(usable(), [], "no write before a valid read")
        orbit.timer("running")
        settle()
        verify(time.visible)
        compare(usable(), ["timerPause"])
        frame("loss-restored", dial)
        orbit.expireSession()
        settle()
        verify(hidden("guidedSetup", "timerPanel", "timerDial", "milestonePanel", "connectionSummary", "providerPanel"))
        verify(shown("signIn").enabled)
        frame("session-end", null)
    }

    // J. Every width up and down through each change of layout: nothing cut, lost or covered.
    function test_J_reflow() {
        enter({width: 1100, height: 650, language: "de", darkTheme: true, page: "Server", timer: "long", setup: 0})
        const dial = item("timerDial"), time = item("timerCountdown"), bits = enterBits("1000000")
        go("Connections")
        const command = commands().reduce((long, other) => other.text.length > long.text.length ? other : long)
        verify(command.text.length > 90)
        for (const width of [1100, 980, 960, 959, 940, 959, 960, 1100]) {
            go("Server")
            bits.forceActiveFocus(Qt.TabFocusReason)
            win.width = width
            settle()
            verify(bits.activeFocus && bits.text === "1000000", width + ": same field focused")
            scrollTo(bits, 100)
            compare(orbit.look(bits), "", width + ": Bits")
            const inner = bits.width - bits.leftPadding - bits.rightPadding
            verify(bits.positionToRectangle(0).x >= -1 && bits.positionToRectangle(7).x <= inner + 1, width + ": seven digits")
            verifyLayout()
            go("Timer")
            fuzzyCompare(dial.width, dial.height, 0.5)
            verify(dial.width >= 300 && dial.width <= 462, width + ": ring " + dial.width)
            tryVerify(() => faceColor(dial) === dark.dial)
            ringed(dial, dark)
            compare(time.text, "1000:00:00")
            onFace(dial, time)
            compare(orbit.look(time), "", width + ": time")
            go("Connections")
            scrollTo(command, 100)
            compare(orbit.look(command), "", width + ": command")
            const end = command.positionToRectangle(command.length)
            verify(command.contentWidth <= command.width + 1 && end.x <= command.width + 1 && end.y + end.height <= command.height + 1)
            if (width === 940)
                verify(command.lineCount > 1, "wrapped")
        }
        win.width = 1300
        settle()
        verifyLayout()
    }

    // J. The longest German lines, each found, drawn and legible as a whole.
    function test_J_subjects_data() {
        return [{tag: "940-dark", width: 940, height: 600, darkTheme: true}, {tag: "940-light", width: 940, height: 600, darkTheme: false},
                {tag: "1100-dark", width: 1100, height: 650, darkTheme: true}, {tag: "1100-light", width: 1100, height: 650, darkTheme: false}]
    }

    function test_J_subjects(row) {
        enter({width: row.width, height: row.height, language: "de", darkTheme: row.darkTheme, timer: "awaiting", setup: 2, progress: 4})
        const timer = item("timerPanel")
        press("timerResume")
        take(orbit.command("unknown"))
        for (const [page, root, subjects] of [
                ["Timer", timer, ["0:00:00", "Warten auf Bestätigung des Endes", "Starthindernisse",
                         "Das feste Ende ist erreicht. Vor dem ersten Start können Sie es in der Serverdatei ändern.",
                         "Der Server erlaubt diesem Konto nicht, den Timer zu starten. Diese App kann das nicht ändern.",
                         "Befehlsausgang unbestätigt.", "Erneut versuchen"]],
                ["Milestones", item("milestonePanel"), ["Punktestand", "Fehlbetrag", "0%"]], ["Server", item("guidedSetup"), ["Test starten"]],
                ["Connections", item("consoleGuide"), ["Bei Abweichungen"]]]) {
            go(page)
            legible(root, ...subjects)
        }
        for (const command of commands()) {
            scrollTo(command, 100)
            compare(orbit.look(command), "", command.text)
        }
        legible(shown("connectionSummary"), "Einrichtung erforderlich")
        go("Server")
        const bits = enterBits("1000000")
        compare(orbit.look(bits), "")
    }

    // K. The jump lands at the first instruction; a marked command stays marked until copied.
    function test_K_console() {
        enter({page: "Server", setup: 0})
        const guide = item("consoleGuide")
        pill("consoleJump")
        press("consoleJump")
        tryVerify(() => Math.abs(guide.mapToItem(win.contentItem, 0, 0).y - 20) < 2)
        const first = win.activeFocusItem
        verify(!!first && (texts(first)[0] ?? "").startsWith("Before you begin"), "focus at the first instruction")
        verify(marked(first), "visible focus")
        frame("console-jump", guide)
        keyClick(Qt.Key_Tab)
        settle()
        const command = win.activeFocusItem
        verify(command instanceof TextEdit && command.text === firstCommand, "Tab leads to the first command")
        verify(orbit.inView(command) && marked(command), "visible focus")
        const name = orbit.nameOf(command)
        verify(name.length > 0 && !name.includes(firstCommand), "named after its step")
        frame("console-focus", command)

        orbit.setClipboard("untouched")
        scrollTo(command, 100)
        const from = command.positionToRectangle(5), to = command.positionToRectangle(20), part = firstCommand.slice(5, 20)
        mouseDrag(command, from.x + 1, from.y + from.height / 2, to.x - from.x, 0)
        compare(command.selectedText, part)
        tell({services: known, setup: 0})
        for (const width of [1100, 960, 959, 940]) {
            win.width = width
            settle()
            compare([command.selectedText, command.activeFocus], [part, true], width)
        }
        frame("console-selection", command)
        compare([command.selectedText, orbit.copiedLine()], [part, "untouched"])
        keyClick(Qt.Key_C, Qt.ControlModifier)
        compare(orbit.copiedLine(), part)
        keyClick(Qt.Key_A, Qt.ControlModifier)
        keyClick(Qt.Key_C, Qt.ControlModifier)
        compare(orbit.copiedLine(), firstCommand)
        go("Server")
        const address = labels(win.contentItem).find(label => label.text === origin)
        address.forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_A, Qt.ControlModifier)
        keyClick(Qt.Key_C, Qt.ControlModifier)
        compare(orbit.copiedLine(), origin)
        go("Connections")
        for (const [picture, start] of [["twitch", "Twitch 1."], ["elements", "StreamElements 1."], ["finish", "When you are finished"]])
            frame("console-" + picture, labels(guide).find(label => label.text.startsWith(start)))
        command.forceActiveFocus(Qt.TabFocusReason)
        command.select(5, 20)
        orbit.loseServer()
        settle()
        verify(command.visible && command.selectedText === part, "still marked after a loss")
        keyClick(Qt.Key_C, Qt.ControlModifier)
        compare(orbit.copiedLine(), part)
    }

    // L. Tab goes through every usable control in order, back again, each named and marked.
    function test_L_keys_data() {
        return [{tag: "ready", timer: "ready", action: "timerStart", name: "Starten"},
                {tag: "running", timer: "running", action: "timerPause", name: "Pausieren"},
                {tag: "paused", timer: "paused", action: "timerResume", name: "Fortsetzen"},
                {tag: "uncertain", timer: "paused", action: "timerRetry", name: "Erneut versuchen"}]
    }

    function test_L_keys(row) {
        enter({language: "de", darkTheme: row.tag === "running" || row.tag === "uncertain", timer: row.timer, setup: 0})
        if (row.tag === "uncertain") {
            press("timerResume")
            take(orbit.command("unknown"))
        }
        walk([...pages.map(page => "menu" + page), "signOut", "appearanceSystem", "appearanceLight", "appearanceDark", "languageChoice",
              "openSetup", row.action])
        compare(names([row.action]), [row.name])
        go("Connections")
        walk(["languageChoice", firstCommand])
        go("Server")
        walk(["languageChoice", origin, "setupToggle", "consoleJump", "trialBits", "runTrial"])
        compare(names(["setupToggle", "consoleJump", "trialBits", "runTrial"]),
                ["Einrichtung ausblenden", "Konsolenanleitung anzeigen", "Bits", "Test starten"])
    }

    function walk(order) {
        const here = () => win.activeFocusItem.objectName || win.activeFocusItem.text
        item(order[0]).forceActiveFocus(Qt.TabFocusReason)
        settle()
        for (const expected of order) {
            const target = win.activeFocusItem
            compare(here(), expected)
            verify(orbit.inView(target), "in view: " + expected)
            verify(orbit.nameOf(target).length > 0, "named: " + expected)
            verify(marked(target), "focus mark: " + expected)
            compare(orbit.survey(target).problems, "")
            if (expected !== order[order.length - 1])
                keyClick(Qt.Key_Tab)
            settle()
        }
        for (const expected of order.slice(0, -1).reverse()) {
            keyClick(Qt.Key_Backtab, Qt.ShiftModifier)
            settle()
            compare(here(), expected, "backwards")
        }
    }

    // L. Wheel and page keys reach all of the text; scrolling never presses or moves a button.
    function test_L_pointer() {
        enter({page: "Server", timer: "running", setup: 0})
        const flick = view(), run = item("runTrial"), rest = () => flick.contentHeight - flick.height - flick.contentY
        const bits = enterBits("77")
        tell({setup: 0})
        verify(bits.activeFocus && bits.text === "77", "entry kept through a poll")
        scrollTo(run, 450)
        const start = flick.contentY
        mouseWheel(run, 10, 10, 0, -120)
        tryVerify(() => flick.contentY > start)
        go("Timer")
        mouseWheel(shown("timerPause"), 10, 10, 0, -120)
        settle()
        go("Server")
        compare([orbit.trials().length, orbit.commands().length], [0, 0])
        flick.contentY = 0
        item("setupToggle").forceActiveFocus(Qt.TabFocusReason)
        for (let i = 0; i < 80 && rest() > 1; ++i) {
            const before = flick.contentY
            keyClick(Qt.Key_PageDown)
            settle()
            tryVerify(() => flick.contentY > before, 1000, "Page Down")
            verify(flick.contentY - before <= flick.height, "no line skipped")
        }
        verify(rest() <= 1, "the last line")
        const end = flick.contentY
        keyClick(Qt.Key_PageUp)
        tryVerify(() => flick.contentY < end)

        // Half of the button is below the window: pressing must not pull it up.
        const place = run.mapToItem(flick.contentItem, 0, 0).y + run.height / 2 - flick.height
        flick.contentY = place
        settle()
        mousePress(run, run.width / 2, 8)
        settle()
        compare([flick.contentY, orbit.trials().length], [place, 0])
        mouseRelease(run, run.width / 2, 8)
        compare([Array.from(orbit.trials()), sent()], [["77"], []])
    }

    // M. The ring, the time and its buttons are what one sees first, without scrolling.
    function test_M_firstView_data() {
        const rows = []
        for (const language of ["en", "de"])
            for (const [width, height] of [[1100, 650], [940, 600]])
                rows.push({width, height, language, timer: "running"}, {width, height, language, timer: "paused"})
        return rows.map(row => Object.assign({tag: [row.width, row.language, row.timer].join("-")}, row))
    }

    function test_M_firstView(row) {
        const night = row.language === "de"
        enter({width: row.width, height: row.height, language: row.language, darkTheme: night, timer: row.timer})
        const dial = shown("timerDial"), time = shown("timerCountdown"), status = shown("timerStatus")
        compare(view().contentY, 0, "nothing to scroll")
        if (row.timer === "running")
            frame("first-view", null, row.language, night)
        verify(dial.width >= 300 && Math.abs(dial.width - dial.height) < 1, "ring " + dial.width)
        for (const part of [dial, time, status].concat(actions.slice(0, 3).map(shown)))
            verify(orbit.inView(part), "in the window: " + (part.objectName || part.text))
        for (const label of [time, status]) {
            onFace(dial, label)
            compare(orbit.look(label), "")
        }
        compare(status.text, {en: {running: "Running", paused: "Paused"}, de: {running: "Läuft", paused: "Pausiert"}}[row.language][row.timer])
        compare(sent(), [])
    }

    // N. The item itself, from top to bottom and side to side, stands inside the window.
    function inWindow(target, when) {
        const box = at(target)
        verify(target.visible && box.x >= 0 && box.right <= win.width + 1 && box.y >= -1 && box.bottom <= win.height + 1,
               [when, target.objectName || target.text, "stands at", Math.round(box.y), "to", Math.round(box.bottom)].join(" "))
    }
    function outside(target) { return at(target).bottom <= 0 || at(target).y >= win.height }
    // Scrolls past an item, or back to what stands above it, and tells where the view then is.
    function turnAway(target, past) {
        const flick = view(), top = target.mapToItem(flick.contentItem, 0, 0).y
        flick.contentY = Math.max(0, past ? top + target.height + 40 : top - flick.height - 40)
        settle()
        verify(outside(target), "scrolled out of view")
        return flick.contentY
    }

    // N. The card grows with a wrapped address, so that nothing below covers it (R1602-1).
    function test_N_address_data() {
        return [{tag: "long", address: "https://" + ["a", "b", "c"].map(letter => letter.repeat(40)).join(".") + ".example.org"},
                {tag: "short", address: origin}]
    }

    function test_N_address(row) {
        enter({width: 960, height: 650, page: "Server", address: row.address})
        const address = labels(win.contentItem).find(label => label.text === row.address)
        verify(address instanceof TextEdit)
        const upper = card(address), lower = card(item("message")), below = card(item("guidedSetup"))
        for (const width of [960, 1100]) {
            win.width = width
            settle()
            compare(address.lineCount >= 2, row.tag === "long", width + ": wrapped")
            const end = at(address).y + address.contentHeight
            verify(end < at(upper).bottom, width + ": address ends at " + end + ", its card at " + at(upper).bottom)
            verify(at(upper).bottom < at(below).y && at(lower).bottom < at(below).y, width + ": above the setup")
            if (row.tag === "short")
                compare(upper.height, lower.height, width + ": equal strips")
        }
        const last = address.positionToRectangle(address.length)
        mouseDrag(address, last.x - 40, last.y + last.height / 2, 60, 0)
        verify(address.selectedText.length > 1 && row.address.endsWith(address.selectedText), "the last line can be marked")
        if (row.tag === "long")
            frame("long-address", null, "en", false)
    }

    // N. The focused command stays in the window when the text above it wraps again, unless one had scrolled
    // away from it (R1602-2).
    function test_N_reflow_data() { return [{tag: "in-view"}, {tag: "scrolled-away", away: true}] }

    function test_N_reflow(row) {
        enter({width: 1100, page: "Connections"})
        item("languageChoice").forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Tab)
        settle()
        const command = win.activeFocusItem, stands = () => command.mapToItem(view().contentItem, 0, 0).y
        compare(command.text, firstCommand)
        inWindow(command, "after Tab")
        const place = row.away ? turnAway(command, false) : 0
        for (const width of [940, 1100]) {
            const before = stands()
            win.width = width
            settle()
            verify(Math.abs(stands() - before) > 20, width + ": the command moved")
            verify(command.activeFocus, width + ": same focus")
            if (row.away) {
                compare(view().contentY, place, width + ": not scrolled back")
                continue
            }
            inWindow(command, width + ":")
            if (width === 940)
                frame("reflow-command", null, "en", false)
        }
    }

    // N. Pressing and marking a line at the lower edge leaves it under the pointer; reaching the
    // same line by Tab shows it whole (R1602-3).
    function test_N_edge_data() { return [{tag: "mouse"}, {tag: "field"}, {tag: "keys"}] }

    function test_N_edge(row) {
        enter({page: row.tag === "field" ? "Server" : "Connections", setup: row.tag === "field" ? 0 : 1})
        const flick = view(), all = commands(), index = all.findIndex(command => command.lineCount > 1)
        const target = row.tag === "field" ? shown("trialBits") : all[index]
        if (row.tag === "field")
            compare(all.length, 0, "no console command on Server")
        else
            verify(index > 0)
        verify(!target.activeFocus)
        if (row.tag === "keys")
            all[index - 1].forceActiveFocus(Qt.TabFocusReason)
        const from = target.positionToRectangle(row.tag === "field" ? 0 : 5), to = target.positionToRectangle(20)
        const place = Math.round(target.mapToItem(flick.contentItem, 0, from.y + from.height).y) + 2 - flick.height
        flick.contentY = place
        settle()
        verify(at(target).y < win.height && at(target).bottom > win.height, "only the first line in the window")
        if (row.tag === "keys") {
            keyClick(Qt.Key_Tab)
            settle()
            verify(target.activeFocus && flick.contentY > place)
            inWindow(target, "after Tab")
            return
        }
        const marking = row.tag === "mouse", y = from.y + from.height / 2, seen = []
        const look = () => { settle(); seen.push(flick.contentY) }
        mousePress(target, from.x + 1, y)
        look()
        if (marking)
            mouseMove(target, to.x, y, -1, Qt.LeftButton)
        look()
        mouseRelease(target, marking ? to.x : from.x + 1, y)
        look()
        verify(target.activeFocus)
        compare(seen, [place, place, place], "where the view stood when pressed, dragged and released")
        if (marking)
            compare(target.selectedText, target.text.slice(5, 20))
    }

    // N. Coming back to the program is no move of the focus: the view stays where one left it.
    function test_N_return() {
        enter({page: "Connections"})
        const command = commands()[0]
        command.forceActiveFocus(Qt.TabFocusReason)
        settle()
        const place = turnAway(command, true)
        suite.Window.window.requestActivate()
        tryVerify(() => !win.active)
        win.requestActivate()
        tryVerify(() => win.active && command.activeFocus)
        settle()
        compare(view().contentY, place)
    }

    // N. A button held somewhere else does not keep the next Tab stop out of the window (R1602-6).
    function test_N_held_data() { return [{tag: "Tab"}, {tag: "Backtab", back: true}] }

    function test_N_held(row) {
        enter({width: 960, page: "Connections"})
        const [command, after] = commands(), from = row.back ? after : item("languageChoice")
        from.forceActiveFocus(Qt.TabFocusReason)
        turnAway(command, !!row.back)
        mousePress(win.contentItem, 229, 100)
        settle()
        const kept = from.activeFocus
        if (row.back)
            keyClick(Qt.Key_Backtab, Qt.ShiftModifier)
        else
            keyClick(Qt.Key_Tab)
        settle()
        mouseRelease(win.contentItem, 229, 100)
        settle()
        verify(kept && command.activeFocus, "only the key moved the focus")
        inWindow(command, "after the release")
    }

    // O. #1665: beside the dial stand the next milestone and the two services, from the same reads as
    // their pages. A missing value is never an old one.
    function beside() { return ["nextMilestone", "timerServices"].map(name => texts(shown(name))) }

    function test_O1_next_data() {
        const unknown = (tag, progress) => ({tag, progress, en: ["Unknown"], de: ["Unbekannt"]})
        return [
            {tag: "before-first", progress: 1, place: 0.25, en: ["25%", "250 of 1000 points, 750 to go"], de: ["25%", "250 von 1000 Punkten, noch 750"]},
            {tag: "between", progress: 2, place: 0.5, en: ["50%", "1500 of 2000 points, 500 to go"], de: ["50%", "1500 von 2000 Punkten, noch 500"]},
            {tag: "all-completed", progress: 3, en: ["All targets completed"], de: ["Alle Ziele erreicht"]},
            {tag: "deficit", progress: 4, place: 0, en: ["0%", "800 of 2000 points, 1200 to go"], de: ["0%", "800 von 2000 Punkten, noch 1200"]},
            {tag: "empty", progress: 5, en: ["No targets"], de: ["Keine Ziele"]},
            unknown("loading", null), unknown("denied", 403), unknown("invalid", 400), unknown("unavailable", 503)
        ]
    }

    function test_O1_next(row) {
        enter({progress: row.progress})
        for (const [language, heading] of [["en", "Next milestone"], ["de", "Nächster Meilenstein"]]) {
            choose(language, false)
            compare(texts(shown("nextMilestone")), [heading].concat(row[language]))
            const bar = item("nextBar")
            compare(bar.visible, row.place !== undefined, "bar")
            if (bar.visible)
                fuzzyCompare(bar.position, row.place, 0.000001)
        }
        frame("next-" + row.tag, null)
    }

    function test_O2_services_data() { return test_H_services_data().filter(row => row.tag !== "absent") }

    function test_O2_services(row) {
        const german = {"Connected": "Verbunden", "Connecting": "Verbindung wird hergestellt", "Disconnected": "Nicht verbunden",
                        "Setup required": "Einrichtung erforderlich", "Unknown": "Unbekannt"}
        const health = row.notice ? ["Unknown", "Unknown"] : row.health
        enter({services: row.services})
        for (const [language, heading, words] of [["en", "Connections", health], ["de", "Verbindungen", health.map(word => german[word])]]) {
            choose(language, false)
            const part = shown("timerServices")
            compare(texts(part), [heading, "Twitch", words[0], "StreamElements", words[1]])
            const good = labels(part).filter(label => String(label.color) === light.good).map(label => label.text)
            compare(good, words.filter((word, i) => health[i] === "Connected"), "good only when connected")
            compare(orbit.pixels(part, light.good) > 0, good.length > 0)
        }
        frame("beside-" + row.tag, null)
        const lines = beside()[1].slice(1)
        go("Connections")
        compare(services().slice(1), row.notice ? [] : lines, "the same words on Connections")
    }

    // O3. A card that the server has nothing for leaves no gap.
    function test_O3_offers_data() {
        const [milestones, providers] = ["api.milestone-progress.v1", "api.provider-status.v1"]
        return [{tag: "no-milestones", capabilities: without(milestones), gone: ["nextMilestone"], left: "timerServices"},
                {tag: "no-providers", capabilities: without(providers), gone: ["timerServices"], left: "nextMilestone"},
                {tag: "neither", capabilities: without(milestones, providers), gone: ["nextMilestone", "timerServices"], left: ""}]
    }

    function test_O3_offers(row) {
        enter({capabilities: row.capabilities})
        const own = at(card(shown("timerPanel"))), dial = at(shown("timerDial"))
        verify(hidden(...row.gone))
        if (row.left)
            compare(at(shown(row.left)).y, own.y, "level with the dial's card")
        else
            compare(own.right - own.x, 676, "the whole width")
        fuzzyCompare(dial.x + dial.right, own.x + own.right, 1, "the dial in the middle")
    }

    function test_O4_caption_data() { return [{tag: "paused", caption: "Restzeit"}, {tag: "finished", caption: "Nachfrist"}] }

    function test_O4_caption(row) {
        enter({timer: row.tag, language: "de"})
        const words = texts(item("timerPanel"))
        compare(words.filter(text => ["Restzeit", "Hauptzeit", "Nachfrist"].includes(text)), [row.caption])
    }

    // O5. A refused read takes its own card's value at once, and only that.
    function test_O5_refused() {
        enter()
        const next = ["Next milestone", "50%", "1500 of 2000 points, 500 to go"]
        const facts = (twitch, elements) => ["Connections", "Twitch", twitch, "StreamElements", elements]
        compare(beside(), [next, facts("Connected", "Setup required")])
        tell({progress: 503})
        compare(beside(), [["Next milestone", "Unknown"], facts("Connected", "Setup required")])
        tell({progress: 2})
        tell({services: ["403"]})
        compare(beside(), [next, facts("Unknown", "Unknown")])
        tell({progress: 4, services: ["connecting", "disconnected"]})
        compare(beside(), [["Next milestone", "0%", "800 of 2000 points, 1200 to go"], facts("Connecting", "Disconnected")])
    }

    // O6. After a loss the last values stay for three seconds, under the word that the connection is gone.
    function test_O6_loss() {
        enter({timer: "running"})
        const page = shown("timerPage"), before = beside()
        const unknown = [["Next milestone", "Unknown"], ["Connections", "Twitch", "Unknown", "StreamElements", "Unknown"]]
        orbit.loseServer()
        settle()
        compare(beside(), before)
        verify(!texts(page).includes("Disconnected") && texts().includes("Disconnected"), "said at the top")
        pill("retry")
        // One deadline for the three facts, as in I_loss.
        const end = Date.now() + 5000
        const rest = () => { const left = end - Date.now(); verify(left > 0, "five seconds are over"); return left }
        tryVerify(() => JSON.stringify(beside()) === JSON.stringify(unknown), rest(), "both unknown")
        tryVerify(() => !texts(page).some(text => /[\d%]|^Connected$/.test(text)), rest(), "no old value")
        frame("beside-lost", null)
        orbit.timer("hold")
        now = {setup: null, progress: null, services: null}
        orbit.serve(everything)
        orbit.nextAttempt()
        settle()
        compare(beside(), unknown, "nothing before the first answers")
        tell({setup: 1, progress: 4, services: ["disconnected", "connected"]})
        compare(beside(), [["Next milestone", "0%", "800 of 2000 points, 1200 to go"],
                           ["Connections", "Twitch", "Disconnected", "StreamElements", "Connected"]])
    }

    // O7. The page at its smallest and at its full width, first with short and then with the longest texts.
    function test_O7_fit_data() {
        const rows = []
        for (const [width, height, page, dial] of [[940, 600, 676, 300], [1300, 800, 941, 450]])
            for (const [language, darkTheme] of [["en", false], ["en", true], ["de", false], ["de", true]])
                rows.push({tag: [width, language, darkTheme ? "dark" : "light"].join("-"), width, height, page, dial, language, darkTheme})
        return rows
    }

    function fits(row) {
        const page = shown("timerPage"), box = at(page), right = at(shown("timerBeside"))
        const own = at(card(item("timerPanel"))), dial = at(shown("timerDial"))
        compare([box.right - box.x, right.right - right.x, right.x - own.right, dial.right - dial.x], [row.page, 264, 12, row.dial])
        fuzzyCompare(box.x + box.right, 224 + win.width, 1, "the page is centred")
        fuzzyCompare(dial.x + dial.right, own.x + own.right, 1, "the dial in the middle of its card")
        compare([right.y, at(shown("nextMilestone")).y], [own.y, own.y], "tops level")
        for (const label of labels(page)) {
            const text = at(label), edge = at(card(label))
            verify(text.x > edge.x && text.right < edge.right, "sideways: " + label.text)
        }
    }

    function test_O7_fit(row) {
        const picture = name => frame(name, null, row.language, row.darkTheme)
        enter({width: row.width, height: row.height, language: row.language, darkTheme: row.darkTheme, timer: "running", setup: 0})
        fits(row)
        compare(view().contentY, 0, "nothing scrolled")
        for (const name of ["timerDial", "timerStart", "timerPause", "timerResume", "nextMilestone", "timerServices"])
            inWindow(shown(name), "first view")
        picture("fit-running")
        orbit.timer("awaiting")
        tell({progress: 6, services: ["connecting", "setup_required"]})
        tryCompare(item("timerCountdown"), "text", "0:00:00")
        settle()
        const flick = view(), words = texts(item("timerPage")), whole = new Set()
        const longest = /^-9223372036854\D775808 (of|von) 9223372036854\D775807 .*\b18446744073709\D551615\b/
        verify(words.some(text => longest.test(text)), "the longest numbers")
        for (const [name, place] of [["top", 0], ["bottom", Math.max(0, flick.contentHeight - flick.height)]]) {
            flick.contentY = place
            settle()
            const seen = orbit.survey(win.contentItem), drawn = Array.from(seen.drawn)
            compare(seen.problems, "", name)
            labels(item("timerPage")).filter(label => orbit.inView(label) && drawn.includes(label.text)).forEach(label => whole.add(label.text))
            fits(row)
            picture("fit-long-" + name)
        }
        compare(words.filter(text => !whole.has(text)), [], "every text drawn whole")
    }

    // S. #1667: beside the milestone card stands every target of the read. The marks come only from the
    // server's count. The expected words are written by hand from the examples table.
    function listed() { return texts(shown("milestoneList")) }
    function noList() { return hidden("milestoneList") && !texts(shown("milestonePage")).some(text => /\d/.test(text)) }
    // What the list says of the targets 1000 to 64000 when the first `reached` are reached.
    function sixtyFour(reached) {
        const all = ["Targets"]
        for (let i = 0; i < 64; ++i)
            all.push(i < reached ? "Reached" : i > reached ? "Later" : "Next", (i + 1) + "000")
        return all
    }
    // From the choice of the language, the last stop of the menu, into the list.
    function tabIn(expected) {
        shown(expected)
        item("languageChoice").forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Tab)
        settle()
        compare(win.activeFocusItem.objectName, expected)
    }
    // The list at the left edge of the page, today's card at the right one, and 12 between them.
    function twoCards() {
        const page = at(shown("milestonePage")), left = at(card(shown("milestoneList"))), right = at(card(shown("milestonePanel")))
        compare([left.x, left.right - left.x, right.x - left.right, right.right, right.y], [page.x, 280, 12, page.right, left.y],
                win.width + ": two cards, tops level")
        return page
    }

    function test_S1_states_data() {
        const next = {en: ["Targets", "Reached", "1000", "Next", "2000"], de: ["Ziele", "Erreicht", "1000", "Als Nächstes", "2000"]}
        return [
            {tag: "before-first", progress: 1, en: ["Targets", "Next", "1000", "Later", "2000"], de: ["Ziele", "Als Nächstes", "1000", "Später", "2000"]},
            {tag: "between", progress: 2, en: next.en, de: next.de},
            {tag: "all-reached", progress: 3, en: ["Targets", "Reached", "1000", "Reached", "2000"], de: ["Ziele", "Erreicht", "1000", "Erreicht", "2000"]},
            {tag: "deficit", progress: 4, en: next.en, de: next.de},
            {tag: "none", progress: 5}, {tag: "open", progress: null}, {tag: "denied", progress: 403},
            {tag: "invalid", progress: 400}, {tag: "unavailable", progress: 503}
        ]
    }

    function test_S1_states(row) {
        enter({page: "Milestones", progress: row.progress})
        const page = at(shown("milestonePage")), own = at(card(shown("milestonePanel")))
        for (const language of ["en", "de"]) {
            choose(language, false)
            if (row.en)
                compare(listed(), row[language])
            else
                verify(hidden("milestoneList"), "no list")
        }
        if (!row.en)
            compare([own.x, own.right - own.x], [page.x, 676], "the whole width")
        frame("list-" + row.tag, null)
        go("Timer")
        verify(hidden("milestoneList"), "only on Milestones")
    }

    function test_S2_all_data() { return [0, 1, 40, 64].map(reached => ({tag: reached + " reached", reached})) }

    function test_S2_all(row) {
        enter({page: "Milestones", progress: 100 + row.reached})
        compare(listed(), sixtyFour(row.reached))
    }

    function test_S3_names_data() {
        return [{tag: "en", list: "Targets", lines: ["Reached: 1000", "Next: 2000"]},
                {tag: "de", list: "Ziele", lines: ["Erreicht: 1000", "Als Nächstes: 2000"]}]
    }

    function test_S3_names(row) {
        enter({page: "Milestones", language: row.tag})
        const list = shown("milestoneList"), lines = [0, 1].map(i => shown("milestoneTarget" + i))
        compare([orbit.roleOf(list), orbit.nameOf(list)], [Accessible.List, row.list])
        const heading = labels(list)[0]
        compare([heading.text, heading.Accessible.ignored], [row.list, true], "the heading is not read twice")
        compare(lines.map(line => orbit.roleOf(line)), [Accessible.ListItem, Accessible.ListItem])
        compare(lines.map(line => orbit.nameOf(line)), row.lines)
        for (const line of lines)
            compare(labels(line).map(label => label.Accessible.ignored), [true, true], "not read twice")
    }

    function test_S4_keys() {
        enter({page: "Milestones", progress: 140})
        tabIn("milestoneTarget40")
        for (const [key, name] of [[0, "milestoneTarget40"], [Qt.Key_Down, "milestoneTarget41"], [Qt.Key_End, "milestoneTarget63"],
                [Qt.Key_Down, "milestoneTarget63"], [Qt.Key_Home, "milestoneTarget0"], [Qt.Key_Up, "milestoneTarget0"],
                [Qt.Key_Tab, "menuTimer"], [Qt.Key_Backtab, "milestoneTarget0"]]) {
            if (key)
                keyClick(key, key === Qt.Key_Backtab ? Qt.ShiftModifier : Qt.NoModifier)
            settle()
            compare(win.activeFocusItem.objectName, name)
            inWindow(win.activeFocusItem, "after the key")
            verify(marked(win.activeFocusItem), "focus mark: " + name)
            if (key === Qt.Key_Down && name === "milestoneTarget41")
                frame("list-focus", null)
        }
    }

    // S5. A new read of as many targets changes words only: the line, its focus and the place stay.
    function test_S5_read_data() {
        return [{tag: "one more", from: 140, to: 141, line: 50, first: 40, before: ["Next", "Later"], after: ["Reached", "Next"]},
                {tag: "one less", from: 141, to: 140, line: 50, first: 40, before: ["Reached", "Next"], after: ["Next", "Later"]},
                {tag: "deficit", from: 2, to: 4, line: 0, first: 0, before: ["Reached", "Next"], after: ["Reached", "Next"]}]
    }

    function test_S5_read(row) {
        enter({page: "Milestones", progress: row.from})
        const line = shown("milestoneTarget" + row.line), deficit = () => texts(item("milestonePanel")).includes("Deficit")
        const marks = () => [0, 1].map(i => texts(item("milestoneTarget" + (row.first + i)))[0])
        tabIn("milestoneTarget" + (row.from === 2 ? 1 : row.from - 100))
        keyClick(Qt.Key_Home)
        for (let i = 0; i < row.line; ++i)
            keyClick(Qt.Key_Down)
        settle()
        const place = view().contentY
        verify(win.activeFocusItem === line && (place > 0) === (row.line > 0))
        compare([marks(), deficit()], [row.before, false])
        tell({progress: row.to})
        compare([marks(), deficit()], [row.after, row.to === 4])
        verify(win.activeFocusItem === line, "the same line has the focus")
        compare(view().contentY, place)
    }

    // S6. The lines go with the values, at once or after three seconds, and hand on the focus.
    function test_S6_gone_data() {
        return [{tag: "denied", progress: 403, to: "menuMilestones"}, {tag: "unavailable", progress: 503, to: "menuMilestones"},
                {tag: "lost", to: "menuMilestones"}, {tag: "session over", over: true, to: "username"}]
    }

    function test_S6_gone(row) {
        enter({page: "Milestones", progress: 140})
        tabIn("milestoneTarget40")
        if (row.progress) {
            tell({progress: row.progress})
            verify(noList(), "at once")
        } else if (row.over) {
            orbit.expireSession()
            settle()
            verify(hidden("milestoneList", "milestonePage"))
        } else {
            orbit.loseServer()
            settle()
            compare(listed(), sixtyFour(40), "the last values")
            verify(!texts(item("milestonePage")).includes("Disconnected") && texts().includes("Disconnected"), "said at the top")
            tryVerify(noList, 5000, "no old value")
            frame("list-lost", null)
        }
        tryVerify(() => shown(row.to).activeFocus, 5000, "focus on " + row.to)
        if (row.tag !== "lost")
            return
        now = {setup: null, progress: null, services: null}
        orbit.serve(everything)
        orbit.nextAttempt()
        settle()
        verify(noList(), "nothing before the first answer")
        tell({progress: 141})
        compare(listed(), sixtyFour(41), "only the new values")
    }

    // S7. The page at its smallest and at its full width, first with two targets and then with the longest list.
    function test_S7_fit_data() { return test_O7_fit_data() }

    function test_S7_fit(row) {
        const picture = name => frame(name, null, row.language, row.darkTheme)
        enter({width: row.width, height: row.height, language: row.language, darkTheme: row.darkTheme, page: "Milestones"})
        const fitting = () => {
            const page = twoCards()
            compare(page.right - page.x, row.page)
            fuzzyCompare(page.x + page.right, 224 + win.width, 1, "centred")
            for (const label of labels(item("milestonePage"))) {
                const text = at(label), edge = at(card(label))
                verify(text.x > edge.x && text.right < edge.right, "sideways: " + label.text)
            }
        }
        fitting()
        compare(view().contentY, 0, "nothing scrolled")
        for (const name of ["milestoneList", "milestonePanel"])
            inWindow(card(item(name)), "first view")
        picture("list-short")
        tell({progress: 165})
        fitting()
        verify(listed().some(text => /^-9223372036854\D775808$/.test(text)), "the longest number")
        // The survey sees a line that is cut off sideways, but not the second line of a number.
        let wrapped = 0
        for (let i = 0; i < 64; ++i) {
            const line = item("milestoneTarget" + i), number = labels(line)[1], place = number.mapToItem(line, 0, 0).y
            verify(number.contentHeight <= number.height, "whole number: " + number.text)
            verify(place >= 0 && place + number.height <= line.height, "inside its line: " + number.text)
            wrapped += number.lineCount > 1
        }
        verify(wrapped > 0, "a number wraps")
        readAll("Milestones")
        view().contentY = 0
        picture("list-long-top")
        scrollTo(item("milestoneTarget32"), 100)
        picture("list-long-next")
    }

    // Q. #1666: the ring's line is the share of the maximum, and a caption names the maximum. Without a
    // present pair of reads the ring is whole and nothing is said. The expected values are by hand.
    function tone(degrees) {
        const seen = ringPixel(item("timerDial"), degrees)
        return seen.hslSaturation > 0.3 ? "bright" : String(seen) === light.panel ? "none" : "track"
    }
    // Answers reads until the ring at 180 and at 360 degrees and the caption, seen and spoken, are these.
    function share(at180, at360, text) {
        const line = item("timerMaximum"), wanted = JSON.stringify([at180, at360, text !== "", text, text])
        tryVerify(() => { feed(); return JSON.stringify([tone(180), tone(360), line.visible, line.text, orbit.nameOf(line)]) === wanted }, 5000, wanted)
    }
    function whole() { share("bright", "bright", "") }
    function half() { share("bright", "track", "of at most 2:00 hours") }
    function limit(maximum, setup = 1) { orbit.limit(JSON.stringify(maximum) ?? ""); tell({setup}) }
    function enterHalf() { enter({timer: "scheduled"}); limit("7200000"); half() }

    function test_Q1_share() {
        const one = "of at most 1:00 hours"
        enterHalf()
        limit("3600000")
        share("bright", "bright", one)
        for (const [state, word, ring, text] of [["long", "1000:00:00", "bright", one], ["ended", "Finished", "track", one],
                ["grace", "In grace period", "track", ""], ["finished", "Grace period", "track", ""]]) {
            orbit.timer(state)
            tryVerify(() => texts(item("timerPanel")).includes(word), 2000, word)
            share(ring, ring, text)
        }
    }

    // Q2. Seconds and equal reads never draw the ring again, another degree does.
    function test_Q2_still() {
        enter({timer: "running"})
        limit("43200000")
        const dial = shown("timerDial"), time = shown("timerCountdown")
        share("track", "track", "of at most 12:00 hours")
        const print = orbit.ringPrint(dial, face)
        paints.target = dial
        paints.clear()
        for (let i = 0; i < 2; ++i) {
            const last = time.text
            tell({setup: 1})
            tryVerify(() => { feed(); return time.text !== last }, 2000)
        }
        compare([paints.count, dial.sweep, orbit.ringPrint(dial, face) === print], [0, 22, true])
        limit("7200000")
        half()
        verify(paints.count > 0 && orbit.ringPrint(dial, face) !== print, "drawn again")
    }

    // Q3. No maximum, an unusable read, and one read from before the first Start with one from after it.
    function test_Q3_unknown() {
        enterHalf()
        for (const [maximum, setup] of [[null, 1], [undefined, 1], ["7200000", 0]]) {
            limit(maximum, setup)
            whole()
            limit("7200000")
            half()
        }
        orbit.timer("ready")
        tryCompare(item("timerStatus"), "text", "Ready")
        whole()
        orbit.timer("scheduled")
        half()
    }

    // Q4. Each of the two reads counts for three seconds, a refused one not at all.
    function test_Q4_expiry() {
        enterHalf()
        now = Object.assign({}, now, {setup: null})
        whole()
        verify(shown("timerCountdown"), "only the setup is too old")
        tell({setup: 1})
        half()
        for (const state of ["hold", "403"]) {
            orbit.timer(state)
            tryVerify(() => { feed(); return hidden("timerCountdown") }, 5000, state)
            compare([item("timerDial").sweep, item("timerMaximum").text], [-1, ""], "at once")
            whole()
            orbit.timer("scheduled")
            half()
        }
    }

    // Q5. After a loss or a new sign-in only a new read of the setup brings the maximum back.
    function test_Q5_session_data() { return [{tag: "lost"}, {tag: "signed-out", out: true}] }

    function test_Q5_session(row) {
        enterHalf()
        now = Object.assign({}, now, {setup: null})
        tryVerify(() => orbit.setupPending())
        if (row.out) {
            press("signOut")
            take(orbit.signOutReply(200))
        } else {
            orbit.loseServer()
            settle()
            verify(shown("timerCountdown"), "recent digits stay")
        }
        compare([item("timerDial").sweep, item("timerMaximum").text], [-1, ""], "at once")
        if (row.out) {
            item("username").text = item("password").text = "u".repeat(8)
            press("signIn")
        } else {
            orbit.serve(everything)
            orbit.nextAttempt()
        }
        tryVerify(() => !hidden("timerCountdown"))
        const caption = item("timerMaximum")
        compare([item("timerDial").sweep, caption.visible, caption.text, orbit.nameOf(caption)], [-1, false, "", ""], "before the setup")
        whole()
        limit("7200000")
        half()
    }

    // Q6. Hours without days, and the longest number, inside the ring in both languages and themes.
    function test_Q6_fit_data() { return [{tag: "small", width: 940, height: 600}, {tag: "wide", width: 1300, height: 800}] }

    function test_Q6_fit(row) {
        enter({width: row.width, height: row.height, timer: "scheduled"})
        const line = item("timerMaximum"), longest = row.tag === "small" ? [["9223372036854775807", "2562047788015:12:55,807"]] : []
        for (const [maximum, hours] of [["43200000", "12:00"], ["129600000", "36:00"], ...longest]) {
            limit(maximum)
            for (const language of hours.includes(",") ? ["de"] : ["en", "de"]) {
                const german = language === "de", text = german ? "von höchstens " + hours + " Stunden" : "of at most " + hours + " hours"
                choose(language, german)
                compare([line.text, orbit.nameOf(line), String(line.color)], [text, text, german ? "#b7b5bd" : light.soft])
                onFace(shown("timerDial"), line)
                compare(orbit.look(line), "", text)
                frame("maximum-" + maximum, null, language, german)
            }
        }
    }

    // H. #1844: until the event has started, the pages Timer and Connections say what a Start without a
    // healthy Twitch link means. Texts and rows are the table of the pull request.
    readonly property var withTwitch: everything.concat("api.twitch-setup.v1")
    readonly property var missing: ({en: "Link Twitch before you start. If you start now, the subathon can run without Twitch until it ends.",
                                     de: "Verknüpfen Sie Twitch vor dem Start. Sonst kann der Subathon bis zum Ende ohne Twitch laufen."})
    readonly property var renew: ({en: "If you start now, the timer runs, but no subs, bits or tips count until the Twitch channel is linked again.",
                                   de: "Nach dem Start läuft der Timer, aber Subs, Bits und Tips zählen erst, wenn der Twitch-Kanal wieder verknüpft ist."})
    readonly property string again: "ready 7 with link_again application_changed example_login"
    readonly property string unlinked: "No channel linked."
    readonly property var hintOn: ({Timer: "timerTwitchHint", Connections: "twitchStartHint"})

    function enterTwitch(options = {}) {
        enter(Object.assign({capabilities: withTwitch, timer: "ready", setup: 0, twitch: "ready 7"}, options))
    }
    // The open page shows this warning once, or none; its line says the same and is no Tab stop.
    function warned(page, words) {
        const all = Object.values(missing).concat(Object.values(renew))
        compare(texts().filter(text => all.includes(text)), words ? [words] : [], "warning on " + page)
        const line = item(hintOn[page])
        compare([line.visible, line.text, orbit.nameOf(line), line.activeFocusOnTab], [!!words, words, words, false], page)
    }
    // Both pages, the usable timer actions and every timer command so far; then the same page is open.
    function warns(words, controls = ["timerStart"], commands = []) {
        const open = pages.find(page => orbit.tabOf(item("menu" + page)) === "chosen")
        go("Timer")
        warned("Timer", words)
        compare([usable(), sent()], [controls, commands])
        go("Connections")
        warned("Connections", words)
        go(open)
    }
    // What the card says, also while another page is open: the sign that a Twitch answer has arrived.
    function cardSays(text) { return Array.from(item("twitchPanel").children).some(line => line.text === text) }
    function relink(answer, text) {
        tell({twitch: answer})
        verify(cardSays(text), text)
    }
    function holdTwitch() { now = Object.assign({}, now, {twitch: null}) }

    // The warning as drawn in the smallest window, beside Start and above Copy.
    function test_H1_missing_data() {
        return ["en-light", "en-dark", "de-light", "de-dark"].map(tag => ({tag, language: tag.slice(0, 2), darkTheme: tag.endsWith("dark")}))
    }
    function pictured(name, words, row) {
        warns(words)
        for (const [page, before, button, en, de] of [["Timer", "openSetup", "timerStart", "Start", "Starten"],
                                                      ["Connections", "languageChoice", "twitchCopy", "Copy", "Kopieren"]]) {
            go(page)
            compare([view().contentY, orbit.look(item(hintOn[page]))], [0, ""], "first view of " + page)
            inWindow(shown(button), "first view")
            compare(names([button]), [row.language === "de" ? de : en])
            if (page === "Timer") {
                inWindow(shown("openSetup"), "first view")
                compare([shown("timerDial").width, shown("timerBeside").width], [300, 264])
            }
            frame("twitch-" + name + "-" + page.toLowerCase(), null, row.language, row.darkTheme)
            walk([before, button])
        }
    }
    function test_H1_missing(row) {
        enterTwitch(Object.assign({twitch: "none 7"}, row))
        pictured("missing", missing[row.language], row)
        orbit.setClipboard("before")
        press("twitchCopy")
        compare(orbit.copiedLine(), "https://timer.example/twitch")
        go("Timer")
        press("timerStart")
        warns("", [], ["start"])
    }

    function test_H2_renew_data() { return test_H1_missing_data() }
    function test_H2_renew(row) {
        enterTwitch(Object.assign({twitch: again}, row))
        pictured("renew", renew[row.language], row)
        legible(shown("twitchPanel"), "example_login",
                row.language === "de" ? "Die Twitch-Anwendung wurde geändert." : "The Twitch application was changed.")
        go("Timer")
        click("timerStart")
        warns("", [], ["start"])
        orbit.timer("running")
        take(orbit.command("started"))
        warns("", ["timerPause"], ["start"])
    }

    function test_H3_linked() {
        enterTwitch()
        warns(missing.en)
        relink("ready 7 with linked - -", "Broadcaster linked")
        warns("")
        verify(cardSays("Broadcaster linked"))
    }

    function test_H4_unknown_data() {
        return [{tag: "uncertain", answer: "ready 7 with uncertain refresh_uncertain -", text: "The link status is unknown."},
                {tag: "unverified", answer: "ready 7 with unverified rejected -", text: "The link is unverified."},
                {tag: "503", answer: "503", text: "Twitch setup status is unavailable."}]
    }
    function test_H4_unknown(row) {
        enterTwitch({twitch: again})
        warns(renew.en)
        relink(row.answer, row.text)
        warns("")
        verify(cardSays(row.text))
    }

    function test_H5_started_data() {
        return [{tag: "Running", controls: ["timerPause"]}, {tag: "Paused", controls: ["timerResume"]}, {tag: "Finished", controls: []}]
    }
    function test_H5_started(row) {
        enterTwitch()
        warns(missing.en)
        orbit.timer(row.tag.toLowerCase())
        tryCompare(item("timerStatus"), "text", row.tag)
        relink("ready 7", unlinked)
        verify(shown("openSetup"), "the setup is still open")
        warns("", row.controls)
    }

    // The words change in place: the page stays open and the focus where it is.
    function test_H6_still_data() {
        return [{tag: "Timer", button: "timerStart", controls: ["timerStart"]}, {tag: "Connections", button: "twitchCopy", controls: []}]
    }
    function test_H6_still(row) {
        const still = words => {
            warned(row.tag, words)
            compare([win.activeFocusItem.objectName, usable(), sent()], [row.button, row.controls, []])
            verify(orbit.inView(item(row.button)) && marked(item(row.button)), "visible focus")
        }
        enterTwitch({page: row.tag})
        item(row.button).forceActiveFocus(Qt.TabFocusReason)
        still(missing.en)
        relink("ready 7", unlinked)
        still(missing.en)
        relink(again, "Link the channel again.")
        still(renew.en)
        holdTwitch()
        choose("de", false)
        still(renew.de)
        relink("ready 7 with linked - -", "Kanal verknüpft")
        still("")
    }

    function test_H7_expired_data() { return [{tag: "twitch", controls: ["timerStart"]}, {tag: "timer", controls: []}] }
    function test_H7_expired(row) {
        const twitch = row.tag === "twitch"
        enterTwitch()
        warns(missing.en)
        twitch ? holdTwitch() : orbit.timer("hold")
        tryVerify(() => { feed(); return twitch ? cardSays("Twitch setup status is unavailable.") : texts().includes("Timer unavailable.") }, 5000)
        compare([cardSays(unlinked), item("timerStatus").text], twitch ? [false, "Ready"] : [true, ""], "only one is too old")
        warns("", row.controls)
        orbit.timer("ready")
        relink("ready 7", unlinked)
        compare(item("timerStatus").text, "Ready")
        warns(missing.en)
    }

    // An own Twitch command keeps the old link on the card, but no warning rests on it.
    function test_H8_command() {
        enterTwitch({page: "Connections"})
        warns(missing.en)
        holdTwitch()
        press("twitchStart")
        verify(cardSays(unlinked))
        warns("")
        take(orbit.twitchAnswer("accepted 8"))
        verify(cardSays(unlinked))
        warns("")
        relink("ready 8 start done", unlinked)
        warns(missing.en)
        compare(orbit.twitchLinks(), ["start 7"])
    }

    // Another read is the first to say that the event has started.
    function test_H9_first_data() { return [{tag: "setup", more: []}, {tag: "time", more: ["api.setup-time.v1"]}] }
    function test_H9_first(row) {
        enterTwitch({capabilities: withTwitch.concat(row.more)})
        orbit.time("G")
        warns(missing.en)
        if (row.tag === "setup") {
            tell({setup: 1})
            verify(hidden("openSetup"), "the setup says started")
        } else {
            orbit.time("G locked")
            go("TimeSettings")
            tryVerify(() => texts().includes("The timer has started. These settings are fixed."))
            go("Timer")
        }
        compare([cardSays(unlinked), item("timerStatus").text], [true, "Ready"])
        warns("")
    }

    function test_H10_no_timer() {
        enterTwitch({capabilities: withTwitch.filter(id => id !== "api.timer-lifecycle.v1"), page: "Connections"})
        warned("Connections", missing.en)
        tell({setup: 1})
        go("Server")
        verify(texts().includes("Guided setup · The timer has already started"))
        go("Connections")
        verify(cardSays(unlinked))
        warned("Connections", "")
        compare([hidden("menuTimer", "timerPage"), usable(), sent()], [true, [], []])
    }

    function test_H11_retry() {
        enterTwitch()
        warns(missing.en)
        press("timerStart")
        orbit.timer("hold")
        take(orbit.command("unknown"))
        compare(item("timerMessage").text, "Command outcome unconfirmed.")
        warns("", [], ["start"])
        orbit.timer("ready")
        settle()
        warns(missing.en, ["timerRetry"], ["start"])
    }
}
