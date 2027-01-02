// SPDX-License-Identifier: GPL-3.0-or-later
// #1677: several previews at once on the page Held support of the shipped window. Rows A2-A6 are in the examples
// table of its pull request. OrbitCase.qml holds what the files for the main window share.
import QtQuick
import QtTest
import Subathon.Desktop
import "../desktop_client_qml_main"

OrbitCase {
    name: "OrbitReviewMany"
    readonly property var single: everything.concat("api.contribution-review.v1")
    readonly property var both: single.concat("api.review-previews.v1")
    readonly property string arrived: "1 January 1970, 05:45:01 (UTC+5:45)"
    readonly property var words: ({
        en: {refresh: "Refresh from start", many: "Preview several", hint: "Choose up to five items on this page. A preview changes nothing.", preview: "Preview selection", close: "Close", openers: ["Preview credit", "Preview rejection"],
             pick: ["Select for acceptance", "Select for rejection"], unpick: "Remove from selection", accept: "Accept", reject: "Reject", final: "Rejecting this support is final. Nothing will be credited.",
             notice: "The time added and the time lost to the cap may change before acceptance.", unknown: "Reason unknown", arrival: "Arrival time", tip: ["StreamElements tip · Anyone can enter a name.", "Amount", "Payment status", "Unknown"], missing_rate: "No exchange rate was available on arrival.",
             settlement_review_required: "Payment needs review.", paused: "The timer was paused on arrival.",
             ways: ["Use the recorded rate in effect now.", "Enter a rate by hand: what 1 USD is worth in the reporting currency.", "Enter a rate by hand: what 1 unit of the reporting currency is worth in USD."], rate: "Exchange rate for this tip only", value: ["Entered rate", "Exchange rate", "Converted amount"],
             effects: ["If accepted now", "Time change after the cap", "Time debt repaid", "Time limited by the cap", "Score change (points)", "Milestones reached (points)"]},
        de: {refresh: "Von vorn aktualisieren", many: "Mehrere prüfen", hint: "Wählen Sie bis zu fünf Einträge auf dieser Seite. Die Vorschau ändert nichts.", preview: "Auswahl prüfen", close: "Schließen", openers: ["Vorschau der Gutschrift", "Vorschau der Ablehnung"],
             pick: ["Zur Annahme auswählen", "Zur Ablehnung auswählen"], unpick: "Aus Auswahl entfernen", accept: "Annehmen", reject: "Ablehnen", final: "Die Ablehnung dieser Unterstützung ist endgültig. Es wird nichts gutgeschrieben.",
             notice: "Bis zur Annahme kann sich ändern, wie viel Zeit hinzukommt und wie viel durch die Höchstzeit entfällt.", unknown: "Grund unbekannt", arrival: "Eingangszeit", tip: ["StreamElements-Tip · Jeder kann einen Namen angeben.", "Betrag", "Zahlungsstatus", "Unbekannt"], missing_rate: "Beim Eingang fehlte der Wechselkurs.",
             ways: ["Den aktuell gespeicherten Wechselkurs verwenden.", "Kurs von Hand eingeben: Wert von 1 USD in der Berichtswährung.", "Kurs von Hand eingeben: Wert von 1 Einheit der Berichtswährung in USD."], rate: "Wechselkurs nur für diesen Tip", value: ["Eingegebener Kurs", "Wechselkurs", "Umgerechneter Betrag"],
             effects: ["Bei jetziger Annahme", "Zeitänderung nach Begrenzung", "Getilgte Zeitschuld", "Zeit durch Höchstzeit begrenzt", "Änderung des Punktestands (Punkte)", "Erreichte Meilensteine (Punkte)"]}})
    readonly property var w: words.en
    property string machine
    function initTestCase() { machine = orbit.fixLocale(true) }
    function cleanupTestCase() { compare(orbit.fixLocale(false), machine, "the locale is back") }

    // What the server says: a held Cheer, a tip without a value, and the two kinds of results, each with these changes.
    function cheer(id, more = {}) {
        return Object.assign({contribution_id: "" + id, receipt_id: "" + (id + 1), kind: "cheer", amount: "250", arrival_utc_ms: "1000", supporter_name: "Ada", needs_resume: false, resume_unit: null}, more)
    }
    function tip(id, settlement_reason = "unclassified", reasons = ["missing_rate"]) { return cheer(id, {kind: "tip", amount: null, tip: {amount: "5.04", currency: "USD", settlement_reason, reasons}}) }
    function award(main_added_ms, cap_loss_ms, ...targets) {
        return {main_added_ms, debt_repaid_ms: "0", cap_loss_ms, micro_points: "2500000", track_ref: "747261636b", crossings: targets.map(each => ({milestone_ref: "6d3" + each, target_micro_points: each + "000000"}))}
    }
    readonly property var start: award("2000", "3000", 1, 2)
    readonly property var then: award("0", "5000", 4)
    function pair(row, intent, more = {}) { return Object.assign({contribution_id: row.contribution_id, receipt_id: row.receipt_id, intent}, more) }
    function ready(row, intent, award, more = {}) { return pair(row, intent, Object.assign({status: "ready", blockers: [], award, expected_revision: "1".repeat(64)}, more)) }
    function held(row, blockers) { return pair(row, "accept", {status: "held", blockers, award: null, expected_revision: null}) }
    function valued(rate, value, by) {
        const fraction = text => ({numerator: text.split("/")[0], denominator: text.split("/")[1]})
        return {conversion: Object.assign({currency: "EUR", rate: fraction(rate), value: fraction(value)}, by)}
    }
    readonly property var source: ({kind: "fetched", provider_ref: "4672616e6b6675727465722f454342", day: "2026-12-01"}) // Frankfurter/ECB
    readonly property var inverse: ({manual_inverse_rate: "1.2000"})
    function body(...items) { return JSON.stringify({items}) }

    // What a card says: its facts, then in the selection its buttons, the side and what follows, or else the two buttons of today.
    function facts(row, w = words.en) {
        const name = ["Name", row.supporter_name, w.arrival, arrived]
        const payment = row.tip?.settlement_reason === "unclassified" ? w.tip.slice(2) : ["Provider reports payment complete. Refund coverage is unverified."]
        return row.tip ? [w.tip[0], w.tip[1], "5.04 USD", ...name, ...payment, ...row.tip.reasons.map(reason => w[reason])] : ["Twitch", "Cheer", "Bits", "250", ...name, w.unknown]
    }
    function picked(side, lines = [], w = words.en) { return [...w.pick, ...(side ? [w.unpick, w[side]] : []), ...lines] }
    function effects(added, limited, reached, w = words.en) {
        const [first, change, debt, lost, score, goals] = w.effects
        return [first, change, added, debt, "0:00:00", lost, limited, score, "+2.5", ...(reached ? [goals, reached] : [])]
    }
    readonly property var startSaid: effects("+0:00:02", "0:00:03", "1\n2")
    readonly property var thenSaid: effects("0:00:00", "0:00:05", "4")
    function join(rows, below) { return rows.reduce((all, row, i) => all.concat(facts(row), below(i)), []) }
    function says(...expected) { compare(texts(shown("reviewPanel")), [w.refresh, ...expected]) }
    function plain(rows, ...top) { says(w.many, ...top, ...join(rows, () => w.openers)) }
    function choosing(top, rows, ...cards) { says(w.hint, w.preview, w.close, ...top, ...join(rows, i => cards[i] ?? picked())) }

    function list(items, next = null) {
        verify(orbit.reviewAnswer(200, JSON.stringify({items, next_after_receipt_id: next})), "a read of the list waits")
        settle()
    }
    function answer(text, status = 200, late = false) {
        verify(orbit.manyAnswer(status, text, late), "a preview of several waits, or a late one")
        settle()
    }
    // After so many previews of several the last one names exactly these in this order, and no member twice. Nothing else was sent.
    function asks(count, ...items) {
        const sorted = object => JSON.stringify(Object.entries(object).sort()), sent = Array.from(orbit.manyPreviews()), last = sent[count - 1]
        compare([sent.length, Object.keys(JSON.parse(last)), JSON.parse(last).items.map(sorted), last.split(":").length - 2],
                [count, ["items"], items.map(sorted), items.reduce((sum, each) => sum + Object.keys(each).length, 0)])
        compare([orbit.decisions(), orbit.previews()], [[], []])
    }
    function open(rows, capabilities = both) {
        enter({capabilities, timer: "awaiting"})
        orbit.timeZone(false)
        press("menuReview")
        list(rows)
    }
    // Opens the selection with a side for each row.
    function select(...sides) {
        shown("reviewMany")
        press("reviewMany")
        sides.forEach((side, i) => press(pick(side, i)))
    }
    function pick(side, i) { return (side === "accept" ? "reviewPickAccept" : "reviewPickReject") + i }
    function type(name, text) {
        shown(name).forceActiveFocus(Qt.TabFocusReason)
        keySequence(StandardKey.SelectAll)
        keyClick(Qt.Key_Delete)
        Array.from(text).forEach(key => keyClick(key))
        settle()
    }

    function test_A2_five() {
        const sides = ["reject", "accept", "reject", "accept", "accept"], stopped = {needs_resume: true, resume_unit: "U1"}
        const rows = ["9", "10", "11", "9007199254740992", "9007199254740993", "9007199254740994"].map((receipt_id, i) => cheer(i, {receipt_id}))
        const cut = [cheer(6, Object.assign({receipt_id: "9007199254740995"}, stopped)), cheer(7, Object.assign({receipt_id: "9007199254740996", automatic: true}, stopped))]
        open(rows, single.concat("api.review-previews.v10"))
        verify(hidden("reviewMany"))
        shown("reviewPreview0")
        orbit.close()
        open(rows.concat(cut))
        select()
        verify(hidden("reviewMany", "reviewPreview0", "reviewRejection0", "reviewEnd6", "reviewResume7", "reviewPickAccept6", "reviewPickReject7") && !item("reviewSelection").enabled)
        for (const i of [4, 3, 2, 1, 0]) {
            verify(item("reviewPickAccept5").enabled)
            press(pick(sides[i], i))
        }
        verify(!item("reviewPickAccept5").enabled && !item("reviewPickReject5").enabled, "five at most")
        press("reviewUnpick2")
        verify(item("reviewPickAccept5").enabled && hidden("reviewUnpick2"))
        press("reviewPickReject2")
        compare(orbit.manyPreviews().length, 0)
        press("reviewSelection")
        verify(["reviewSelection", "reviewPickReject1", "reviewUnpick1", "reviewRefresh"].every(name => !item(name).enabled), "locked until the answer")
        answer(body(...[start, start, then, then, award("0", "5000")].map((award, i) => ready(rows[i], sides[i], award))))
        const cards = [picked("reject", [...startSaid, w.final]), picked("accept", startSaid), picked("reject", [...thenSaid, w.final]), picked("accept", thenSaid), picked("accept", effects("0:00:00", "0:00:05")), picked()]
        says(w.hint, w.preview, w.close, w.notice, ...join(rows, i => cards[i]), ...facts(cut[0]), "Acceptance was interrupted.", ...facts(cut[1]).slice(0, -1), "The credit was interrupted.")
        asks(1, ...sides.map((side, i) => pair(rows[i], side)))
    }

    function test_A3_rates() {
        const rows = [tip(0), tip(1)], ways = (...lines) => picked("accept", [...w.ways, ...lines])
        const value = [w.value[1], "1 USD = 5/6 EUR", w.value[2], "21/5 EUR"], entered = [w.rate, w.value[0], "1 EUR = 1.2000 USD", ...value]
        const second = award => ready(rows[1], "accept", award, valued("5/6", "21/5", inverse))
        open(rows)
        select("accept", "accept")
        press("reviewInverse1")
        verify(!item("reviewSelection").enabled, "a rate is missing")
        type("reviewRate1", "1.2000")
        press("reviewSelection")
        asks(1, pair(rows[0], "accept"), pair(rows[1], "accept", inverse))
        answer(body(held(rows[0], ["valuation"]), second(start)))
        choosing([w.notice], rows, ways("This support cannot be accepted now.", "The value is unknown."), ways(...entered, ...startSaid))
        press("reviewRecorded0")
        choosing([], rows, ways(), ways(w.rate))
        compare([item("reviewRate1").text, orbit.checkedOf(item("reviewRecorded0")), orbit.checkedOf(item("reviewInverse1"))], ["1.2000", true, true])
        press("reviewSelection")
        asks(2, pair(rows[0], "accept", {settle: ["use_recorded_rate"]}), pair(rows[1], "accept", inverse))
        answer(body(ready(rows[0], "accept", start, valued("5/6", "21/5", {sources: [source]})), second(then)))
        choosing([w.notice], rows, ways(...value, "Rate provider", "Frankfurter/ECB", "Rate date", "1 December 2026", ...startSaid), ways(...entered, ...thenSaid))
        orbit.close()

        const other = tip(0, "refund_coverage_unverified", ["settlement_review_required", "missing_rate", "paused"]), settle = ["paused", "accept_labelled_completion"]
        const shape = (...lines) => picked("accept", ["Count this tip despite the pause.", "Accept the reported payment even though refund coverage is unverified.", ...w.ways, w.rate, ...lines])
        open([other])
        select("accept")
        for (const name of ["reviewReported0", "reviewDirect0", "reviewPaused0"])
            press(name)
        for (const [count, manual_rate] of [[1, "0.7500"], [2, "0.75"]]) {
            type("reviewRate0", manual_rate)
            choosing([], [other], shape())
            press("reviewSelection")
            asks(count, pair(other, "accept", {settle, manual_rate}))
            answer(body(ready(other, "accept", award("2000", "3000", 3, 1), valued("3/4", "189/50", {manual_rate}))))
            choosing([w.notice], [other], shape(w.value[1], "1 USD = 3/4 EUR", w.value[2], "189/50 EUR", ...effects("+0:00:02", "0:00:03", "3\n1")))
        }
        type("reviewRate0", "0.00")
        choosing([], [other], shape("Enter a positive number of up to 256 digits, with a decimal point if needed and no thousands separators."))
        verify(!item("reviewSelection").enabled, "zero is no rate")
        type("reviewRate0", "1.2500")
        type("reviewRate0", "")
        keySequence(StandardKey.Undo)
        tryCompare(item("reviewRate0"), "text", "1.2500", 5000, "Undo brings a deleted rate back")
        type("reviewRate0", "")
        press("reviewInverse0")
        shown("reviewRate0").forceActiveFocus(Qt.TabFocusReason)
        keySequence(StandardKey.Undo)
        compare(item("reviewRate0").text, "", "the other direction starts empty")
        press("reviewPickReject0")
        choosing([], [other], picked("reject"))
        press("reviewSelection")
        answer(body(ready(other, "reject", null, {blockers: ["valuation"]})))
        choosing([], [other], picked("reject", ["This support cannot be accepted now.", "The value is unknown.", w.final]))
        press("reviewUnpick0")
        choosing([], [other], picked())
        verify(!item("reviewSelection").enabled, "nothing is selected")
        asks(3, pair(other, "reject"))
        // 1677.13: a deleted rate does not come back in the same card opened alone, nor there after a change of direction.
        press("reviewPickAccept0")
        press("reviewDirect0")
        type("reviewRate0", "1.2500")
        type("reviewRate0", "")
        press("reviewManyClose")
        press("reviewPreview0")
        for (const direction of ["reviewInverse", "reviewDirect"]) {
            press(direction)
            shown("reviewRate").forceActiveFocus(Qt.TabFocusReason)
            tryVerify(() => item("reviewRate").activeFocus && orbit.checkedOf(item(direction)))
            keySequence(StandardKey.Undo)
            verify(waitForPolish(win))
            compare(item("reviewRate").text, "", "nothing to undo after " + direction)
            type("reviewRate", "1.2500")
            type("reviewRate", "")
        }
    }

    function test_A4_damaged() {
        const rows = [tip(0), tip(1)], ways = (...lines) => picked("accept", [...w.ways, ...lines]), cards = [ways(w.rate), ways()]
        const first = (more = {}, by = inverse) => ready(rows[0], "accept", start, Object.assign(valued("5/6", "21/5", by), more))
        const second = (...sources) => ready(rows[1], "accept", then, valued("5/6", "21/5", {sources}))
        const good = body(first(), second(source)), broken = more => body(first(more), second(source))
        open(rows)
        select("accept", "accept")
        press("reviewInverse0")
        type("reviewRate0", "1.2000")
        press("reviewRecorded1")
        let count = 0
        const ask = (text, status) => {
            press("reviewSelection")
            answer(status ? JSON.stringify({code: text, correlation_id: null}) : text, status)
            ++count
        }
        const damaged = {swapped: body(second(source), first()), twice: body(first(), first()), missing: body(first()), pair: broken({receipt_id: "3"}), intent: broken({intent: "reject"}), revision: broken({expected_revision: "1".repeat(63)}),
            key: good.replace('"status":', '"status":"ready","status":'), source: body(first(), second(source, source)), echo: body(first({}, {manual_inverse_rate: "1.20"}), second(source)), extra: good.replace('"items"', '"next":null,"items"'),
            score: broken({award: Object.assign({}, start, {micro_points: 2500000})}), order: body(held(rows[0], ["settlement", "valuation"]), second(source)), bytes: good.padEnd(65537)}
        for (const [tag, text] of Object.entries(damaged)) {
            ask(good.padEnd(65536))
            compare(texts().filter(each => [w.notice, w.effects[0]].includes(each)).length, 3, "before " + tag)
            ask(text)
            choosing(["Preview unavailable. Refresh the list or try again later."], rows, ...cards)
        }
        for (const [status, code, said] of [[400, "invalid_primitive", "The server rejected the request or its values."], [431, "resource_limit", "A server limit was reached."], [413, "resource_limit", "A server limit was reached."]]) {
            ask(code, status)
            choosing([said], rows, ...cards)
        }
        compare(orbit.reviewReads(), '{"after_receipt_id":null}')
        ask("unavailable", 503)
        compare(orbit.reviewReads(), '{"after_receipt_id":null} {"after_receipt_id":null}')
        const fewer = "No preview available. Try fewer items.", twice = [cheer(0), cheer(0, {receipt_id: "2"})]
        says(fewer, "Please wait…")
        list(twice)
        plain(twice, fewer)
        select("accept")
        verify(!item("reviewPickAccept1").enabled, "no contribution twice")
        compare(orbit.manyPreviews().length, count, "only by hand")
        ask(body(ready(twice[0], "accept", start)))
        choosing([w.notice], twice, picked("accept", startSaid))
        asks(count, pair(twice[0], "accept"))
    }

    // 1677.10: an attempt that is open after all stops the next preview until its row is removed.
    function test_A4_interrupted() {
        const rows = [cheer(0), cheer(1)]
        open(rows)
        select("accept", "accept")
        press("reviewSelection")
        answer(body(ready(rows[0], "accept", start), pair(rows[1], "accept", {status: "needs_resume", blockers: null, award: null, expected_revision: null})))
        choosing([w.notice], rows, picked("accept", startSaid), picked("accept", ["Acceptance was interrupted."]))
        verify(!item("reviewSelection").enabled && !item("reviewPickReject1").enabled && item("reviewUnpick1").enabled)
        press("reviewUnpick1")
        choosing([], rows, picked("accept"), picked())
        verify(!item("reviewPickAccept1").enabled && win.activeFocusItem.visible && win.activeFocusItem.enabled && orbit.inView(win.activeFocusItem))
        press("reviewSelection")
        asks(2, pair(rows[0], "accept"))
    }

    // 1677.10: no selection beside a single preview that is on its way or a decision without a clear answer.
    function test_A4_busy() {
        open([cheer(0)])
        press("reviewRejection0")
        verify(!shown("reviewMany").enabled, "a preview waits")
        verify(orbit.rejectAnswer())
        settle()
        verify(item("reviewMany").enabled)
        type("reviewReason", "checked")
        press("reviewReject")
        verify(orbit.decisionAnswer(503))
        press("reviewRefresh")
        list([cheer(0)])
        shown("reviewRetry")
        verify(!shown("reviewMany").enabled, "a decision has no clear answer")
    }

    function test_A5_left() {
        const rows = [cheer(0), cheer(1)], good = body(ready(rows[0], "accept", start), ready(rows[1], "reject", then))
        let count = 0
        const begin = answered => {
            select("accept", "reject")
            press("reviewSelection")
            asks(++count, pair(rows[0], "accept"), pair(rows[1], "reject"))
            if (answered)
                answer(good)
        }
        const regain = served => {
            orbit.loseServer()
            settle()
            orbit.serve(served)
            orbit.nextAttempt()
            settle()
            list(rows)
        }
        open(rows)
        for (const [status, account] of [[200, 0], [401, 0], [200, 1], [401, 2]]) {
            begin()
            if (account) {
                orbit.account(account)
                verify(orbit.renew())
                settle()
            } else {
                press("menuTimer")
                press("menuReview")
            }
            answer(good, status, true)
            list(rows)
            plain(rows)
        }
        // A sign-out that has begun ends the selection, also when it comes to nothing.
        begin()
        press("signOut")
        verify(hidden("reviewMany", "reviewSelection"))
        answer(good, 200, true)
        verify(orbit.signOutReply(503))
        settle()
        plain(rows)
        for (const answered of [false, true]) {
            begin(answered)
            press("reviewManyClose")
            if (!answered)
                answer(good, 200, true)
            plain(rows)
        }
        for (const name of ["reviewRefresh", "reviewNext"]) {
            begin(true)
            press(name)
            says("Please wait…")
            name === "reviewRefresh" ? list(rows, "2") : list([cheer(2)])
            verify(!texts().includes(w.effects[0]) && hidden("reviewSelection"))
        }
        press("reviewRefresh")
        list(rows)
        begin()
        regain(single)
        says(...join(rows, () => w.openers))
        regain(both)
        begin()
        answer("", 403)
        says("Only the signed-in owner can see and change this.")
        press("reviewRefresh")
        list(rows)
        begin()
        answer("", 401)
        verify(hidden("reviewPanel", "menuReview") && shown("signIn"))
        compare([orbit.manyPreviews().length, orbit.decisions()], [count, []])
    }

    function test_A6_whole() {
        const rows = [cheer(0, {supporter_name: "<b>A</b>"}), cheer(1), tip(2)], sent = [pair(rows[0], "accept"), pair(rows[1], "reject"), pair(rows[2], "accept", inverse)]
        const foot = ["Timer", "Milestones", "Connections", "Review", "Credits", "Links", "TimeSettings", "Rules", "Server", "Time", "TimeState"].map(name => "menu" + name).concat("signOut", "signOutMessage", "appearanceSystem", "languageChoice")
        const cards = (w, notice) => [picked("accept", notice ? effects("+0:00:02", "0:00:03", "1\n2", w) : [], w), picked("reject", notice ? [...effects("0:00:00", "0:00:05", "4", w), w.final] : [], w),
            picked("accept", [...w.ways, w.rate, ...(notice ? [w.value[0], "1 EUR = 1.2000 USD", w.value[1], "1 USD = 5/6 EUR", w.value[2], "21/5 EUR", ...effects("0:00:00", "0:00:05", "4", w)] : [])], w)]
        const use = (name, next = name, key = Qt.Key_Tab, action = Qt.Key_Space) => {
            for (let i = 0; i < 24 && !item(name).activeFocus; ++i)
                keyClick(key)
            settle()
            verify(item(name).activeFocus && orbit.inView(item(name)) && marked(item(name)), "reached by Tab, in view and with its mark: " + name)
            keyClick(action)
            settle()
            compare([win.activeFocusItem.objectName, orbit.inView(win.activeFocusItem)], [next, true])
        }
        open(rows, both.concat("api.credited-support.v1", "api.overlay-links.v1", "api.setup-time.v1", "api.setup-rules.v1"))
        press("signOut")
        verify(orbit.signOutReply(503))
        settle()
        item("menuServer").forceActiveFocus(Qt.TabFocusReason)
        for (const [name, next] of [["reviewMany", "reviewManyClose"], ["reviewPickReject0"], ["reviewUnpick0", "reviewPickAccept0"], ["reviewPickAccept0"], ["reviewPickReject1"], ["reviewPickAccept2"], ["reviewInverse2"]])
            use(name, next)
        use("reviewRate2", "reviewRate2", Qt.Key_Tab, Qt.Key_1)
        Array.from(".2000").forEach(key => keyClick(key))
        use("reviewSelection", "reviewManyClose", Qt.Key_Backtab)
        answer(body(ready(rows[0], "accept", start), ready(rows[1], "reject", then), ready(rows[2], "accept", then, valued("5/6", "21/5", inverse))))
        const panel = shown("reviewPanel"), flick = view(), sizes = labels(panel).map(label => label.font.pixelSize), resize = scale => labels(panel).forEach((label, i) => label.font.pixelSize = Math.round(sizes[i] * scale))
        for (const [language, w] of Object.entries(words)) {
            const said = [w.refresh, w.hint, w.preview, w.close, w.notice, ...rows.reduce((all, row, i) => all.concat(facts(row, w), cards(w, true)[i]), [])]
            for (const darkTheme of [false, true]) {
                choose(language, darkTheme)
                const stops = foot.map(shown)
                compare([texts(panel), labels(panel).filter(label => orbit.nameOf(label.parent.contentItem === label ? label.parent : label) !== label.text || label.textFormat !== Text.PlainText)], [said, []])
                compare([item("reviewRate2").text, orbit.nameOf(item("reviewRate2"))], ["1.2000", w.rate])
                verify(stops.every((stop, i) => orbit.inView(stop) && (!i || at(stop).y >= at(stops[i - 1]).bottom)), "the menu, one below the other")
                for (const scale of [1, 1.5]) {
                    resize(scale)
                    settle()
                    for (let i = 0; i < 12; ++i)
                        keyClick(Qt.Key_PageUp)
                    settle()
                    const spots = labels(panel).concat(item("reviewRate2")).map(at), drawn = new Set()
                    verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
                    compare([flick.contentWidth, flick.contentY], [flick.width, 0], "no scrolling sideways")
                    for (let y = -1; flick.contentY > y; keyClick(Qt.Key_PageDown), settle()) {
                        y = flick.contentY
                        const seen = orbit.survey(win.contentItem)
                        compare(seen.problems, "", language + " at " + y)
                        seen.drawn.forEach(text => drawn.add(text))
                    }
                    compare(said.filter(text => !drawn.has(text)), [], "every text was drawn on the way down")
                }
                resize(1)
                settle()
            }
        }
        // A result in view stays there in another language, here in the colours of the system.
        orbit.appearanceModel().appearance = AppearanceModel.System
        scrollTo(labels(panel).find(label => label.text === "+0:00:02"), 200)
        for (const language of ["en", "de", "en"]) {
            verify(orbit.languageModel().setLanguage(language))
            settle()
            compare(orbit.look(labels(panel).find(label => label.text === "+0:00:02")), "", language)
        }
        use("reviewPickAccept0")
        choosing([w.notice], rows, ...cards(w, true))
        use("reviewUnpick1", "reviewPickAccept1")
        choosing([], rows, cards(w)[0], picked(), cards(w)[2])
        use("reviewPickAccept1", "reviewMany", Qt.Key_Tab, Qt.Key_Escape)
        verify(marked(item("reviewMany")))
        plain(rows)
        asks(1, ...sent)
        // The same from Preview selection, which can be pressed. Whatever waits for its turn has run before the next key.
        use("reviewMany", "reviewManyClose")
        use("reviewPickAccept0")
        use("reviewSelection", "reviewMany", Qt.Key_Backtab, Qt.Key_Escape)
        let passed = false
        Qt.callLater(() => passed = true)
        tryVerify(() => passed)
        keyClick(Qt.Key_Space)
        tryVerify(() => win.activeFocusItem?.objectName === "reviewManyClose", 5000, "the next Space selects again")
    }
}
