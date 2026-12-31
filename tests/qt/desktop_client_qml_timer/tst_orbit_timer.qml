// SPDX-License-Identifier: GPL-3.0-or-later
// The page Timer (#1665), the list of the milestones (#1667), the share of the maximum (#1666) and the
// warning before the Start (#1844): rows O, S, Q and H1-H13 are the examples tables of their pull requests.
// They stood in tst_orbit_main.qml until #1905; both files share OrbitCase.qml.
import QtQuick
import QtTest
import Subathon.Desktop
import "../desktop_client_qml_main"

OrbitCase {
    name: "OrbitTimer"
    // Where the rows before O left the counter in one file, so that every picture keeps its language and theme.
    turn: 2

    // O. #1665: beside the dial stand the next milestone and the two services, from the same reads as
    // their pages. A missing value is never an old one.
    function beside() { return ["nextMilestone", "timerServices"].map(name => texts(shown(name))) }

    function test_O1_next_data() {
        const unknown = (tag, progress) => ({tag, progress, en: ["Unknown"], de: ["Unbekannt"]})
        return [
            {tag: "before-first", progress: 1, place: 0.25, en: ["Milestone 1", "25%", "250 of 1000 points, 750 to go"], de: ["Meilenstein 1", "25%", "250 von 1000 Punkten, noch 750"]},
            {tag: "between", progress: 2, place: 0.5, en: ["Milestone 2", "50%", "1500 of 2000 points, 500 to go"], de: ["Meilenstein 2", "50%", "1500 von 2000 Punkten, noch 500"]},
            {tag: "all-completed", progress: 3, en: ["All targets completed"], de: ["Alle Ziele erreicht"]},
            {tag: "deficit", progress: 4, place: 0, en: ["Milestone 2", "0%", "800 of 2000 points, 1200 to go"], de: ["Meilenstein 2", "0%", "800 von 2000 Punkten, noch 1200"]},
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

    function test_O2_services_data() { return serviceRows().filter(row => row.tag !== "absent") }

    function test_O2_services(row) {
        const german = {"Connected": "Verbunden", "Connecting": "Verbindung wird hergestellt", "Disconnected": "Nicht verbunden",
                        "Not set up": "Nicht eingerichtet", "Unknown": "Unbekannt"}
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

    // #1749: what the two cards show beside their words: the bar, and anything in the good colour.
    function signs() {
        const services = shown("timerServices")
        verify(orbit.inView(services))
        return [item("nextBar").visible, orbit.pixels(services, light.good) > 0]
    }

    // O5. A refused read takes its own card's value at once, and only that.
    function test_O5_refused() {
        enter()
        const next = ["Next milestone", "Milestone 2", "50%", "1500 of 2000 points, 500 to go"]
        const facts = (twitch, elements) => ["Connections", "Twitch", twitch, "StreamElements", elements]
        compare(beside(), [next, facts("Connected", "Not set up")])
        compare(signs(), [true, true])
        tell({progress: 503})
        compare(beside(), [["Next milestone", "Unknown"], facts("Connected", "Not set up")])
        compare(signs(), [false, true], "no bar")
        verify(orbit.captureMain("refused-next"), "picture")
        tell({progress: 2})
        tell({services: ["403"]})
        compare(beside(), [next, facts("Unknown", "Unknown")])
        compare(signs(), [true, false], "no good colour")
        verify(orbit.captureMain("refused-services"), "picture")
        tell({progress: 4, services: ["connecting", "disconnected"]})
        compare(beside(), [["Next milestone", "Milestone 2", "0%", "800 of 2000 points, 1200 to go"], facts("Connecting", "Disconnected")])
        compare(signs(), [true, false])
    }

    // O6. After a loss the last values stay for three seconds, under the word that the connection is gone.
    function test_O6_loss() {
        enter({timer: "running"})
        const page = shown("timerPage"), before = beside()
        compare(signs(), [true, true])
        const unknown = [["Next milestone", "Unknown"], ["Connections", "Twitch", "Unknown", "StreamElements", "Unknown"]]
        orbit.loseServer()
        settle()
        compare(beside(), before)
        compare(signs(), [true, true])
        verify(!texts(page).includes("Disconnected") && texts().includes("Disconnected"), "said at the top")
        pill("retry")
        // One deadline for the three facts, as in I_loss.
        const end = Date.now() + 5000
        const rest = () => { const left = end - Date.now(); verify(left > 0, "five seconds are over"); return left }
        tryVerify(() => JSON.stringify(beside()) === JSON.stringify(unknown), rest(), "both unknown")
        tryVerify(() => !texts(page).some(text => /[\d%]|^Connected$/.test(text)), rest(), "no old value")
        compare(signs(), [false, false], "neither is left")
        frame("beside-lost", null)
        orbit.timer("hold")
        now = {setup: null, progress: null, services: null}
        orbit.serve(everything)
        orbit.nextAttempt()
        settle()
        compare(beside(), unknown, "nothing before the first answers")
        compare(signs(), [false, false])
        tell({setup: 1, progress: 4, services: ["disconnected", "connected"]})
        compare(beside(), [["Next milestone", "Milestone 2", "0%", "800 of 2000 points, 1200 to go"],
                           ["Connections", "Twitch", "Disconnected", "StreamElements", "Connected"]])
        compare(signs(), [true, true])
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
            all.push(i < reached ? "Reached" : i > reached ? "Later" : "Next", (i + 1) + "000", "Milestone " + (i + 1))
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
    function test_S1_states_data() {
        const next = {en: ["Targets", "Reached", "1000", "Milestone 1", "Next", "2000", "Milestone 2"],
                      de: ["Ziele", "Erreicht", "1000", "Meilenstein 1", "Als Nächstes", "2000", "Meilenstein 2"]}
        return [
            {tag: "before-first", progress: 1, en: ["Targets", "Next", "1000", "Milestone 1", "Later", "2000", "Milestone 2"],
             de: ["Ziele", "Als Nächstes", "1000", "Meilenstein 1", "Später", "2000", "Meilenstein 2"]},
            {tag: "between", progress: 2, en: next.en, de: next.de},
            {tag: "all-reached", progress: 3, en: ["Targets", "Reached", "1000", "Milestone 1", "Reached", "2000", "Milestone 2"],
             de: ["Ziele", "Erreicht", "1000", "Meilenstein 1", "Erreicht", "2000", "Meilenstein 2"]},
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
        return [{tag: "en", list: "Targets", lines: ["Reached: 1000, Milestone 1", "Next: 2000, Milestone 2"]},
                {tag: "de", list: "Ziele", lines: ["Erreicht: 1000, Meilenstein 1", "Als Nächstes: 2000, Meilenstein 2"]}]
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
            compare(labels(line).map(label => label.Accessible.ignored), [true, true, true], "not read twice")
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

    // N. #1794: every milestone has its name and, where the server knows it, the time it was reached. The local
    // zone is 5:45 hours ahead of UTC. Texts and rows are the table of the pull request.
    readonly property var words: ({
        en: {list: "Targets", reached: "Reached", next: "Next", later: "Later", numbered: "Milestone ", epoch: "1 January 1970, 05:45",
             title: "Milestones", between: "Between targets", all: "All targets completed", none: "No targets", target: "Next target",
             score: "Score", completed: "Completed", last: "Last target reached", left: "Points to go",
             notice: "Editing and actions are unavailable.", upcoming: "Next milestone", way: "1500 of 2000 points, 500 to go", unknown: "Unknown",
             lost: "Milestone progress unavailable.", denied: "Access to milestone progress denied."},
        de: {list: "Ziele", reached: "Erreicht", next: "Als Nächstes", later: "Später", numbered: "Meilenstein ", epoch: "1. Januar 1970, 05:45",
             title: "Meilensteine", between: "Zwischen zwei Zielen", all: "Alle Ziele erreicht", none: "Keine Ziele", target: "Nächstes Ziel",
             score: "Punktestand", completed: "Erreicht", last: "Zuletzt erreichtes Ziel", left: "Noch benötigte Punkte",
             notice: "Bearbeitung und Aktionen sind nicht verfügbar.", upcoming: "Nächster Meilenstein", way: "1500 von 2000 Punkten, noch 500", unknown: "Unbekannt",
             lost: "Meilensteinfortschritt nicht verfügbar.", denied: "Zugriff auf den Meilensteinfortschritt verweigert."}})
    readonly property var karaoke: w => [[w.reached, "1000", "Karaoke <3", w.epoch], [w.next, "2000", w.numbered + 2]]

    function enterDetails(options = {}) {
        enter(Object.assign({capabilities: everything.concat("api.milestone-details.v1"), page: "Milestones", progress: null}, options))
        orbit.timeZone(false)
    }
    // Every text that says exactly this is plain, and a screen reader gets it whole where `spoken`.
    function plain(root, text, spoken = true) {
        const found = labels(root).filter(label => label.text === text)
        verify(found.length > 0, text)
        for (const label of found)
            compare([label.textFormat, spoken ? orbit.nameOf(label) : text], [Text.PlainText, text])
    }
    // All that both pages say in one language. A line is its mark, its amount, its name and its time if known.
    function says(language, lines, score = "1500", way = words[language].way, darkTheme = false) {
        choose(language, darkTheme)
        const w = words[language], reached = lines.filter(line => line[0] === w.reached), next = lines[reached.length], last = reached[reached.length - 1]
        compare(hidden("milestoneList") ? [] : listed(), lines.length ? [w.list].concat(...lines) : [])
        lines.forEach((line, i) => {
            compare(orbit.nameOf(item("milestoneTarget" + i)), line[0] + ": " + line.slice(1).join(", "))
            plain(item("milestoneTarget" + i), line[2], false)
        })
        const state = next ? w.between : last ? w.all : w.none, card = shown("milestonePanel")
        compare(texts(card), [w.title, state].concat(next ? [w.target, next[1], next[2], "50%"] : [],
            [w.score, score, w.completed, reached.length + "/" + lines.length], last ? [w.last].concat(last.slice(1)) : [],
            next ? [w.left, "500"] : [], w.notice))
        for (const line of [next, last].filter(line => line))
            line.slice(2).forEach(text => plain(card, text))
        verify(hidden("milestoneBar") === !next, "bar")
        go("Timer")
        compare(texts(shown("nextMilestone")), [w.upcoming].concat(next ? [next[2], "50%", way] : [state]))
        if (next)
            plain(item("nextMilestone"), next[2])
        verify(hidden("nextBar") === !next, "bar beside the dial")
        go("Milestones")
    }
    function bothSay(lines, score) {
        for (const language of ["en", "de"])
            says(language, lines(words[language]), score)
    }

    function test_N7_details() {
        enterDetails()
        tell({progress: 200})
        const reads = orbit.reads()
        compare(listed(), ["Targets", "Reached", "1000", "Karaoke <3", "1 January 1970, 05:45", "Next", "2000", "Milestone 2"])
        choose("de", false)
        compare(listed(), ["Ziele", "Erreicht", "1000", "Karaoke <3", "1. Januar 1970, 05:45", "Als Nächstes", "2000", "Meilenstein 2"])
        compare(orbit.reads(), reads, "another language asks for nothing")
        compare(orbit.nameOf(item("milestoneTarget0")), "Erreicht: 1000, Karaoke <3, 1. Januar 1970, 05:45")
        bothSay(karaoke)
    }

    // N8. A name is never markup or a placeholder, and an unknown time leaves nothing behind.
    function test_N8_literal() {
        const literal = "<b>{score}</b> & 猫"
        enterDetails()
        tell({progress: 201})
        bothSay(w => [[w.reached, "1000", "Karaoke <3"], [w.next, "2000", literal]])
        tell({progress: 202})
        bothSay(w => [[w.reached, "1000", "Karaoke <3"], [w.reached, "2000", literal]], "2000")
        tell({progress: 5})
        bothSay(w => [], "500")
    }

    // N9. The epoch is a time like any other; one beyond the calendar is left out.
    function test_N9_crossing() {
        enterDetails()
        tell({progress: 203})
        bothSay(w => [[w.reached, "1000", "Karaoke <3", w.epoch], [w.next, "2000", "Dance"]])
        tabIn("milestoneTarget1")
        const line = win.activeFocusItem
        tell({progress: 204})
        verify(win.activeFocusItem === line && item("milestoneTarget1") === line, "the same line has the focus")
        bothSay(w => [[w.reached, "1000", "Karaoke <3", w.epoch], [w.reached, "2000", "Dance", w.epoch]], "2000")
        tell({progress: 205})
        bothSay(w => [[w.reached, "1000", "Karaoke <3"], [w.reached, "2000", "Dance"]], "2000")
    }

    // N10. One millisecond before the local midnight, and a name of 160 bytes with marks that nobody sees.
    function test_N10_marks() {
        enterDetails()
        tell({progress: 206})
        bothSay(w => [[w.reached, "1000", "Karaoke <3", w === words.en ? "31 December 1969, 23:59" : "31. Dezember 1969, 23:59"],
                      [w.next, "2000", "\uFEFF \u200F" + "é".repeat(76) + " "]])
    }

    // N11. The longest names of all 64 targets, each drawn whole in its own line.
    function test_N11_longest_data() {
        return test_O7_fit_data().filter(row => (row.language === "en") === ((row.width === 940) !== row.darkTheme))
    }

    function test_N11_longest(row) {
        const w = words[row.language], name = "W".repeat(160), picture = part => frame("names-" + part, null, row.language, row.darkTheme)
        enterDetails({width: row.width, height: row.height, language: row.language, darkTheme: row.darkTheme})
        tell({progress: 208})
        const mark = i => i < 40 ? w.reached : i > 40 ? w.later : w.next
        says(row.language, Array.from({length: 64}, (none, i) => [mark(i), (i + 1) + "000", name].concat(i < 40 ? w.epoch : [])), "40500",
             row.language === "en" ? "40500 of 41000 points, 500 to go" : "40500 von 41000 Punkten, noch 500", row.darkTheme)
        picture("top")
        for (let i = 0; i < 64; ++i) {
            const line = item("milestoneTarget" + i), parts = labels(line).slice(1)
            scrollTo(line, 60)
            let end = 0
            for (const part of parts) {
                const top = part.mapToItem(line, 0, 0).y
                verify(top >= end && part.contentHeight <= part.height, "below the text before it: " + i)
                end = top + part.height
                compare(orbit.look(part), "", "line " + i)
            }
            verify(end <= line.height, "inside its line: " + i)
        }
        readAll("Milestones")
        tabIn("milestoneTarget40")
        inWindow(win.activeFocusItem, "next")
        picture("focus")
        for (const [key, last] of [[Qt.Key_End, "milestoneTarget63"], [Qt.Key_Home, "milestoneTarget0"]]) {
            keyClick(key)
            settle()
            compare(win.activeFocusItem.objectName, last)
            inWindow(win.activeFocusItem, "after the key")
            verify(marked(win.activeFocusItem), "focus mark: " + last)
        }
        readAll("Timer")
        view().contentY = 0
        picture("timer")
    }

    // N12. A refused read takes the names and the times too, and the next good one brings them back.
    function test_N12_refused() {
        const without = status => {
            for (const language of ["en", "de"]) {
                const w = words[language]
                choose(language, false)
                verify(hidden("milestoneList"), "no list")
                compare(texts(shown("milestonePanel")), [w.title, w[status], w.notice])
                go("Timer")
                compare(texts(shown("nextMilestone")), [w.upcoming, w.unknown])
                go("Milestones")
            }
        }
        enterDetails()
        tell({progress: 200})
        bothSay(karaoke)
        tell({progress: 503})
        without("lost")
        tell({progress: 200})
        bothSay(karaoke)
        tell({progress: 207})
        without("denied")
        orbit.expireSession()
        settle()
        verify(hidden("milestonePage", "milestoneList", "milestonePanel", "nextMilestone"), "signed out")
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
    readonly property var missing: ({en: "You can also link Twitch after Start. Until then, no subs, gifts or Bits count, and on some servers no tips either.",
                                     de: "Twitch ist auch nach dem Start verknüpfbar. Bis dahin zählen keine Subs, Geschenkabos und Bits, je nach Server auch keine Tips."})
    // What stood there until #1924. It must not come back.
    readonly property var former: ["Link Twitch before you start. If you start now, the subathon can run without Twitch until it ends.",
                                   "Verknüpfen Sie Twitch vor dem Start. Sonst kann der Subathon bis zum Ende ohne Twitch laufen."]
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
        const all = Object.values(missing).concat(Object.values(renew), former)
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
        win.width = 1300
        win.height = 800
        for (const page of ["Timer", "Connections"]) {
            go(page)
            compare(orbit.look(item(hintOn[page])), "", "wide " + page)
            frame("twitch-missing-" + page.toLowerCase(), null, row.language, row.darkTheme)
        }
        win.width = 940
        win.height = 600
        tryVerify(() => win.contentItem.width === 940 && win.contentItem.height === 600)
        settle()
        compare([win.width, win.height], [940, 600], "small again")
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

    // H12. #1905: without the reads of the timer and the setup, only the time settings say that the event is ahead.
    function test_H12_time_only_data() { return [{tag: "editable"}, {tag: "locked"}] }
    function test_H12_time_only(row) {
        enterTwitch({capabilities: without("api.timer-lifecycle.v1", "api.setup-status.v1").concat("api.twitch-setup.v1", "api.setup-time.v1"),
                     page: "Connections"})
        orbit.time("G")
        verify(cardSays(unlinked))
        warned("Connections", missing.en)
        if (row.tag === "locked") {
            orbit.time("G locked")
            go("TimeSettings")
            tryVerify(() => texts().includes("The timer has started. These settings are fixed."))
            go("Connections")
            verify(cardSays(unlinked))
            warned("Connections", "")
        }
        compare([hidden("menuTimer", "timerPage"), usable(), sent()], [true, [], []])
    }

    // H13. #1924: Twitch is linked while the event runs. The link, the state of both connections and their gaps
    // come from separate reads, and no text says that Twitch joined.
    function test_H13_live_data() { return [{tag: "en-light", language: "en", darkTheme: false}, {tag: "de-dark", language: "de", darkTheme: true}] }
    function test_H13_live(row) {
        const say = (en, de) => row.language === "de" ? de : en
        const unlinkedHere = say("No channel linked.", "Kein Kanal verknüpft.")
        const both = health => {
            warns("", ["timerPause"])
            const lines = ["Twitch", health, "StreamElements", health]
            compare(services(), [say("Services", "Dienste")].concat(lines))
            go("Timer")
            compare(texts(shown("timerServices")), [say("Connections", "Verbindungen")].concat(lines))
            go("Connections")
        }
        // The whole card once linked, and all that stands between the title of the services and text C: an
        // extra text such as "Twitch joined" fails here. One text, C, stands before the note.
        const unknown = say("Unknown", "Unbekannt"), yes = say("Yes", "Ja"), can = say("Supported", "Unterstützt"), cannot = say("Unsupported", "Nicht unterstützt")
        const linkedCard = ["Twitch"].concat(say(["A Twitch application is set up.", "Broadcaster linked", "Stored Twitch login", "example_login", "Return address"],
                                                 ["Eine Twitch-Anwendung ist eingerichtet.", "Kanal verknüpft", "Gespeicherter Twitch-Anmeldename", "example_login", "Rücksprungadresse"]),
                                             "https://timer.example/twitch", say(["Copy", "Change application", "Link Twitch"], ["Kopieren", "Anwendung ändern", "Twitch verknüpfen"]))
        const features = say(["History", "Gap replay", "Refunds", "Application registration", "API key setup", "Webhook setup", "Browser link", "Public client setup", "Send chat"],
                             ["Verlauf", "Nachlieferung fehlender Ereignisse", "Rückerstattungen", "Anwendungsregistrierung", "Einrichtung per API-Schlüssel", "Webhook-Einrichtung",
                              "Verknüpfung im Browser", "Einrichtung eines öffentlichen Clients", "Chatnachrichten senden"])
        const service = (name, link, health, grants, support, coverage) =>
            [name, name === "Twitch" ? say("Return address set", "Rücksprungadresse vorhanden") : say("Configured", "Konfiguriert"), yes, link, yes, say("Connection", "Verbindung"), health, say("Missing permissions", "Fehlende Berechtigungen"), grants]
                .concat(...features.map((feature, i) => [feature, support[i]]), coverage)
        const noGaps = say(["Coverage gaps", "Unknown", "Total gaps", "Unknown"], ["Erfassungslücken", "Unbekannt", "Lücken insgesamt", "Unbekannt"])
        const stands = (health, twitch, elements) => {
            compare(texts(shown("twitchPanel")), linkedCard, "card")
            const status = service("Twitch", say("Broadcaster linked", "Kanal verknüpft"), health, say("None missing", "Keine fehlen"),
                                   [unknown, cannot, unknown, can, unknown, unknown, can, cannot, unknown], twitch)
                .concat(service("StreamElements", say("Token stored", "Token gespeichert"), health, unknown, Array(9).fill(unknown), elements))
            const all = texts(shown("providerPanel"))
            compare(all.slice(0, status.length), status, "status")
            compare(all[status.length + 1], say("StreamElements is optional. This server does not offer its setup here.",
                                                "StreamElements ist optional. Dieser Server bietet die Einrichtung hier nicht an."), "one text before the note")
        }
        enterTwitch(Object.assign({capabilities: ["api.login.v1", "api.timer-lifecycle.v1", "api.twitch-setup.v1", "api.provider-status.v1"],
                                   timer: "running", services: null, twitch: "ready 8 start done try own", page: "Connections"}, row))
        verify(cardSays(unlinkedHere))
        compare(texts(shown("twitchPanel")).slice(0, 4), ["Twitch"].concat(say(["A Twitch application is set up.", "No channel linked.", "Return address"],
                                                                               ["Eine Twitch-Anwendung ist eingerichtet.", "Kein Kanal verknüpft.", "Rücksprungadresse"])))
        press("twitchPaste")
        item("twitchAddress").text = "https://timer.example/twitch?code=example&state=example"
        holdTwitch()
        press("twitchFinish")
        take(orbit.twitchAnswer("accepted 9"))
        verify(cardSays(unlinkedHere), "accepted is not linked")
        warns("", ["timerPause"])
        tell({twitch: "ready 9 complete done with linked - example_login", services: ["live", "unknown"]})
        verify(cardSays(say("Broadcaster linked", "Kanal verknüpft")) && !cardSays(unlinkedHere))
        compare(shown("twitchLoginValue").text, "example_login")
        both(say("Unknown", "Unbekannt"))
        stands(unknown, noGaps, noGaps)
        tell({services: ["live", "connecting"]})
        both(say("Connecting", "Verbindung wird hergestellt"))
        stands(say("Connecting", "Verbindung wird hergestellt"), noGaps, noGaps)
        tell({services: ["live", "connected"]})
        both(say("Connected", "Verbunden"))
        compare([orbit.twitchLinks(), orbit.twitchOpened()], [["finish 8"], 0])

        const facts = texts(shown("providerPanel")), elements = facts.indexOf("StreamElements")
        const gaps = say(["Coverage gaps", "None", "Total gaps", "0"], ["Erfassungslücken", "Keine", "Lücken insgesamt", "0"])
        const lost = say(["Coverage gaps", "Unrecoverable", "Total gaps", "1", "Restart", "Closed", "Start (UTC ms)", "Unknown", "End (UTC ms)", "1000"],
                         ["Erfassungslücken", "Nicht wiederherstellbar", "Lücken insgesamt", "1", "Neustart", "Geschlossen", "Beginn (UTC in ms)", "Unbekannt", "Ende (UTC in ms)", "1000"])
        const from = facts.indexOf(lost[0], elements)
        compare(facts.slice(facts.indexOf(gaps[0]), elements), gaps, "Twitch")
        compare(facts.slice(from, from + lost.length), lost, "StreamElements")
        stands(say("Connected", "Verbunden"), gaps, lost)
        const coverage = say("Linked does not mean connected. Twitch support can count only once Twitch is connected. If Twitch joins a running subathon, StreamElements can reconnect once, and a tip sent in that moment may not count. Reconnecting does not restore missed events. This list shows up to 16 recent gaps. Some losses have no interval. Restarting the server clears earlier entries. Linking Twitch can clear them too.",
                             "Verknüpft heißt noch nicht verbunden. Unterstützung über Twitch zählt frühestens ab der Verbindung. Kommt Twitch zu einem laufenden Subathon hinzu, kann sich StreamElements einmal neu verbinden, und ein Tip in diesem Moment zählt möglicherweise nicht. Eine erneute Verbindung stellt verpasste Ereignisse nicht wieder her. Diese Liste zeigt bis zu 16 der letzten Lücken. Für manche Verluste gibt es kein Zeitintervall. Ein Serverneustart löscht frühere Einträge. Auch eine Verknüpfung mit Twitch kann sie löschen.")
        compare(facts[from + lost.length], coverage)
        compare(facts.filter(text => text === coverage).length, 1, "once")
        for (const [width, height] of [[940, 600], [1300, 800]]) {
            win.width = width
            win.height = height
            legible(shown("providerPanel"), coverage)
            frame("live-coverage", null, row.language, row.darkTheme)
        }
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

    // AU. #1515: before the first Start the page Milestones shows the saved milestones, after it the progress.
    // The server's answers are targetsReply() and startedDetails().
    readonly property var saved: ({
        en: Object.assign({before: "Progress appears after the first Start.", locked: "The timer has started. These settings are fixed.",
                           server: "On the server", points: "Points", edits: ["Edit milestone", "Remove milestone", "Add milestone"], draft: "Your edits", name: "Name",
                           enter: "Enter a positive number with up to six decimal places and without thousands separators. Use a dot or comma.", wrong: "Invalid value.",
                           visible: "The name is visible on stream. Leave it blank for no name. Use one line of up to 160 UTF-8 bytes. Spaces alone are not enough.",
                           check: "Check your rules before saving. Removing this milestone leaves any rules that refer to it unchanged.", ends: ["Save", "Discard edits"], done: "Changes saved.",
                           source: "Before the first Start, edit milestones on the Milestones page. Saved milestones override the server file.",
                           file: "The console steps explain how to edit the time settings in the file."}, words.en),
        de: Object.assign({before: "Der Fortschritt erscheint nach dem ersten Start.", locked: "Der Timer wurde gestartet. Diese Einstellungen stehen fest.",
                           server: "Auf dem Server", points: "Punkte", edits: ["Meilenstein bearbeiten", "Meilenstein entfernen", "Meilenstein hinzufügen"], draft: "Ihre Eingaben", name: "Name",
                           enter: "Geben Sie eine positive Zahl mit bis zu sechs Nachkommastellen und ohne Tausendertrennzeichen ein. Punkt oder Komma ist möglich.", wrong: "Ungültiger Wert.",
                           visible: "Der Name ist im Stream sichtbar. Lassen Sie das Feld für einen Meilenstein ohne Namen leer. Verwenden Sie eine Zeile mit höchstens 160 UTF-8-Bytes und nicht nur Leerzeichen.",
                           check: "Prüfen Sie vor dem Speichern Ihre Regeln. Wenn Sie diesen Meilenstein entfernen, bleiben alle Regeln unverändert, die sich darauf beziehen.", ends: ["Speichern", "Eingaben verwerfen"], done: "Änderungen gespeichert.",
                           source: "Bearbeiten Sie Meilensteine vor dem ersten Start auf der Seite „Meilensteine“. Gespeicherte Meilensteine haben Vorrang vor der Serverdatei.",
                           file: "Die Konsolenanleitung erklärt, wie Sie die Datei für Zeiten ändern."}, words.de)})
    readonly property var edits: ["milestoneEdit", "milestoneRemove", "milestoneAdd"]
    readonly property string secondPoints: "250" + Qt.locale().decimalPoint + "5"

    function enterTargets(more = []) {
        enter({capabilities: everything.concat("api.setup-milestones.v1", more), timer: "ready", setup: 0, progress: 503, page: "Milestones"})
        verify(orbit.targetsPending(), "the page reads the saved milestones")
        orbit.targets("G")
        settle()
    }
    // Everything on the page that takes the focus.
    function stops(root = view().contentItem) {
        return !root.visible ? [] : Array.from(root.children).reduce((found, child) => found.concat(stops(child)),
            root.activeFocusOnTab || root instanceof TextInput ? [root.objectName] : [])
    }
    // The page with the saved milestones while this one is chosen, under this word on their state. Before the
    // Start they can be edited.
    function savedPage(w, chosen, state = w.before) {
        const second = w.numbered + 2, lines = [0, 1].map(i => shown("savedTarget" + i))
        compare(texts(shown("targetsPage")), [state, w.list, "100", "First", secondPoints, second, w.server].concat(
            chosen ? [second, w.points, secondPoints] : ["First", w.points, "100"], state === w.before ? w.edits : w.notice))
        compare(lines.map(line => orbit.nameOf(line)), ["100, First", secondPoints + ", " + second])
        compare(lines.map(line => orbit.selectedOf(line)), [!chosen, !!chosen])
        compare([orbit.nameOf(shown("savedTargets")), orbit.roleOf(item("savedTargets")), orbit.roleOf(lines[0])], [w.list, Accessible.List, Accessible.ListItem])
        verify(labels(item("targetsPage")).filter(label => label.text === "First").every(label => label.textFormat === Text.PlainText))
        compare([hidden("milestonePage"), stops()], [true, ["savedTarget" + chosen].concat(state === w.before ? edits : [])])
    }
    // Pictures in both languages and themes, which leave the turn of the others as it was.
    function pictures(name, check) {
        for (const [language, darkTheme] of [["en", false], ["en", true], ["de", false], ["de", true]]) {
            choose(language, darkTheme)
            check(saved[language])
            readAll("Milestones")
            view().contentY = 0
            frame(name, null, language, darkTheme)
            --turn
        }
        choose("en", false)
    }

    function test_AU1_before() {
        enterTargets()
        pictures("targets-first", w => savedPage(w, 0))
        tabIn("savedTarget0")
        for (const [key, chosen] of [[0, 0], [Qt.Key_Down, 1], [Qt.Key_Down, 1], [Qt.Key_Home, 0], [Qt.Key_Up, 0], [Qt.Key_End, 1],
                [Qt.Key_Space, 1], [Qt.Key_Return, 1], [Qt.Key_Up, 0], [Qt.Key_End, 1], [Qt.Key_Tab, -1], [Qt.Key_Backtab, 1]]) {
            if (key)
                keyClick(key, key === Qt.Key_Backtab ? Qt.ShiftModifier : Qt.NoModifier)
            settle()
            compare(win.activeFocusItem.objectName, chosen < 0 ? "milestoneEdit" : "savedTarget" + chosen)
            inWindow(win.activeFocusItem, "after the key")
            verify(marked(win.activeFocusItem), "focus mark")
            savedPage(saved.en, Math.abs(chosen))
        }
        pictures("targets-second", w => savedPage(w, 1))
        click("savedTarget0")
        compare(win.activeFocusItem.objectName, "savedTarget0")
        savedPage(saved.en, 0)
        orbit.targets("none")
        tryVerify(() => hidden("savedTargets"), 5000, "the next read")
        settle()
        pictures("targets-none", w => {
            compare(texts(shown("targetsPage")), [w.before, w.server, w.none, w.edits[2]])
            const page = at(item("targetsPage")), own = at(card(labels(item("targetsPage")).find(label => label.text === w.none)))
            compare([own.x, own.right, stops()], [page.x, page.right, ["milestoneAdd"]], "the whole width")
        })
    }

    function test_AU2_started() {
        enterTargets("api.milestone-details.v1")
        savedPage(saved.en, 0)
        orbit.timer("running")
        orbit.targets("G locked")
        tryVerify(() => orbit.targetsGiven("G locked") > 0, 5000, "the settings after the Start")
        tell({setup: 1, progress: 209})
        tryVerify(() => !hidden("milestoneList"), 5000, "the progress")
        settle()
        pictures("targets-started", w => {
            compare(listed(), [w.list, w.next, "100", "First", w.later, secondPoints, w.numbered + 2])
            const all = texts(view().contentItem)
            compare([w.locked, w.notice, w.before].map(text => all.filter(other => other === text).length), [1, 1, 0])
            compare([shown("milestoneBar").position, hidden("savedTargets"), stops()], [0, true, ["milestoneTarget0"]], "nothing to edit")
        })
        // Without a present progress the settings can still be read, but they stay fixed.
        const given = orbit.targetsGiven("G")
        orbit.targets("G")
        tryVerify(() => orbit.targetsGiven("G") > given, 5000, "the later editable settings")
        tell({progress: 503})
        tryVerify(() => !hidden("savedTargets"), 5000, "the settings")
        savedPage(saved.en, 0, saved.en.locked)
    }

    // BU. #1515: one milestone is edited or removed. The page while First is chosen, with these last texts.
    function draftPage(w, ...rest) {
        compare(texts(shown("targetsPage")), [w.before, w.list, "100", "First", secondPoints, w.numbered + 2, w.server, "First", w.points, "100", w.draft, ...rest, ...w.ends])
    }
    function focused(name) { compare(win.activeFocusItem.objectName, name) }

    function test_BU1_rename() {
        enterTargets()
        tabIn("savedTarget0")
        keyClick(Qt.Key_Tab)
        keyClick(Qt.Key_Space)
        settle()
        focused("milestonePoints")
        const name = shown("milestoneName"), inputs = () => [item("milestonePoints").text, name.text]
        compare(inputs(), ["100", "First"])
        orbit.setByTool(name, "<b>A</b>")
        walk(["milestonePoints", "milestoneName", "milestoneSave", "milestoneDiscard"])
        pictures("targets-edit", w => {
            draftPage(w, w.points, w.enter, w.name, w.visible)
            compare(names(["milestonePoints", "milestoneName"]), [w.points, w.name])
        })
        press("milestoneSave")
        take(orbit.targetsSaveAnswer("false invalid_value name"))
        focused("milestoneName")
        pictures("targets-refused", w => {
            draftPage(w, w.points, w.enter, w.name, w.wrong, w.visible)
            compare([orbit.describe(name), inputs()], [w.wrong, ["100", "<b>A</b>"]])
        })
        press("milestoneDiscard")
        focused("savedTarget0")
        savedPage(saved.en, 0)
        compare(orbit.targetsSaves(), ["61 0 set 6d31 100000000 <b>A</b>"])

        // Another program renames the milestone while its name is cleared here.
        press("milestoneEdit")
        orbit.setByTool(name, "")
        go("Timer")
        orbit.targets("62 1 6d31 100000000 Other;6d32 250500000")
        go("Milestones")
        compare(texts(shown("targetsPage")), [saved.en.before, "Targets", "100", "Other", secondPoints, "Milestone 2", "On the server",
            "Settings changed. Compare before discarding your edits.", "Other", "Points", "100", "Your edits", "Points", "100", "Discard edits"])

        for (const time of [false, true]) {
            if (time) {
                orbit.close()
                enterTargets("api.setup-time.v1")
            }
            go("Server")
            for (const language of ["en", "de"]) {
                choose(language, false)
                const all = texts(shown("guidedSetup"))
                compare([saved[language].source, saved[language].file].map(text => all.filter(other => other === text).length), [1, time ? 0 : 1])
                legible(item("guidedSetup"), saved[language].source)
            }
        }
    }

    function test_BU2_remove() {
        enterTargets("api.setup-rules.v1")
        choose("de", true)
        orbit.rules("milestone m1")
        go("Rules")
        const rule = texts(shown("rulesPanel")), w = saved.de
        compare([rule.includes("1. Alpha"), rule.includes("Meilenstein erreicht"), rule.includes("Meilenstein gleich „m1“")], [true, true, true])
        go("Milestones")
        click("milestoneRemove")
        focused("milestoneDiscard")
        pictures("targets-remove", w => draftPage(w, "First", w.points, "100", w.check))
        choose("de", true)
        click("milestoneSave")
        orbit.targets("62 1 6d32 250500000")
        take(orbit.targetsSaveAnswer("true 1 62"))
        compare(texts(shown("targetsPage")), [w.before, w.list, secondPoints, "Meilenstein 1", w.server, w.done, "Meilenstein 1", w.points, secondPoints, ...w.edits])
        focused("savedTarget0")
        compare([orbit.targetsSaves(), orbit.ruleSaves(), orbit.drafts()], [["61 0 remove 6d31"], [], []])

        go("Timer")
        orbit.targets("none")
        go("Milestones")
        press("milestoneAdd")
        focused("milestonePoints")
        press("milestoneDiscard")
        focused("milestoneAdd")
    }

    // Return in the points sends too, and the answer comes late.
    function test_BU3_return() {
        enterTargets()
        press("milestoneEdit")
        orbit.setByTool(shown("milestoneName"), "A")
        focused("milestonePoints")
        keyClick(Qt.Key_Return)
        settle()
        take(orbit.targetsSaveAnswer("false invalid_value name"))
        focused("milestoneName")
        compare(orbit.describe(item("milestoneName")), saved.en.wrong)

        // Who has gone elsewhere stays there, also when coming back.
        item("milestonePoints").forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Return)
        settle()
        go("Server")
        take(orbit.targetsSaveAnswer("false invalid_value name"))
        focused("menuServer")
        go("Milestones")
        focused("menuMilestones")
        compare([orbit.describe(shown("milestoneName")), orbit.targetsSaves().length], [saved.en.wrong, 2])
    }

    // U. #1600 part B: time that is added or removed by hand. The server's answers and what was sent stand in the
    // fake, which compares every request itself; a reason is never printed. The amounts follow S B03 and C03, H D03 and T01.
    readonly property var withCorrections: everything.concat("api.timer-adjustment.v1")
    readonly property var form: ({
        en: {duration: "Duration", format: "Enter H:MM, H:MM:SS or H:MM:SS.mmm.", zero: "Enter a duration greater than zero.", reason: "Reason (optional)",
             keeps: "The reason stays with the record.", tooLong: "Check the reason or shorten it.", add: "Add time", remove: "Remove time", wait: "Please wait…",
             ask: "Remove this time? The event can end. What if less is left?", cancel: "Cancel", stop: "Remove, stop at zero",
             carry: "Remove, keep the rest as time debt", debt: "New time repays a time debt first.", done: "Correction recorded.", requested: "Requested",
             change: "Change of the timer", repaid: "Time debt repaid", added: "Time debt added", limited: "Time limited by the cap", unapplied: "Not applied",
             conflict: "Not changed. The timer or its settings changed in the meantime. Check the timer and try again.", retry: "Retry",
             open: "No confirmation yet. Retry here and do not enter the change again. After you close the program, sign out or enter your password again, you can no longer retry. Then check the timer first: entering it again makes a new change."},
        de: {duration: "Dauer", format: "H:MM, H:MM:SS oder H:MM:SS.mmm eingeben.", zero: "Eine Dauer größer als null eingeben.", reason: "Begründung (optional)",
             keeps: "Die Begründung bleibt beim Eintrag gespeichert.", tooLong: "Prüfen oder kürzen Sie die Begründung.", add: "Zeit hinzufügen", remove: "Zeit abziehen", wait: "Bitte warten…",
             ask: "Diese Zeit abziehen? Das Event kann enden. Was, wenn weniger übrig ist?", cancel: "Abbrechen", stop: "Abziehen, bei null stoppen",
             carry: "Abziehen, Rest als Zeitschuld behalten", debt: "Neue Zeit tilgt zuerst die Zeitschuld.", done: "Korrektur gespeichert.", requested: "Angefordert",
             change: "Änderung am Timer", repaid: "Getilgte Zeitschuld", added: "Neue Zeitschuld", limited: "Zeit durch Höchstzeit begrenzt", unapplied: "Nicht angewendet",
             conflict: "Nicht geändert. Der Timer oder seine Einstellungen haben sich inzwischen geändert. Timer prüfen und erneut versuchen.", retry: "Erneut versuchen",
             open: "Noch keine Bestätigung. Hier erneut versuchen und die Änderung nicht noch einmal eingeben. Nach dem Schließen des Programms, dem Abmelden oder einer erneuten Passworteingabe ist der erneute Versuch nicht mehr möglich. Dann zuerst den Timer prüfen: Eine erneute Eingabe ist eine neue Änderung."}})
    readonly property string why: "ä & <b>x</b>"

    // The page with this main time, paused by hand, and the empty form.
    function enterCorrections(main, options = {}) {
        enter(Object.assign({capabilities: withCorrections, timer: "held " + main}, options))
        formReady()
    }
    function formReady() {
        compare(usable(), ["timerResume"])
        shown("correctionDuration")
        verify(formEmpty(), "both entries are empty")
        formSays(w => [])
    }
    function fields() { return ["correctionDuration", "correctionReason"].map(item) }
    function formEmpty() { return fields().every(field => field.text === "" && !field.canUndo && !field.canRedo) }
    function fill(duration, reason = "") { [duration, reason].forEach((text, i) => orbit.setByTool(fields()[i], text)) }
    function filled(duration, reason = "") { return fields()[0].text === duration && fields()[1].text === reason }
    // All that the form says in both languages, this below its two buttons and this instead of Remove time.
    function formSays(more, second = "remove") {
        for (const [language, w] of Object.entries(form)) {
            choose(language, false)
            compare(texts(shown("timerCorrection")), [w.duration, w.format, w.reason, w.keeps, w.add, w[second]].concat(more(w)))
        }
        choose("en", false)
    }
    function receipt(w, requested, main, ...more) { return [w.done, w.requested, requested, w.change, main, ...more] }
    // Dots in the amounts, whatever the machine writes. Its own format is back afterwards.
    function withDots(run) {
        orbit.fixLocale(true)
        try { run() } finally { orbit.fixLocale(false) }
    }
    // Contrast and width in both languages and themes, and a picture of each at both sizes when they are wanted.
    // Without a subject the page stands at its top.
    function shoot(name, subject = item("timerCorrection")) {
        const sizes = orbit.picturing() ? [[1300, 800], [940, 600]] : [[win.width, win.height]]
        for (const [width, height] of sizes) {
            win.width = width
            win.height = height
            tryVerify(() => win.contentItem.width === width && win.contentItem.height === height)
            settle()
            if (!subject)
                view().contentY = 0
            for (const [language, darkTheme] of [["en", false], ["en", true], ["de", false], ["de", true]]) {
                frame("correction-" + name, subject, language, darkTheme)
                --turn
            }
            verify(subject || view().contentY === 0, "still at the top")
        }
    }

    function test_U1_older() {
        for (const more of [[], ["api.timer-editorial.v1", "api.timer-adjustment.v10"]]) {
            enter({capabilities: everything.concat(more), timer: "running"})
            const alone = action => {
                compare([usable(), stops(item("timerPanel"))], [[action], ["timerStart", "timerPause", "timerResume"]])
                verify(hidden("timerCorrection", "correctionDuration", "correctionAdd", "correctionRemove", "correctionRetry"), "no correction")
                const words = w => [w.duration, w.reason, w.keeps, w.add, w.remove, w.retry, w.open]
                compare(texts(shown("timerPage")).filter(text => words(form.en).concat(words(form.de)).includes(text)), [])
            }
            alone("timerPause")
            press("timerPause")
            orbit.timer("paused")
            take(orbit.command("applied"))
            alone("timerResume")
            compare(sent(), ["pause"])
            shoot(more.length ? "newer-offer" : "no-offer", item("timerPanel"))
            orbit.close()
        }
    }

    function test_U2_entries() {
        enterCorrections("60100")
        const [duration, reason] = fields(), controls = ["correctionDuration", "correctionReason", "correctionAdd", "correctionRemove"]
        for (const [language, w] of Object.entries(form)) {
            choose(language, false)
            walk(["timerResume"].concat(controls))
            compare(names(controls), [w.duration, w.reason, w.add, w.remove])
            compare([orbit.nameOf(shown("correctionNotice")), orbit.describe(duration), orbit.describe(reason)], [w.keeps, "", ""])
        }
        choose("en", false)
        shoot("first-view", null)
        shoot("blank")
        for (const [spoken, text, words, id, field, other] of [["en", "0:00", "", "zero", duration, reason], ["de", "0:01", "ä".repeat(128) + "x", "tooLong", reason, duration]]) {
            for (const opener of ["correctionAdd", "correctionRemove"]) {
                choose(spoken, false)
                fill(text, words)
                press(opener)
                verify(filled(text, words) && !duration.readOnly && !reason.readOnly, "the entries stay")
                focused(field.objectName)
                for (const [language, w] of Object.entries(form)) {
                    choose(language, false)
                    const said = [w.duration, w.format, w.reason, w.keeps, w.add, w.remove]
                    said.splice(field === duration ? 1 : 3, 0, w[id])
                    compare(texts(shown("timerCorrection")), said)
                    compare([orbit.describe(field), orbit.describe(other)], [w[id], ""])
                }
                choose("en", false)
            }
            if (field === duration)
                shoot("zero")
        }
        compare(orbit.corrections(), [])
        fill("", why)
        duration.forceActiveFocus(Qt.TabFocusReason)
        for (const key of ["0", ":", "0", "1"])
            keyClick(key)
        verify(duration.canUndo, "typed")
        press("correctionAdd")
        compare(orbit.corrections(why), ["60000 why"])
        verify(filled("0:01", why) && duration.readOnly && reason.readOnly, "locked on its way")
        formSays(w => [w.wait])
        orbit.timer("held 120100 newer")
        take(orbit.correction("60000 60000 0 0 0 0"))
        verify(formEmpty() && !duration.readOnly && !reason.readOnly, "wiped")
        formSays(w => receipt(w, "+0:01:00", "+0:01:00"))
        shoot("added")
        compare(orbit.corrections(why).length, 1)
    }

    function test_U3_removal() {
        const answers = ["correctionCancel", "correctionStop", "correctionCarry"], amount = "-0:00:00.150"
        withDots(() => {
            for (const [choice, amounts, sends, more] of [
                    ["correctionStop", "-150 -100 0 0 0 -50", "-150 stop_at_zero", w => [w.unapplied, "-0:00:00.050"]],
                    ["correctionCarry", "-150 -100 0 50 0 0", "-150 carry_time_debt", w => [w.added, "0:00:00.050"]]]) {
                enterCorrections("100")
                fill("0:00:00,150")
                // Opened with the button at two places of the window.
                for (const margin of [100, 540]) {
                    scrollTo(item("correctionRemove"), margin)
                    const button = at(item("correctionRemove")), x = (button.x + button.right) / 2, y = (button.y + button.bottom) / 2
                    mouseClick(item("correctionRemove"))
                    settle()
                    settle()
                    focused("correctionCancel")
                    answers.forEach(name => inWindow(shown(name), "after the click"))
                    for (const name of answers.slice(1)) {
                        const box = at(item(name))
                        verify(x < box.x || x > box.right || y < box.y || y > box.bottom, "not under the click: " + name)
                    }
                    if (margin === 100) {
                        keyClick(Qt.Key_Escape)
                        settle()
                        focused("correctionRemove")
                        verify(filled("0:00:00,150"), "the entry stays")
                        formSays(w => [])
                    }
                }
                compare([item("correctionAdd").enabled, hidden("correctionRemove"), fields().map(field => field.readOnly)], [false, true, [true, true]])
                if (choice === answers[1])
                    shoot("question", item(answers[0]))
                for (const [language, w] of Object.entries(form)) {
                    choose(language, language === "de")
                    compare(names(answers), [w.cancel, w.stop, w.carry])
                    for (const text of [w.ask, amount, w.debt])
                        plain(shown("timerCorrection"), text)
                    const described = answers.map(name => orbit.describe(item(name)))
                    verify(described.every(text => text.includes(w.ask) && text.includes(amount)), "question and amount")
                    verify(described.slice(1).every(text => text.includes(w.debt)), "what follows")
                    legible(shown("timerCorrection"), w.ask, amount, w.cancel, w.stop, w.carry, w.debt)
                }
                formSays(w => [w.requested, amount, w.ask, w.stop, w.carry, w.debt], "cancel")
                walk(answers)
                compare(orbit.corrections(), [], "nothing before the choice")
                for (let i = 0; i < answers.indexOf(choice); ++i)
                    keyClick(Qt.Key_Tab)
                focused(choice)
                orbit.timer("hold")
                keyClick(Qt.Key_Space)
                keyClick(Qt.Key_Space)
                settle()
                compare(orbit.corrections(), [sends])
                take(orbit.correction(amounts))
                formSays(w => receipt(w, amount, "-0:00:00.100", ...more(w)))
                for (const text of receipt(form.en, amount, "-0:00:00.100", ...more(form.en)))
                    plain(shown("timerCorrection"), text)
                verify(texts(item("timerPanel")).includes("Time left"), "no phase from the answer")
                orbit.timer("paused-grace newer")
                settle()
                verify(texts(item("timerPanel")).includes("Grace period"), "the phase of the read")
                formSays(w => receipt(w, amount, "-0:00:00.100", ...more(w)))
                shoot("removed-" + choice.slice(10).toLowerCase())
                compare([orbit.corrections(), formEmpty()], [[sends], true])
            }
        })
    }

    // The cap of 82000 and then of 60, with a debt of 5, are the server's; the page knows only the answer.
    function test_U4_credit() {
        withDots(() => {
            for (const [main, time, amounts, change, after, more] of [
                    ["81998", "0:01:21", "8 2 0 0 6 0", "+0:00:00.002", "82000", w => [w.limited, "0:00:00.006"]],
                    ["100", "0:00:00", "8 0 5 0 3 0", "0:00:00", "100", w => [w.repaid, "0:00:00.005", w.limited, "0:00:00.003"]]]) {
                enterCorrections(main)
                fill("0:00:00.008")
                press("correctionAdd")
                compare(orbit.corrections(), ["8"])
                orbit.timer("hold")
                take(orbit.correction(amounts))
                compare(item("timerCountdown").text, time, "the dial waits for a read")
                formSays(w => receipt(w, "+0:00:00.008", change, ...more(w)))
                orbit.timer("held " + after + " newer")
                shoot("credit-" + main)
            }
        })
    }

    // Once with a reason and once without, for the pictures.
    function test_U5_refused() {
        withDots(() => {
            for (const reason of [why, ""]) {
                const mark = reason ? " why" : ""
                enterCorrections("100000")
                fill("0:00:00.004")
                press("correctionAdd")
                orbit.timer("held 100004")
                take(orbit.correction("4 4 0 0 0 0"))
                formSays(w => receipt(w, "+0:00:00.004", "+0:00:00.004"))
                fill("0:00:00.004", reason)
                press("correctionAdd")
                orbit.timer("held 100004 newer")
                take(orbit.correction("409"))
                formSays(w => [w.conflict])
                verify(filled("0:00:00.004", reason), "both entries stay")
                compare(item("timerCountdown").text, "0:01:40")
                if (!reason)
                    shoot("conflict")
                compare(orbit.corrections(reason), ["4", "4" + mark])
                press("correctionAdd")
                compare(orbit.corrections(reason), ["4", "4" + mark, "4 newer" + mark], "a new operation with the same entries")
                orbit.timer("hold")
                take(orbit.correction("403"))
                verify(filled("0:00:00.004", reason), "both entries stay")
                compare(texts(shown("timerCorrection")).slice(6), ["You do not have permission to change the timer."])
                compare(item("timerCountdown").text, "0:01:40")
                orbit.timer("403")
                settle()
                verify(hidden("timerCountdown"), "no dial without a read")
                verify(texts(item("timerPanel")).includes("You do not have permission to view the timer."))
                compare([item("correctionAdd").enabled, item("correctionRemove").enabled, filled("0:00:00.004", reason)], [false, false, true])
                if (!reason)
                    shoot("denied")
                compare(orbit.corrections(reason).length, 3, "nothing is repeated")
            }
        })
    }

    // A window that keeps its preferences in a file, up to its first reads. As enter() without a launch.
    function signInAt(window) {
        win = window
        verify(!!win && win.visible)
        win.width = 940
        win.height = 600
        orbit.timer("held 3600000")
        now = {setup: 1, progress: 2, services: known}
        choose("en", false)
        win.requestActivate()
        tryVerify(() => win.active)
        item("address").text = origin
        press("connectButton")
        item("username").text = item("password").text = "u".repeat(8)
        press("signIn")
        formReady()
    }
    // Sends +7 ms and loses the answer. The server is back at once with a later read.
    function loseChange(reason) {
        fill("0:00:00.007", reason)
        press("correctionAdd")
        orbit.serve(withCorrections)
        orbit.timer("held 3600000 newer")
        take(orbit.correction("lost"))
        verify(formEmpty(), "wiped")
        const lost = w => [w.requested, "+0:00:00.007", w.open, w.retry]
        formSays(lost)
        return lost
    }
    function test_U6_unconfirmed() {
        withDots(() => {
            signInAt(orbit.launch(withCorrections, true))
            const lost = loseChange(why)
            const gap = at(shown("correctionRetry")).y - at(shown("correctionWarning")).bottom
            verify(gap >= 0 && gap < 20, "directly below: " + gap)
            for (const [language, w] of Object.entries(form)) {
                choose(language, false)
                compare([orbit.nameOf(item("correctionWarning")), orbit.describe(item("correctionRetry"))], [w.open, w.open])
            }
            choose("en", false)
            compare(["correctionAdd", "correctionRemove", "correctionRetry"].map(name => item(name).enabled), [false, false, true])
            shoot("unconfirmed", item("correctionWarning"))
            go("Server")
            go("Timer")
            formSays(lost)
            compare([orbit.corrections(why), usable()], [["7 why"], ["timerResume"]])
            press("correctionRetry")
            compare(orbit.corrections(why), ["7 why", "again"])
            take(orbit.correction("7 7 0 0 0 0"))
            formSays(w => receipt(w, "+0:00:00.007", "+0:00:00.007"))

            // The password once more, and then the end of the program, forget the change and what was typed.
            loseChange(why)
            fill("0:02", why)
            orbit.account(1)
            verify(orbit.renew())
            settle()
            verify(formEmpty() && hidden("correctionRetry", "correctionWarning"))
            formSays(w => [])
            loseChange(why)
            compare(orbit.corrections(why), ["7 why", "again", "7 newer why", "7 newer why"])
            win = null
            orbit.close()
            signInAt(orbit.launchAt(withCorrections, orbit.inProfile("preferences.ini")))
            compare([hidden("correctionRetry", "correctionWarning"), orbit.corrections()], [true, []])
        })
    }

    // Every text of the form is drawn whole, and nothing is wider than the page.
    function formWhole(when) {
        const flick = view(), own = shown("timerCorrection"), drawn = new Set()
        compare(flick.contentWidth, flick.width, "no scrolling sideways")
        for (const label of labels(own))
            verify(label.contentHeight <= label.height + 1 && label.contentWidth <= label.width + 1, when + ": " + label.text)
        for (let y = own.mapToItem(flick.contentItem, 0, 0).y - 20, end = false; !end; y += flick.height - 100) {
            end = y >= flick.contentHeight - flick.height
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            const seen = orbit.survey(win.contentItem)
            compare(seen.problems, "", when + " at " + y)
            seen.drawn.forEach(text => drawn.add(text))
        }
        compare(texts(own).filter(text => !drawn.has(text)), [], when)
    }
    // The same with these texts half as large again, only here in the test. None of them shrinks.
    function formEnlarged(when) {
        const all = labels(shown("timerCorrection")), sizes = all.map(label => label.font.pixelSize), large = sizes.map(size => Math.round(size * 1.5))
        const set = pixels => {
            all.forEach((label, i) => label.font.pixelSize = pixels[i])
            settle()
            compare(all.map(label => label.font.pixelSize), pixels)
        }
        set(large)
        formWhole(when + " enlarged")
        set(sizes)
    }
    function test_U7_fit() {
        const least = "2562047788015:12:55.808", sends = "-9223372036854775808 stop_at_zero"
        withDots(() => {
            for (const row of test_O7_fit_data()) {
                const w = form[row.language], picture = (name, subject) => { frame("correction-" + name, subject, row.language, row.darkTheme); --turn }
                enterCorrections("9223372036854775807", {width: row.width, height: row.height})
                choose(row.language, row.darkTheme)
                fits(row)
                view().contentY = 0
                for (const name of ["timerDial", "timerStart", "timerPause", "timerResume"])
                    inWindow(shown(name), "first view")
                fill(least)
                click("correctionRemove")
                focused("correctionCancel")
                inWindow(win.activeFocusItem, "after the click")
                verify(marked(item("correctionCancel")), "focus mark")
                compare(texts(shown("timerCorrection")).slice(5), [w.cancel, w.requested, "-" + least, w.ask, w.stop, w.carry, w.debt])
                formWhole("question")
                picture("longest-question", item("correctionCancel"))
                formEnlarged("question")
                click("correctionStop")
                compare(orbit.corrections(), [sends])
                take(orbit.correction("-9223372036854775808 -9223372036854775807 0 0 0 -1"))
                compare(texts(shown("timerCorrection")).slice(6), receipt(w, "-" + least, "-2562047788015:12:55.807", w.unapplied, "-0:00:00.001"))
                formWhole("receipt")
                picture("longest-receipt", item("timerCorrection"))
                formEnlarged("receipt")
                fits(row)
            }
        })
    }

    // U8. R1600B-1: a refused removal keeps the entry, and Add time comes back under the pointer. The second tap at
    // the same point must not add what was to be removed. The time of a double click is long enough for a slow computer.
    function test_U8_second_tap() {
        const usual = orbit.doubleClickTime(1500), entry = "0:00:00.150", removal = "-150 carry_time_debt"
        const place = box => [box.x, box.y, box.right, box.bottom].map(Math.round).join(" ")
        try {
            enterCorrections("100")
            fill(entry)
            click("correctionRemove")
            view().contentY = view().contentHeight - view().height
            settle()
            const carry = at(shown("correctionCarry")), x = (carry.x + carry.right) / 2, y = carry.y + 17
            orbit.timer("held 100 newer")
            mouseClick(win.contentItem, x, y)
            settle()
            compare(orbit.corrections(), [removal])
            take(orbit.correction("409"))
            settle()
            compare(texts(shown("timerCorrection")).slice(6), [form.en.conflict])
            const add = at(shown("correctionAdd")), places = "point " + Math.round(x) + " " + Math.round(y) + ", answer " + place(carry) + ", Add time " + place(add)
            for (const box of [carry, add])
                verify(x > box.x && x < box.right && y > box.y && y < box.bottom, "in both buttons: " + places)
            mouseClick(win.contentItem, x, y)
            settle()
            compare(orbit.corrections(), [removal], places)
            verify(filled(entry) && !item("correctionAdd").enabled && item("correctionRemove").enabled, "the entry stays")
            for (const [language, darkTheme] of [["en", false], ["de", true]]) {
                frame("correction-removal-refused", null, language, darkTheme)
                --turn
            }
            tryVerify(() => item("correctionAdd").enabled)
            click("correctionAdd")
            compare(orbit.corrections(), [removal, "150 newer"], "one addition, and only on purpose")
        } finally {
            orbit.doubleClickTime(usual)
        }
    }
}
