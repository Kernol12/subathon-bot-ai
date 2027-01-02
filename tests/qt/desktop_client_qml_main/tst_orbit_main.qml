// SPDX-License-Identifier: GPL-3.0-or-later
// #1602, #1656, #1663: the look of the signed-in pages. Rows A-M are the examples table of the
// pull request. The window is the shipped one; every server answer is scripted and synthetic.
// Rows O, S, Q and H1-H12 stand in desktop_client_qml_timer/tst_orbit_timer.qml (#1905), shared helpers in OrbitCase.qml.
import QtQuick
import QtTest
import Subathon.Desktop

OrbitCase {
    id: suite
    name: "OrbitMain"

    readonly property string deadline: "The hard end has been reached. Before the first Start you can change it in the server file."
    readonly property string permission: "The server does not allow this account to start the timer. This app cannot change that."
    readonly property string firstCommand: "sudo cat /etc/subathon/server/server.json"

    // The guide's Loader stays "visible" when empty, so its 17 commands tell whether it shows.
    function guided() { return commands().length === 17 }

    function faceColor(dial) { return String(orbit.pixel(dial, dial.width / 2, dial.height * (1 - 0.7) / 2)) }

    function near(seen, tone) {
        const want = Qt.color(tone)
        return ["r", "g", "b"].every(part => Math.abs(seen[part] - want[part]) <= 8 / 255)
    }
    // The ring is drawn, in the colours of this look.
    function ringed(dial, colors) { tryVerify(() => near(ringPixel(dial, 140), colors.cyan), 5000, "ring in " + colors.cyan) }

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
        compare(texts(item("timerBeside")), ["Next milestone", "Milestone 2", "50%", "1500 of 2000 points, 500 to go",
                                             "Connections", "Twitch", "Connected", "StreamElements", "Not set up"])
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

    // #1675: after a command the first usable action takes the focus, unless it has gone elsewhere since.
    function test_C_focus_data() {
        return [{tag: "return", to: "timerResume"}, {tag: "moved", to: "languageChoice", language: "de", darkTheme: true},
                {tag: "away", to: "languageChoice"}]
    }

    function test_C_focus(row) {
        enter(Object.assign({timer: "running"}, row))
        press("timerPause")
        if (row.tag !== "return") {
            item(row.to).forceActiveFocus(Qt.TabFocusReason)
            verify(item(row.to).activeFocus)
        }
        compare([sent(), usable()], [["pause"], []])
        orbit.timer("hold")
        take(orbit.command("applied"))
        compare([sent(), usable()], [["pause"], []], "the read is still out")
        verify(row.tag === "return" ? !item(row.to).activeFocus : item(row.to).activeFocus, "nothing moves before the read")
        if (row.tag === "away") {
            suite.Window.window.requestActivate()
            tryVerify(() => !win.active)
        }
        orbit.timer("paused")
        settle()
        if (row.tag === "away") {
            verify(!win.active, "still inactive once the state is here")
            win.requestActivate()
            tryVerify(() => win.active)
        }
        compare([sent(), usable()], [["pause"], ["timerResume"]])
        verify(item(row.to).activeFocus, "the focus is on " + row.to)
        verify(orbit.inView(item(row.to)), "in view")
        verify(orbit.captureMain("timer-focus-" + row.tag), "picture")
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
    function test_H_services_data() { return serviceRows() }

    function test_H_services(row) {
        enter({capabilities: row.capabilities, page: "Connections", services: row.services})
        const panel = shown("providerPanel"), words = texts(panel)
        compare(words.filter((word, i) => words[i - 1] === "Connection"), row.health)
        compare(commands().length, row.guide ? 17 : 0)
        if (row.notice) {
            once(row.notice)
            legible(win.contentItem, row.notice)
            verify(!services().some(word => ["Connected", "Connecting", "Disconnected", "Unknown", "Setup required", "Not set up"].includes(word)))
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
        legible(shown("connectionSummary"), "Nicht eingerichtet")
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
        walk([...pages.map(page => "menu" + page), "signOut", "appearanceSystem", "appearanceLight", "appearanceDark", "formatChoice", "languageChoice",
              "openSetup", row.action])
        compare(names([row.action]), [row.name])
        go("Connections")
        walk(["languageChoice", firstCommand])
        go("Server")
        walk(["languageChoice", origin, "setupToggle", "consoleJump", "trialBits", "runTrial"])
        compare(names(["setupToggle", "consoleJump", "trialBits", "runTrial"]),
                ["Einrichtung ausblenden", "Konsolenanleitung anzeigen", "Bits", "Test starten"])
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

    // R. #1749: three states that only the models had rows for, in English Light and German Dark.
    readonly property var looks: [["en", false], ["de", true]]

    // R1. A first target of zero is still ahead of a score below it; it has no share to draw.
    function test_R1_zeroTarget() {
        const words = {en: ["Next milestone", "Milestone 1", "-1 of 0 points, 1 to go"],
                       de: ["Nächster Meilenstein", "Meilenstein 1", "-1 von 0 Punkten, noch 1"]}
        enter({progress: 7})
        for (const [language, darkTheme] of looks) {
            choose(language, darkTheme)
            compare(texts(shown("nextMilestone")), words[language])
            verify(!item("nextBar").visible, "no bar")
            frame("zero-target", null, language, darkTheme)
        }
    }

    // R2. A pause in the grace period keeps the caption that tells which time the digits show.
    function test_R2_pausedGrace() {
        const words = {en: ["Grace period", "0:02:00", "Paused"], de: ["Nachfrist", "0:02:00", "Pausiert"]}
        enter({timer: "paused-grace"})
        for (const [language, darkTheme] of looks) {
            choose(language, darkTheme)
            const dial = shown("timerDial"), found = labels(item("timerPanel"))
                .filter(label => ["Time left", "Restzeit", "Hauptzeit"].concat(words.en, words.de).includes(label.text))
            compare(found.map(label => label.text), words[language])
            scrollTo(dial)
            for (const label of found) {
                onFace(dial, label)
                compare(orbit.look(label), "", label.text)
            }
            frame("paused-grace", dial, language, darkTheme)
        }
    }

    // R3. Twitch alone is set up and nobody has read its state: unknown, and nothing looks good.
    function test_R3_unread() {
        const words = {en: ["Connections", "Twitch", "Unknown", "StreamElements", "Unknown"],
                       de: ["Verbindungen", "Twitch", "Unbekannt", "StreamElements", "Unbekannt"]}
        enter({services: ["address"]})
        for (const [language, darkTheme] of looks) {
            choose(language, darkTheme)
            const part = shown("timerServices")
            compare(texts(part), words[language])
            verify(orbit.inView(part))
            compare(orbit.pixels(part, (darkTheme ? dark : light).good), 0, "the good colour")
            frame("unread-service", null, language, darkTheme)
        }
        choose("en", false)
        go("Connections")
        compare(texts(shown("providerPanel")).slice(0, 7),
                ["Twitch", "Return address set", "Yes", "Broadcaster linked", "Unknown", "Connection", "Unknown"])
    }
}
