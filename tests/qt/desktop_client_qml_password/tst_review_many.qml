// SPDX-License-Identifier: GPL-3.0-or-later
// #1677: several previews at once on the page Held support of the shipped window, and their decisions. Rows A2-A6 and
// B1-B6 are in the examples tables of its pull requests. OrbitCase.qml holds what the files for the main window share.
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
             effects: ["If accepted now", "Time change after the cap", "Time debt repaid", "Time limited by the cap", "Score change (points)", "Milestones reached (points)"],
             ready: "Ready to confirm", skip: "This item will be skipped.", confirm: "Confirm ready items", unsent: "Not sent. The sequence stopped earlier.", again: "Preview the remaining items again before deciding.",
             blocked: ["This support cannot be accepted now.", "The value is unknown."], reason: {accept: "Reason for accepting", reject: "Reason for rejecting"}, done: {accept: "Support accepted", reject: "Support rejected. Nothing was credited."},
             wait: "Please wait…", unclear: "The server did not confirm this request. Its outcome is still unclear.", retry: {accept: "Retry acceptance", reject: "Retry rejection"},
             unsure: {accept: "Acceptance is unconfirmed. Retry it before accepting other support, resuming a credit or ending an attempt.",
                      reject: "Rejection is unconfirmed. Retry it before accepting or rejecting support, resuming a credit or ending an attempt."}},
        de: {refresh: "Von vorn aktualisieren", many: "Mehrere prüfen", hint: "Wählen Sie bis zu fünf Einträge auf dieser Seite. Die Vorschau ändert nichts.", preview: "Auswahl prüfen", close: "Schließen", openers: ["Vorschau der Gutschrift", "Vorschau der Ablehnung"],
             pick: ["Zur Annahme auswählen", "Zur Ablehnung auswählen"], unpick: "Aus Auswahl entfernen", accept: "Annehmen", reject: "Ablehnen", final: "Die Ablehnung dieser Unterstützung ist endgültig. Es wird nichts gutgeschrieben.",
             notice: "Bis zur Annahme kann sich ändern, wie viel Zeit hinzukommt und wie viel durch die Höchstzeit entfällt.", unknown: "Grund unbekannt", arrival: "Eingangszeit", tip: ["StreamElements-Tip · Jeder kann einen Namen angeben.", "Betrag", "Zahlungsstatus", "Unbekannt"], missing_rate: "Beim Eingang fehlte der Wechselkurs.",
             ways: ["Den aktuell gespeicherten Wechselkurs verwenden.", "Kurs von Hand eingeben: Wert von 1 USD in der Berichtswährung.", "Kurs von Hand eingeben: Wert von 1 Einheit der Berichtswährung in USD."], rate: "Wechselkurs nur für diesen Tip", value: ["Eingegebener Kurs", "Wechselkurs", "Umgerechneter Betrag"],
             effects: ["Bei jetziger Annahme", "Zeitänderung nach Begrenzung", "Getilgte Zeitschuld", "Zeit durch Höchstzeit begrenzt", "Änderung des Punktestands (Punkte)", "Erreichte Meilensteine (Punkte)"],
             ready: "Bereit zur Bestätigung", skip: "Dieser Eintrag wird übersprungen.", confirm: "Bereite Einträge bestätigen", unsent: "Nicht gesendet. Der Vorgang wurde vorher angehalten.", again: "Prüfen Sie die übrigen Einträge erneut, bevor Sie entscheiden.",
             blocked: ["Diese Unterstützung kann derzeit nicht angenommen werden.", "Der Wert ist unbekannt."], reason: {accept: "Grund für die Annahme", reject: "Grund für die Ablehnung"}, done: {accept: "Unterstützung angenommen"},
             wait: "Bitte warten…", unclear: "Der Server hat diese Anfrage nicht bestätigt. Ihr Ergebnis ist noch unklar.", retry: {accept: "Annahme erneut versuchen"},
             unsure: {accept: "Die Annahme ist unbestätigt. Versuchen Sie sie erneut, bevor Sie weitere Unterstützung annehmen, eine Gutschrift fortsetzen oder einen Versuch beenden."}}})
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
    function mark(row) { return "abcdef01"[row.contribution_id].repeat(64) } // each contribution has a revision of its own
    function ready(row, intent, award, more = {}) { return pair(row, intent, Object.assign({status: "ready", blockers: [], award, expected_revision: mark(row)}, more)) }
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
    function join(rows, below, w = words.en) { return rows.reduce((all, row, i) => all.concat(facts(row, w), below(i)), []) }
    function says(...expected) { compare(texts(shown("reviewPanel")), [w.refresh, ...expected]) }
    function plain(rows, ...top) { says(w.many, ...top, ...join(rows, () => w.openers)) }
    function choosing(top, rows, ...cards) { says(w.hint, w.preview, w.close, ...top, ...join(rows, i => cards[i] ?? picked()), ...confirming(cards)) }
    // Below the cards, if one can be decided: a reason for each side that is ready, and one action for all of them.
    function confirming(cards, w = words.en) {
        const sides = ["accept", "reject"].filter(side => cards.some(card => card.includes(w.ready) && card.includes(w[side])))
        return sides.length ? [...sides.map(side => w.reason[side]), w.confirm] : []
    }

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
        if (/[^ -~]/.test(text)) { // which has no key in the tests
            orbit.setClipboard(text)
            keySequence(StandardKey.Paste)
        } else {
            Array.from(text).forEach(key => keyClick(key))
        }
        settle()
    }

    // The focus goes to exactly these places, and the last one is in view and marked. This key there leaves it at `next`.
    function use(stops, next, key = Qt.Key_Tab, action = Qt.Key_Space) {
        for (const stop of stops) {
            keyClick(key)
            compare(win.activeFocusItem.objectName, stop, "the next stop")
        }
        settle()
        const name = win.activeFocusItem.objectName
        verify(orbit.inView(item(name)) && marked(item(name)), "in view and with its mark: " + name)
        keyClick(action)
        settle()
        compare([win.activeFocusItem.objectName, orbit.inView(win.activeFocusItem)], [next ?? name, true])
    }
    function on(name, when = "now") {
        compare(win.activeFocusItem.objectName, name)
        verify(orbit.inView(win.activeFocusItem) && marked(win.activeFocusItem), "in view and with its mark: " + name + ", " + when)
    }
    // How much of it neither the window nor a parent cuts off.
    function seen(part) {
        let {x, y, right, bottom} = at(part)
        for (let up = part.parent; up; up = up.parent) {
            if (up.clip || up === win.contentItem) {
                const edge = at(up)
                x = Math.max(x, edge.x)
                y = Math.max(y, edge.y)
                right = Math.min(right, edge.right)
                bottom = Math.min(bottom, edge.bottom)
            }
        }
        return {width: right - x, height: bottom - y}
    }
    // The page says exactly this in both languages and themes. With the page keys all of it can be read, each label and input of its own, also half as large again.
    function whole(said, inputs, each = () => {}) {
        const panel = shown("reviewPanel"), flick = view(), parts = () => labels(panel).concat(inputs.map(item)), sizes = parts().map(part => part.font.pixelSize), resize = scale => parts().forEach((part, i) => part.font.pixelSize = Math.round(sizes[i] * scale))
        for (const [language, w] of Object.entries(words)) {
            for (const darkTheme of [false, true]) {
                choose(language, darkTheme)
                compare([texts(panel), labels(panel).filter(label => orbit.nameOf(label.parent.contentItem === label ? label.parent : label) !== label.text || label.textFormat !== Text.PlainText)], [[w.refresh, ...said(w)], []])
                each(w)
                for (const scale of [1, 1.5]) {
                    resize(scale)
                    settle()
                    for (let i = 0; i < 12; ++i)
                        keyClick(Qt.Key_PageUp)
                    settle()
                    const spots = parts().map(at), drawn = new Set()
                    verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
                    compare([flick.contentWidth, flick.contentY], [flick.width, 0], "no scrolling sideways")
                    for (let y = -1; flick.contentY > y; keyClick(Qt.Key_PageDown), settle()) {
                        y = flick.contentY
                        compare(orbit.survey(win.contentItem).problems, "", language + " at " + y)
                        parts().filter(part => !drawn.has(part) && at(part).bottom > 6 && at(part).y < win.height - 6 && seen(part).width >= part.width - 1 && seen(part).height >= 6 && ["", "out of view"].includes(orbit.look(part))).forEach(part => drawn.add(part))
                    }
                    compare(parts().filter(part => !drawn.has(part)).map(part => part.text), [], "each of them was drawn on the way down")
                }
                resize(1)
                settle()
            }
        }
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
        const cards = [[...startSaid, w.final], startSaid, [...thenSaid, w.final], thenSaid, effects("0:00:00", "0:00:05")].map((said, i) => picked(sides[i], [w.ready, ...said])).concat([picked()])
        says(w.hint, w.preview, w.close, w.notice, ...join(rows, i => cards[i]), ...facts(cut[0]), "Acceptance was interrupted.", ...facts(cut[1]).slice(0, -1), "The credit was interrupted.", ...confirming(cards))
        asks(1, ...sides.map((side, i) => pair(rows[i], side)))
    }

    function test_A3_rates() {
        const rows = [tip(0), tip(1)], ways = (...lines) => picked("accept", [...w.ways, ...lines])
        const value = [w.value[1], "1 USD = 5/6 EUR", w.value[2], "21/5 EUR"], entered = [w.rate, w.ready, w.value[0], "1 EUR = 1.2000 USD", ...value]
        const second = award => ready(rows[1], "accept", award, valued("5/6", "21/5", inverse))
        open(rows)
        select("accept", "accept")
        press("reviewInverse1")
        verify(!item("reviewSelection").enabled, "a rate is missing")
        type("reviewRate1", "1.2000")
        press("reviewSelection")
        asks(1, pair(rows[0], "accept"), pair(rows[1], "accept", inverse))
        answer(body(held(rows[0], ["valuation"]), second(start)))
        choosing([w.notice], rows, ways(w.skip, ...w.blocked), ways(...entered, ...startSaid))
        press("reviewRecorded0")
        choosing([], rows, ways(), ways(w.rate))
        compare([item("reviewRate1").text, orbit.checkedOf(item("reviewRecorded0")), orbit.checkedOf(item("reviewInverse1"))], ["1.2000", true, true])
        press("reviewSelection")
        asks(2, pair(rows[0], "accept", {settle: ["use_recorded_rate"]}), pair(rows[1], "accept", inverse))
        answer(body(ready(rows[0], "accept", start, valued("5/6", "21/5", {sources: [source]})), second(then)))
        choosing([w.notice], rows, ways(w.ready, ...value, "Rate provider", "Frankfurter/ECB", "Rate date", "1 December 2026", ...startSaid), ways(...entered, ...thenSaid))
        orbit.close()

        const other = tip(0, "refund_coverage_unverified", ["settlement_review_required", "missing_rate", "paused"]), settle = ["paused", "accept_labelled_completion"]
        const shape = (...lines) => picked("accept", ["Count this tip despite the pause.", "Accept the reported payment even though refund coverage is unverified.", ...w.ways, w.rate, ...lines])
        open([other])
        const allow = () => ["reviewReported0", "reviewDirect0", "reviewPaused0"].forEach(name => press(name))
        select("accept")
        allow()
        for (const [count, manual_rate] of [[1, "0.7500"], [2, "0.75"]]) {
            type("reviewRate0", manual_rate)
            choosing([], [other], shape())
            press("reviewSelection")
            asks(count, pair(other, "accept", {settle, manual_rate}))
            answer(body(ready(other, "accept", award("2000", "3000", 3, 1), valued("3/4", "189/50", {manual_rate}))))
            choosing([w.notice], [other], shape(w.ready, w.value[1], "1 USD = 3/4 EUR", w.value[2], "189/50 EUR", ...effects("+0:00:02", "0:00:03", "3\n1")))
        }
        press("reviewPickReject0")
        choosing([], [other], picked("reject")) // #2167: a good result of the other side is gone
        press("reviewPickAccept0")
        allow()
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
        choosing([], [other], picked("reject", [w.ready, ...w.blocked, w.final]))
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
        choosing([w.notice], twice, picked("accept", [w.ready, ...startSaid]))
        asks(count, pair(twice[0], "accept"))
    }

    // 1677.10: an attempt that is open after all stops the next preview until its row is removed.
    function test_A4_interrupted() {
        const rows = [cheer(0), cheer(1)]
        open(rows)
        select("accept", "accept")
        press("reviewSelection")
        answer(body(ready(rows[0], "accept", start), pair(rows[1], "accept", {status: "needs_resume", blockers: null, award: null, expected_revision: null})))
        choosing([w.notice], rows, picked("accept", [w.ready, ...startSaid]), picked("accept", [w.skip, "Acceptance was interrupted."]))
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
        const cards = (w, notice) => [picked("accept", notice ? [w.ready, ...effects("+0:00:02", "0:00:03", "1\n2", w)] : [], w), picked("reject", notice ? [w.ready, ...effects("0:00:00", "0:00:05", "4", w), w.final] : [], w),
            picked("accept", [...w.ways, w.rate, ...(notice ? [w.ready, w.value[0], "1 EUR = 1.2000 USD", w.value[1], "1 USD = 5/6 EUR", w.value[2], "21/5 EUR", ...effects("0:00:00", "0:00:05", "4", w)] : [])], w)]
        open(rows, both.concat("api.credited-support.v1", "api.overlay-links.v1", "api.setup-time.v1", "api.setup-rules.v1"))
        press("signOut")
        verify(orbit.signOutReply(503))
        settle()
        item("menuServer").forceActiveFocus(Qt.TabFocusReason)
        const names = (i, ...parts) => parts.map(part => "review" + part + i), side = ["PickAccept", "PickReject"], chosen = [...side, "Unpick"], third = [...chosen, "Recorded", "Direct", "Inverse"]
        use(["signOut", "appearanceSystem", "appearanceLight", "appearanceDark", "formatChoice", "languageChoice", "reviewRefresh", "reviewMany"], "reviewManyClose")
        use(names(0, ...side))
        use(names(0, "Unpick"), "reviewPickAccept0")
        use([])
        use([...names(0, "PickReject", "Unpick"), ...names(1, ...side)])
        use([...names(1, "Unpick"), ...names(2, "PickAccept")])
        use(names(2, ...third.slice(1)))
        use(["reviewRate2"], "reviewRate2", Qt.Key_Tab, Qt.Key_1)
        Array.from(".2000").forEach(key => keyClick(key))
        use([...names(2, ...[...third].reverse()), ...names(1, "Unpick", "PickReject", "PickAccept"), ...names(0, "Unpick", "PickReject", "PickAccept"), "reviewManyClose", "reviewSelection"], "reviewManyClose", Qt.Key_Backtab)
        answer(body(ready(rows[0], "accept", start), ready(rows[1], "reject", then), ready(rows[2], "accept", then, valued("5/6", "21/5", inverse))))
        choosing([w.notice], rows, ...cards(w, true))
        type("reviewAcceptReason", "fine")
        type("reviewRejectReason", "spam")
        item("reviewManyClose").forceActiveFocus(Qt.TabFocusReason)
        whole(w => [w.hint, w.preview, w.close, w.notice, ...join(rows, i => cards(w, true)[i], w), ...confirming(cards(w, true), w)], ["reviewRate2", "reviewAcceptReason", "reviewRejectReason"], w => {
            const stops = foot.map(shown)
            compare(["reviewRate2", "reviewAcceptReason", "reviewRejectReason"].map(name => [item(name).text, orbit.nameOf(item(name))]), [["1.2000", w.rate], ["fine", w.reason.accept], ["spam", w.reason.reject]])
            verify(stops.every((stop, i) => orbit.inView(stop) && (!i || at(stop).y >= at(stops[i - 1]).bottom)), "the menu, one below the other")
        })
        // A result in view stays there in another language, here in the colours of the system.
        const panel = shown("reviewPanel")
        orbit.appearanceModel().appearance = AppearanceModel.System
        scrollTo(labels(panel).find(label => label.text === "+0:00:02"), 200)
        for (const language of ["en", "de", "en"]) {
            verify(orbit.languageModel().setLanguage(language))
            settle()
            compare(orbit.look(labels(panel).find(label => label.text === "+0:00:02")), "", language)
        }
        use(names(0, "PickAccept"))
        choosing([w.notice], rows, ...cards(w, true))
        use([...names(0, "PickReject", "Unpick"), ...names(1, ...chosen)], "reviewPickAccept1")
        choosing([], rows, cards(w)[0], picked(), cards(w)[2])
        use([], "reviewMany", Qt.Key_Tab, Qt.Key_Escape)
        verify(marked(item("reviewMany")))
        plain(rows)
        asks(1, ...sent)
        // The same from Preview selection, which can be pressed. Whatever waits for its turn has run before the next key.
        use([], "reviewManyClose")
        use(names(0, "PickAccept"))
        use(["reviewManyClose", "reviewSelection"], "reviewMany", Qt.Key_Backtab, Qt.Key_Escape)
        let passed = false
        Qt.callLater(() => passed = true)
        tryVerify(() => passed)
        keyClick(Qt.Key_Space)
        tryVerify(() => win.activeFocusItem?.objectName === "reviewManyClose", 5000, "the next Space selects again")
    }

    // Part B. A card of the report: its place and side, the support, and what became of it or why it was skipped.
    function report(rows, sides, said, w = words.en) { return rows.reduce((all, row, i) => all.concat((i + 1) + ". " + w[sides[i]], facts(row, w).slice(0, row.tip ? 7 : 8), said[i]), []) }
    function credit(added, repaid, lost, score = "+2.5", w = words.en) { return [w.done.accept, w.effects[1], added, w.effects[2], repaid, w.effects[3], lost, w.effects[4], score] }
    readonly property var startGiven: credit("+0:00:02", "0:00:00", "0:00:03")
    function failure(code) { return {code, correlation_id: null} }
    // The answer that credited this support with these amounts, or without any rejected it. Its ID is the one that was sent last.
    function decided(row, intent, ...amounts) {
        const [main_added_ms, debt_repaid_ms, cap_loss_ms, micro_points = "2500000"] = amounts
        return pair(row, intent, {operation_id: JSON.parse(Array.from(orbit.sentDecisions()).pop()).operation_id, status: amounts.length ? "applied" : "rejected",
                                  actual: amounts.length ? {main_added_ms, debt_repaid_ms, cap_loss_ms, micro_points} : null})
    }
    function decide(said, status = 200, late = false) {
        verify(orbit.decideAnswer(status, typeof said === "string" ? said : JSON.stringify(said), late), "a decision waits, or a late one")
        settle()
    }
    // After the first decisions exactly these were sent in this order, each alone and with an ID of its own, or "again" the bytes before it. Only names are printed.
    function wrote(before, ...expected) {
        const sent = Array.from(orbit.sentDecisions()), ids = new Set(sent.slice(0, before).map(text => JSON.parse(text).operation_id))
        compare(sent.length, before + expected.length, "decisions")
        expected.forEach((each, i) => {
            const text = sent[before + i], last = ids.size
            if (each === "again")
                return verify(text === sent[before + i - 1], "the same bytes")
            const [row, intent, expected_revision, reason, more] = each, body = JSON.parse(text)
            const wanted = pair(row, intent, Object.assign({expected_revision, reason, operation_id: body.operation_id}, more))
            compare(Object.keys(Object.assign({}, wanted, body)).filter(name => JSON.stringify(wanted[name]) !== JSON.stringify(body[name]) || text.split('"' + name + '":').length !== 2), [], "decision " + i)
            verify(typeof body.operation_id === "string" && /^([0-9a-f]{2}){1,113}$/.test(body.operation_id) && ids.add(body.operation_id).size === last + 1, "a new operation")
        })
    }
    function reads(count) { compare(orbit.reviewReads(), Array(count).fill('{"after_receipt_id":null}').join(" ")) }
    // Previews the selection with these answers, at least one of them ready. confirm() then gives a reason for each of these sides and confirms once.
    function propose(...answers) {
        press("reviewSelection")
        answer(body(...answers))
        shown("reviewConfirmReady")
    }
    readonly property var reasons: ({accept: "fine", reject: "spam"})
    function confirm(...sides) {
        new Set(sides).forEach(side => type(side === "accept" ? "reviewAcceptReason" : "reviewRejectReason", reasons[side]))
        press("reviewConfirmReady")
    }

    Window { id: other; width: 100; height: 100 }
    function test_B1_ready() {
        const rows = [tip(0), tip(1), tip(2), cheer(3)], sides = ["accept", "accept", "accept", "reject"], recorded = {settle: ["use_recorded_rate"]}, value = [w.value[1], "1 USD = 5/6 EUR", w.value[2], "21/5 EUR"]
        rows.forEach((row, i) => Object.assign(row, {receipt_id: ["9", "9007199254740992", "9007199254740993", "9007199254740994"][i], supporter_name: ["Ada", "Bo", "Cy", "Di"][i]}))
        open(rows)
        press("reviewMany")
        for (const i of [3, 2, 1, 0])
            press(pick(sides[i], i))
        press("reviewRecorded0")
        press("reviewInverse2")
        type("reviewRate2", "1.2000")
        propose(ready(rows[0], "accept", start, valued("5/6", "21/5", {sources: [source]})), held(rows[1], ["valuation"]), ready(rows[2], "accept", then, valued("5/6", "21/5", inverse)), ready(rows[3], "reject", award("0", "5000")))
        choosing([w.notice], rows, picked("accept", [...w.ways, w.ready, ...value, "Rate provider", "Frankfurter/ECB", "Rate date", "1 December 2026", ...startSaid]), picked("accept", [...w.ways, w.skip, ...w.blocked]),
                 picked("accept", [...w.ways, w.rate, w.ready, w.value[0], "1 EUR = 1.2000 USD", ...value, ...thenSaid]), picked("reject", [w.ready, ...effects("0:00:00", "0:00:05"), w.final]))
        asks(1, pair(rows[0], "accept", recorded), pair(rows[1], "accept"), pair(rows[2], "accept", inverse), pair(rows[3], "reject"))
        const button = item("reviewConfirmReady"), who = name => ", Name " + name + ", " + w.arrival + " " + arrived, good = "é".repeat(128), fields = ["reviewAcceptReason", "reviewRejectReason"]
        compare([orbit.nameOf(button), orbit.describe(button)], [w.confirm, "1. Accept: " + w.tip[0] + ", Amount 5.04 USD" + who("Ada") + "\n3. Accept: " + w.tip[0] + ", Amount 5.04 USD" + who("Cy") + "\n4. Reject: Twitch Cheer, Bits 250" + who("Di")])
        for (const [name, other] of [fields, [...fields].reverse()]) {
            type(other, good)
            for (const [text, fits] of [["", false], [good + "é", false], [good, true]]) {
                type(name, text)
                compare([button.enabled, orbit.describe(item(name))], [fits, text.length > 128 ? "Check the reason or shorten it." : ""])
            }
        }
        type("reviewRejectReason", "ö".repeat(128))
        asks(1, pair(rows[0], "accept", recorded), pair(rows[1], "accept"), pair(rows[2], "accept", inverse), pair(rows[3], "reject"))
        // From the press to the last answer the list cannot be read, whenever the page hears of a change.
        const {review} = win, free = [], note = () => { free.push(review.canRefresh); review.refresh() }
        review.cardChanged.connect(note)
        press("reviewConfirmReady")
        keyClick(Qt.Key_Space)
        review.confirmMany()
        const first = [rows[0], "accept", "a".repeat(64), good, recorded], second = [rows[2], "accept", "c".repeat(64), good, inverse], third = [rows[3], "reject", "d".repeat(64), "ö".repeat(128)]
        says(...report(rows, sides, [[w.wait], w.blocked, [w.ready], [w.ready]]))
        verify(!item("reviewRefresh").enabled)
        wrote(0, first)
        decide(decided(rows[0], "accept", "2000", "0", "3000"))
        says(...report(rows, sides, [startGiven, w.blocked, [w.wait], [w.ready]]))
        verify(!item("reviewRefresh").enabled)
        wrote(0, first, second)
        decide(decided(rows[2], "accept", "1000", "0", "4000"))
        const given = credit("+0:00:01", "0:00:00", "0:00:04")
        says(...report(rows, sides, [startGiven, w.blocked, given, [w.wait]]))
        wrote(0, first, second, third)
        reads(1)
        decide(decided(rows[3], "reject"))
        review.cardChanged.disconnect(note)
        verify(free.length >= 4 && !free.includes(true), "no read beside the decisions")
        const after = report(rows, sides, [startGiven, w.blocked, given, [w.done.reject]])
        says(...after, w.wait)
        reads(2)
        list([rows[1]])
        says(w.many, ...after, ...join([rows[1]], () => w.openers))
        wrote(0, first, second, third)
        // The last card of a report that is longer than the window keeps the focus in sight, whatever is answered or read.
        const four = [0, 1, 2, 3].map(i => cheer(i))
        press("reviewRefresh")
        list(four)
        select(...four.map(() => "reject"))
        propose(...four.map(row => ready(row, "reject", null)))
        confirm("reject")
        use(["reviewStep1", "reviewStep2", "reviewStep3"])
        for (const row of four) {
            decide(decided(row, "reject"))
            on("reviewStep3", "after answer " + (Number(row.contribution_id) + 1))
        }
        wrote(3, ...four.map(row => [row, "reject", mark(row), "spam"]))
        says(...report(four, four.map(() => "reject"), four.map(() => [w.done.reject])), w.wait)
        list([])
        on("reviewStep3", "after the list")
        // Behind another window the focused card stays in sight too. Once the focus has gone on to the menu, the message with Retry is.
        for (const menu of [false, true]) {
            press("reviewRefresh")
            list(four)
            select(...four.map(() => "reject"))
            propose(...four.map(row => ready(row, "reject", null)))
            confirm("reject")
            use(["reviewStep1", "reviewStep2", "reviewStep3"])
            four.slice(0, 3).forEach(row => decide(decided(row, "reject")))
            on("reviewStep3", "before the last answer")
            if (menu)
                keyClick(Qt.Key_Tab)
            const stop = menu ? "menuTimer" : "reviewStep3"
            compare(win.activeFocusItem.objectName, stop)
            other.show()
            other.requestActivate()
            tryVerify(() => !win.active)
            decide(failure("unavailable"), 503)
            const message = labels(shown("reviewPanel")).find(label => label.text === w.unsure.reject)
            const found = {top: view().contentY === 0, message: orbit.inView(message), retry: orbit.inView(item("reviewRetry")), card: orbit.inView(item("reviewStep3"))}
            other.hide()
            win.requestActivate()
            tryVerify(() => win.active)
            compare(Object.keys(found).filter(part => found[part]), menu ? ["top", "message", "retry"] : ["card"], "in sight behind another window, the focus on " + stop)
            menu ? compare(win.activeFocusItem.objectName, stop, "nobody takes the focus") : on(stop, "back in front")
            press("reviewRetry")
            decide(decided(four[3], "reject"))
            list([])
        }
    }

    function test_B2_stops() {
        const rows = [tip(0, "refund_coverage_unverified", ["settlement_review_required", "missing_rate", "paused"]), cheer(1), cheer(2)], sides = ["accept", "accept", "accept"]
        const allowed = {settle: ["paused", "accept_labelled_completion"], manual_rate: "0.7500"}, fresh = (n, i) => ("0123456789"[n] + "abc"[i]).repeat(32)
        const undecided = (status, blockers = null) => () => pair(rows[1], "accept", {status, blockers})
        const stops = [[409, () => failure("conflict"), ["The server declined this acceptance. Preview the support again if it is still listed."]], [200, undecided("held", ["ordinary"]), [w.blocked[0], "The credit is on hold."]],
            [200, undecided("finished", ["finished"]), [w.blocked[0], "The timer has already finished."]], [200, undecided("needs_resume"), ["Acceptance was interrupted."]], [200, undecided("unsupported"), ["The server cannot calculate this credit."]],
            [400, () => failure("invalid_primitive"), [w.blocked[0], "The server rejected the request or its values."]], [200, () => decided(rows[1], "accept", "0", "1000", "5000"), credit("0:00:00", "0:00:01", "0:00:05")],
            [200, () => decided(rows[1], "accept", "0", "0", "5000", "2400000"), credit("0:00:00", "0:00:00", "0:00:05", "+2.4")]]
        const preview = n => propose(ready(rows[0], "accept", start, Object.assign(valued("3/4", "189/50", {manual_rate: "0.7500"}), {expected_revision: fresh(n, 0)})),
                                     ...[1, 2].map(i => ready(rows[i], "accept", then, {expected_revision: fresh(n, i)})))
        const begin = n => {
            select(...sides)
            for (const name of ["reviewReported0", "reviewDirect0", "reviewPaused0"])
                press(name)
            type("reviewRate0", "0.7500")
            preview(n)
        }
        open(rows)
        stops.forEach(([status, text, said], n) => {
            begin(n)
            confirm("accept")
            decide(decided(rows[0], "accept", "2000", "0", "3000"))
            decide(text(), status)
            says(...report(rows, sides, [startGiven, said, [w.unsent]]), w.again, w.wait)
            wrote(2 * n, [rows[0], "accept", fresh(n, 0), "fine", allowed], [rows[1], "accept", fresh(n, 1), "fine"])
            reads(n + 2)
            list(rows)
            verify(hidden("reviewRetry", "reviewConfirmReady"))
        })
        // An edit takes the confirmation and the reasons away, also once it is undone.
        begin(8)
        for (const edit of [["reviewUnpick1", "reviewPickAccept1"], ["reviewPickReject1", "reviewPickAccept1"], ["reviewPaused0", "reviewPaused0"], []]) {
            type("reviewAcceptReason", "fine")
            verify(item("reviewConfirmReady").enabled)
            edit.length ? edit.forEach(name => press(name)) : type("reviewRate0", "0.7500")
            verify(hidden("reviewConfirmReady", "reviewAcceptReason"))
            win.review.confirmMany()
            preview(9)
            item("reviewAcceptReason").forceActiveFocus(Qt.TabFocusReason)
            keySequence(StandardKey.Undo)
            compare([item("reviewAcceptReason").text, item("reviewConfirmReady").enabled], ["", false])
        }
        wrote(2 * stops.length)
    }

    function test_B3_unclear() {
        const rows = [cheer(0), cheer(1), cheer(2)], other = side => Object.assign(decided(rows[1], side, ...(side === "accept" ? ["0", "0", "5000"] : [])), {operation_id: "00"})
        const lost = [["accept", 503, () => failure("outcome_unknown")], ["reject", 503, () => failure("unavailable")], ["accept", 200, other], ["reject", 200, other], ["reject", 200, () => "{"], ["accept", 409, () => ({code: "conflict"})],
                      ["reject", 0, () => ""], ["accept", 0, () => ""]]
        open(rows)
        lost.forEach(([side, status, text], n) => {
            const sides = ["accept", side, "accept"], before = 4 * n, unclear = [w.unsure[side], w.retry[side], ...report(rows, sides, [startGiven, [w.unclear], [w.unsent]])]
            select(...sides)
            propose(...rows.map((row, i) => ready(row, sides[i], i ? then : start)))
            confirm(...sides)
            decide(decided(rows[0], "accept", "2000", "0", "3000"))
            if (!status)
                orbit.script("negotiate", 0)
            decide(text(side), status)
            says(...unclear)
            reads(2 * n + 1)
            if (status) { // the list can be read, which settles nothing
                press("reviewRefresh")
                list(rows)
                says(w.many, ...unclear, ...join(rows, () => w.openers))
                verify(!item("reviewMany").enabled)
                press("reviewPreview2")
                verify(!item("reviewRetry").enabled && hidden("reviewReason"), "an open card locks it")
                press("reviewCalculate")
                verify(orbit.previewAnswer())
                settle()
                type("reviewReason", "fine")
                verify(!item("reviewAccept").enabled, "a ready card is locked too")
                win.review.accept()
                wrote(before + 2)
                press("reviewClose")
            } else {
                verify(!item("reviewRetry").enabled && !item("reviewRefresh").enabled, "no server")
                orbit.serve(both)
                orbit.nextAttempt()
                settle()
                list([])
                says(...unclear, "Nothing is waiting.")
            }
            reads(2 * n + 2)
            press("reviewRetry")
            says(...report(rows, sides, [startGiven, [w.wait], [w.unsent]]))
            decide(failure("invalid_primitive"), 400)
            says(...unclear)
            reads(2 * n + 2)
            press("reviewRetry")
            decide(decided(rows[1], side, ...(side === "accept" ? ["0", "0", "5000"] : [])))
            says(...report(rows, sides, [startGiven, side === "accept" ? credit("0:00:00", "0:00:00", "0:00:05") : [w.done.reject], [w.unsent]]), w.again, w.wait)
            reads(2 * n + 3)
            wrote(before, [rows[0], "accept", mark(rows[0]), "fine"], [rows[1], side, mark(rows[1]), reasons[side]], "again", "again")
            list(rows)
            verify(hidden("reviewRetry") && item("reviewMany").enabled)
        })
    }

    function test_B4_left() {
        const rows = [cheer(0), cheer(1)], sides = ["accept", "accept"], one = [rows[0], "accept", mark(rows[0]), "fine"], openers = join(rows, () => w.openers)
        const unclear = [w.unsure.accept, w.retry.accept, ...report(rows, sides, [[w.unclear], [w.unsent]])], alone = [w.unsure.accept, ...facts(rows[0]).slice(0, 8), w.retry.accept]
        const good = () => decided(rows[0], "accept", "2000", "0", "3000")
        let count = 0
        const begin = () => {
            select(...sides)
            propose(ready(rows[0], "accept", start), ready(rows[1], "accept", then))
            confirm("accept")
            wrote(count++, one)
        }
        // Only Retry sends the same bytes again. The second support is never sent.
        const again = (...said) => {
            press("reviewRetry")
            wrote(count++ - 1, one, "again")
            decide(good())
            says(...said, w.wait)
            list(rows)
        }
        const regain = served => {
            orbit.loseServer()
            settle()
            orbit.serve(served)
            orbit.nextAttempt()
            settle()
        }
        open(rows)
        for (const status of [200, 401]) {
            begin()
            press("menuTimer")
            decide(good(), status, true)
            press("menuReview")
            list(rows)
            says(w.many, ...alone, ...openers)
            again(...startGiven)
            begin()
            press("signOut")
            says(...unclear)
            verify(!item("reviewRetry").enabled, "a sign-out is on its way")
            decide(good(), status, true)
            win.review.retry()
            wrote(count - 1, one)
            verify(orbit.signOutReply(503))
            settle()
            says(...unclear)
            again(...report(rows, sides, [startGiven, [w.unsent]]), w.again)
            // It ends a retry that is out as well, here and after the page was left.
            for (const away of [false, true]) {
                const page = away ? alone : unclear
                begin()
                decide(failure("unavailable"), 503)
                if (away) {
                    press("menuTimer")
                    press("menuReview")
                    list(rows)
                }
                press("reviewRetry")
                wrote(count++ - 1, one, "again")
                const before = orbit.reviewReads()
                press("signOut")
                says(...page) // and waits for nothing
                verify(!item("reviewRetry").enabled)
                decide(good(), status, true)
                says(...page)
                compare(orbit.reviewReads(), before)
                verify(orbit.signOutReply(503), "the sign-out is still on its way")
                settle()
                press("reviewRetry")
                wrote(++count - 3, one, "again", "again")
                decide(good())
                says(...(away ? startGiven : [...report(rows, sides, [startGiven, [w.unsent]]), w.again]), w.wait)
                list(rows)
            }
        }
        begin()
        regain(single)
        list(rows)
        says(...unclear, ...openers)
        again(...report(rows, sides, [startGiven, [w.unsent]]), w.again)
        regain(both)
        list(rows)
        // Nothing of it is left in a new session, for another account or once the server withdraws the page.
        const ends = {
            renewed: () => { orbit.account(1); verify(orbit.renew()); settle() },
            other: () => {
                orbit.expireSession()
                settle()
                orbit.account(2)
                item("username").text = "v".repeat(8)
                item("password").text = "p".repeat(8)
                press("signIn")
                press("menuReview")
            },
            withdrawn: () => { regain(everything); verify(hidden("reviewPanel", "menuReview")); regain(both); press("menuReview") }
        }
        for (const [tag, end] of Object.entries(ends)) {
            begin()
            end()
            list(rows)
            plain(rows)
            verify(hidden("reviewRetry"), tag)
        }
        wrote(count)
        begin()
        orbit.close()
        open(rows)
        plain(rows)
        wrote(0)
    }

    function test_B5_denied() {
        const rows = [cheer(0), cheer(1), cheer(2)], sides = ["accept", "accept", "accept"], unpaid = held(rows[0], ["settlement"]), why = [w.skip, w.blocked[0], "Payment has not been cleared."]
        for (const status of [401, 403]) {
            open(rows)
            select(...sides)
            propose(...rows.map((row, i) => ready(row, "accept", i ? then : start)))
            confirm("accept")
            decide(decided(rows[0], "accept", "2000", "0", "3000"))
            decide("", status)
            if (status === 401)
                verify(hidden("reviewPanel", "menuReview") && shown("signIn"))
            else
                says("Only the signed-in owner can see and change this.")
            verify(hidden("reviewRetry"))
            reads(1)
            wrote(0, ...[0, 1].map(i => [rows[i], "accept", mark(rows[i]), "fine"]))
            orbit.close()
        }
        // A rejection is ready although its credit is unknown, beside an acceptance that is held.
        open(rows.slice(0, 2))
        select("accept", "reject")
        propose(unpaid, ready(rows[1], "reject", null))
        choosing([], rows.slice(0, 2), picked("accept", why), picked("reject", [w.ready, w.effects[0], w.tip[3], w.final]))
        verify(hidden("reviewAcceptReason"))
        compare(orbit.describe(item("reviewConfirmReady")), "2. Reject: Twitch Cheer, Bits 250, Name Ada, " + w.arrival + " " + arrived)
        confirm("reject")
        const only = [rows[1], "reject", mark(rows[1]), "spam"]
        wrote(0, only)
        decide(decided(rows[1], "reject"))
        says(...report(rows.slice(0, 2), ["accept", "reject"], [why.slice(1), [w.done.reject]]), w.wait)
        list([rows[0]])
        select("accept")
        press("reviewSelection")
        answer(body(unpaid))
        choosing([], [rows[0]], picked("accept", why))
        verify(hidden("reviewConfirmReady", "reviewAcceptReason", "reviewRejectReason"))
        win.review.confirmMany()
        wrote(0, only)
    }

    function test_B6_whole() {
        const rows = [cheer(0, {supporter_name: "<b>A</b>"}), tip(1), cheer(2)], sides = ["accept", "accept", "reject"], fields = ["reviewAcceptReason", "reviewRejectReason"], left = rows.slice(1)
        const preview = () => propose(ready(rows[0], "accept", start), held(rows[1], ["valuation"]), ready(rows[2], "reject", then)), one = [rows[0], "accept", mark(rows[0]), "fine"]
        const saidIn = said => {
            for (const language of ["de", "en"]) {
                choose(language, false)
                compare(texts(shown("reviewPanel")), [words[language].refresh, ...said(words[language])], language)
            }
        }
        const undo = name => {
            shown(name).forceActiveFocus(Qt.TabFocusReason)
            keySequence(StandardKey.Undo)
        }
        open(rows)
        select(...sides)
        preview()
        for (const name of fields) {
            type(name, "fine")
            type(name, "")
            undo(name)
            tryCompare(item(name), "text", "fine", 5000, "Undo brings a deleted reason back")
            type(name, "")
        }
        press("reviewManyClose")
        select(...sides)
        preview()
        for (const name of fields) {
            undo(name)
            compare(item(name).text, "", "nothing of the closed selection")
        }
        saidIn(w => [w.hint, w.preview, w.close, w.notice, ...join(rows, i => [picked("accept", [w.ready, ...effects("+0:00:02", "0:00:03", "1\n2", w)], w), picked("accept", [...w.ways, w.skip, ...w.blocked], w),
                                                                              picked("reject", [w.ready, ...effects("0:00:00", "0:00:05", "4", w), w.final], w)][i], w), w.reason.accept, w.reason.reject, w.confirm])
        // By keyboard the focus stays on the page in sight, and a second Space is nothing.
        item("reviewAcceptReason").forceActiveFocus(Qt.TabFocusReason)
        Array.from("fine").forEach(key => keyClick(key))
        keyClick(Qt.Key_Tab)
        on("reviewRejectReason")
        Array.from("spam").forEach(key => keyClick(key))
        use(["reviewConfirmReady"], "reviewStep0")
        on("reviewStep0")
        use([])
        wrote(0, one)
        compare(orbit.nameOf(item("reviewStep0")), "1. Accept: Twitch Cheer, Bits 250, Name <b>A</b>, " + w.arrival + " " + arrived + ", Please wait…")
        decide(failure("unavailable"), 503)
        on("reviewStep0")
        use([])
        use(["reviewRetry"], "reviewStep0", Qt.Key_Backtab)
        on("reviewStep0")
        use([])
        wrote(0, one, "again")
        decide(failure("unavailable"), 503)
        on("reviewStep0")
        use(["reviewRetry", "reviewRefresh"], "menuReview", Qt.Key_Backtab)
        list(left)
        whole(w => [w.many, w.unsure.accept, w.retry.accept, ...report(rows, sides, [[w.unclear], w.blocked, [w.unsent]], w), ...join(left, () => w.openers, w)], [])
        press("reviewRetry")
        decide(decided(rows[0], "accept", "0", "0", "0", "0"))
        list(left)
        saidIn(w => [w.many, ...report(rows, sides, [credit("0:00:00", "0:00:00", "0:00:00", "0", w), w.blocked, [w.unsent]], w), w.again, ...join(left, () => w.openers, w)])
        on("reviewStep0")
        use([])
        // A result in view stays there in another language, here in the colours of the system.
        const name = () => labels(shown("reviewPanel")).find(label => label.text === "<b>A</b>")
        orbit.appearanceModel().appearance = AppearanceModel.System
        scrollTo(name(), 200)
        for (const language of ["en", "de", "en"]) {
            verify(orbit.languageModel().setLanguage(language))
            settle()
            compare(orbit.look(name()), "", language)
        }
        // Two more clicks at the place of the action send nothing, before and after the answer. Retry never stands there.
        select("accept", "reject")
        propose(held(rows[1], ["valuation"]), ready(rows[2], "reject", then))
        type("reviewRejectReason", "spam")
        scrollTo(item("reviewConfirmReady"), 200)
        const place = at(item("reviewConfirmReady")), spot = Qt.point((place.x + place.right) / 2, (place.y + place.bottom) / 2), click = () => { mouseClick(win.contentItem, spot.x, spot.y); settle() }
        click()
        click()
        decide(failure("unavailable"), 503)
        click()
        wrote(0, one, "again", "again", [rows[2], "reject", mark(rows[2]), "spam"])
        for (const language of ["de", "en"]) {
            choose(language, false)
            verify(at(item("reviewRetry")).right < place.x, "another part of the page")
        }
    }
}
