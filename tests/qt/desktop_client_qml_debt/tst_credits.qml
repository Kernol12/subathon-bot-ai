// SPDX-License-Identifier: GPL-3.0-or-later
// #2114: the page Credited support of the shipped window. Rows Q1-Q6 are in the examples table of its pull request.
// OrbitCase.qml holds what the files for the main window share.
import QtQuick
import QtTest
import "../desktop_client_qml_main"

OrbitCase {
    name: "OrbitCredits"
    readonly property var offers: everything.concat("api.credited-support.v1")
    readonly property string arrival: "1 January 1970, 05:45:01 (UTC+5:45)"
    readonly property string none: "Refunds recorded: 0 · Refunded 0 EUR · Left 4.2 EUR"
    readonly property string gone: "The credited support is not available right now."
    property string machine
    function initTestCase() { machine = orbit.fixLocale(true) }
    function cleanupTestCase() { compare(orbit.fixLocale(false), machine, "the locale is back") }

    // What the server says: an anonymous Cheer, and the tip with these changes and with none, a tenth or all of it refunded.
    function cheer(receipt = "1", more = {}) {
        return Object.assign({contribution_id: receipt === "1" ? "0" : receipt, receipt_id: receipt, kind: "cheer", amount: "5", arrival_utc_ms: "1000", supporter_name: null, timed: true, actual: actual("2000", "3000")}, more)
    }
    function actual(main_added_ms, cap_loss_ms, micro_points = "2500000") { return {main_added_ms, debt_repaid_ms: "0", cap_loss_ms, micro_points} }
    function fraction(text) { return {numerator: text.split("/")[0], denominator: text.split("/")[1]} }
    function tip(step = 0, more = {}, outer = {}) {
        return cheer("1", Object.assign({kind: "tip", amount: null, supporter_name: "<b>A</b>", tip: Object.assign({amount: "4.20", currency: "EUR", settlement_reason: "refund_coverage_unverified",
            comparison_currency: "EUR", comparison_money: fraction("21/5"), history: "shown", refunds: refunds(step)}, more)}, outer))
    }
    function refunds(step, more = {}) {
        const [back, left, main, unusedMain, units, unused, offer] = [["0/1", "21/5", "0", "2000", "0", "2500000", "42e-1"], ["21/50", "189/50", "200", "1800", "250000", "2250000", "378e-2"],
                                                                      ["21/5", "0/1", "2000", "0", "2500000", "0", null]][step]
        const legs = main_removed_ms => ({main_removed_ms, restored_ms: "0", deficit_debt_ms: "0", unapplied_main_ms: "0", unapplied_restoration_ms: "0"})
        return Object.assign({position: "" + step, accepted_money: fraction(back), remaining_money: fraction(left), time: {main_ms: main, restoration_ms: "0", unused_main_ms: unusedMain, unused_restoration_ms: "0"},
            units: [{request_ordinal: "1", kind: "score", cumulative: units, unused}], timer: legs(main), timer_open: false, refusal: offer ? null : "exhausted", status: offer ? "determined" : "unavailable",
            outcome: offer ? {disposition: "applied", timer: legs(unusedMain), time_debt_ms: "0"} : null, stop: null, carry: null, offer}, more)
    }
    function page(items, next = null) { return JSON.stringify({items, next_after_receipt_id: next}) }

    // What a card says about them.
    function effects(added = "+0:00:02", limited = "0:00:03", points = "+2.5") {
        return ["Time change after the cap", added, "Time debt repaid", "0:00:00", "Time limited by the cap", limited, "Score change (points)", points]
    }
    function twitch(kind = "Cheer", count = ["Bits", "5"], name = "Unknown", lines = effects()) { return ["Twitch", kind, ...count, "Amount", "Unknown", "Name", name, "Arrival time", arrival, ...lines] }
    function paid(...last) {
        return ["StreamElements tip · Anyone can enter a name.", "Amount", "4.20 EUR", "Name", "<b>A</b>", "Arrival time", arrival, "Provider reports payment complete. Refund coverage is unverified.",
                "Comparison", "4.2 EUR", ...effects(), ...last]
    }

    function says(...expected) { compare(texts(shown("creditsPanel")), ["Refresh from start", ...expected]) }
    function reads(...marks) { compare(orbit.creditReads(), marks.map(mark => JSON.stringify({after_receipt_id: mark})).join(" ")) }
    function answer(body, status = 200, late = false) {
        verify(orbit.creditAnswer(status, body, late), "a read of the session waits, or a late one")
        settle()
    }
    function refresh(body, status) {
        press("creditsRefresh")
        answer(body, status)
    }
    function open(capabilities = offers) {
        enter({capabilities, timer: "awaiting"})
        orbit.timeZone(false)
        shown("menuCredits")
        reads()
        press("menuCredits")
        says("Please wait…")
    }

    function test_Q1_pages() {
        const big = "9007199254740993"
        enter({capabilities: everything.concat("api.credited-support.v10")})
        verify(hidden("menuCredits"))
        reads()
        orbit.close()
        open()
        answer(page([cheer(big)], big))
        says("Next page", ...twitch())
        press("creditsNext")
        reads(null, big)
        verify(win.activeFocusItem.visible && win.activeFocusItem.enabled && orbit.inView(win.activeFocusItem), "the focus stays usable")
        answer(page([cheer("9007199254740994", {kind: "gift_bundle", amount: "2", supporter_name: "Ada"}), cheer("9007199254740995", {kind: "new_subscription", amount: null}),
                     cheer("9007199254740996", {kind: "reported_resub", amount: null, supporter_name: "Ada"})]))
        says(...twitch("Gift bundle", ["Gifts", "2"], "Ada"), ...twitch("New subscription", []), ...twitch("Renewal shared in chat", [], "Ada"))
        verify(hidden("creditsNext", "creditsRetry"))
        refresh(page([]))
        says("Nothing has been credited yet.")
        reads(null, big, null)
    }

    function test_Q2_tip() {
        open()
        answer(page([tip()]))
        says(...paid(none))
        compare(labels(item("creditsPanel")).filter(label => label.textFormat !== Text.PlainText), [])
    }

    function test_Q3_refunds() {
        const unknown = {history: "unavailable", refunds: undefined}
        open()
        answer(page([tip()]))
        for (const [body, ...last] of [[tip(1), "Refunds recorded: 1 · Refunded 0.42 EUR · Left 3.78 EUR"], [tip(2), "Refunds recorded: 2 · Refunded 4.2 EUR · Left 0 EUR"], [tip(0, unknown), "History", "Unknown"],
                                       [tip(0, {history: "reversed", refunds: undefined}), "Another reversal prevents a balance from being shown."]]) {
            refresh(page([body]))
            says(...paid(...last))
        }
        refresh(page([tip(0, Object.assign({amount: "0.40", currency: "USD", settlement_reason: "unclassified", comparison_money: fraction("1/3")}, unknown), {timed: false, actual: actual("0", "0")}),
                      cheer("2", {actual: actual("0", "0")}), cheer("3", {actual: actual("0", "9223372036854775808", "-2500000")})]))
        says("StreamElements tip · Anyone can enter a name.", "Amount", "0.40 USD", "Name", "<b>A</b>", "Arrival time", arrival, "Payment status", "Unknown", "Comparison", "0.333333… EUR",
             "This credit had no time component.", "Score change (points)", "+2.5", "History", "Unknown",
             ...twitch("Cheer", ["Bits", "5"], "Unknown", effects("0:00:00", "0:00:00")), ...twitch("Cheer", ["Bits", "5"], "Unknown", effects("0:00:00", "9223372036854775808 ms", "-2.5")))
    }

    function test_Q4_damaged() {
        const second = (more, receipt_id = "2") => [cheer(), tip(0, more, {receipt_id})], good = page(second(), "2"), many = count => page(Array.from({length: count}, (_, i) => cheer("" + (i + 1))))
        const key = '"remaining_money":', fine = ["Next page", ...twitch(), ...paid(none)]
        open()
        answer(good)
        says(...fine)
        for (const [tag, body] of Object.entries({duplicate: page(second({}, "1"), "1"), number: page(second({}, 2), "2"), extra: page(second({refunds: refunds(0, {more: null})}), "2"),
                missing: page(second({refunds: undefined}), "2"), zero: page(second({refunds: refunds(0, {remaining_money: fraction("21/0")})}), "2"), continuation: page(second(), "1"),
                twice: good.replace(key, key + '{"numerator":"21","denominator":"5"},' + key), rows: many(17), bytes: good.padEnd(65537)})) {
            refresh(body)
            compare(texts(item("creditsPanel")), ["Refresh from start", "Retry", gone], tag)
            refresh(good.padEnd(65536))
            says(...fine)
        }
        refresh(many(16))
        compare(labels(item("creditsPanel")).filter(label => label.text === "Cheer").length, 16)
    }

    function test_Q5_lost() {
        const later = page([cheer("2")]), marks = [null, "1", "1", "1"]
        open()
        answer(page([tip()], "1"))
        press("creditsNext")
        orbit.script("negotiate", 0)
        answer("", 0)
        says(gone)
        verify(!item("creditsRefresh").enabled)
        orbit.serve(offers)
        orbit.nextAttempt()
        settle()
        for (const [sent, body, status, ...said] of [[2, "", 503, "Retry", gone], [3, later, 200, ...twitch()]]) {
            says("Retry", gone)
            reads(...marks.slice(0, sent))
            press("creditsRetry")
            reads(...marks.slice(0, sent + 1))
            answer(body, status)
            says(...said)
        }
        // The page is left, or the person signs out and another account signs in. The late answer comes last.
        for (const [account, status] of [[0, 200], [0, 401], [1, 200], [2, 401]]) {
            press("creditsRefresh")
            press(account ? "signOut" : "menuTimer")
            if (account) {
                verify(orbit.signOutReply(200))
                settle()
                orbit.account(account)
                item("username").text = "uab"[account].repeat(8) // never the name before
                item("password").text = "p".repeat(8)
                press("signIn")
            }
            press("menuCredits")
            answer(later) // of the new read
            answer(status === 200 ? page([tip()]) : "", status, true)
            says(...twitch())
            marks.push(null, null)
            reads(...marks)
        }
        for (const [status, body, said] of [[400, '{"code":"invalid_primitive","correlation_id":null}', "The server rejected the request or its values."], [403, "", "Only the signed-in owner can see and change this."]]) {
            refresh(body, status)
            says(said)
            refresh(later)
        }
        refresh("", 401)
        verify(hidden("creditsPanel", "menuCredits") && shown("signIn"))
    }

    // Q7. A page that the server withdrew does not open again by itself once it is offered again.
    function test_Q7_withdrawn_data() {
        return [{tag: "credits", menu: "menuCredits", title: "Credited support", offer: "api.credited-support.v1", reads: () => orbit.creditReads(), answer: body => orbit.creditAnswer(200, body)},
                {tag: "held", menu: "menuReview", title: "Held support", offer: "api.contribution-review.v1", reads: () => orbit.reviewReads(), answer: body => orbit.reviewAnswer(200, body)}]
    }
    function test_Q7_withdrawn(row) {
        const all = everything.concat(row.offer), read = '{"after_receipt_id":null}', now = () => [shown("pageTitle").text, !hidden(row.menu), row.reads()]
        enter({capabilities: all})
        press(row.menu)
        verify(row.answer(page([])), "a read of the session waits")
        compare(now(), [row.title, true, read])
        for (const [served, offered] of [[everything, false], [all, true]]) {
            orbit.loseServer()
            settle()
            orbit.serve(served)
            orbit.nextAttempt()
            settle()
            compare(now(), ["Timer", offered, read], offered ? "offered again" : "withdrawn")
        }
        press(row.menu)
        compare(now(), [row.title, true, read + " " + read])
    }

    function test_Q6_whole() {
        const words = {en: ["Credited support", "Refresh from start", ...paid(none)],
            de: ["Gutgeschrieben", "Von vorn aktualisieren", "StreamElements-Tip · Jeder kann einen Namen angeben.", "Betrag", "4.20 EUR", "Name", "<b>A</b>", "Eingangszeit", arrival,
                 "Der Anbieter meldet die Zahlung als abgeschlossen. Ob Erstattungen erfasst werden, ist ungeklärt.", "Vergleich", "4.2 EUR", "Zeitänderung nach Begrenzung", "+0:00:02", "Getilgte Zeitschuld", "0:00:00",
                 "Zeit durch Höchstzeit begrenzt", "0:00:03", "Änderung des Punktestands (Punkte)", "+2.5", "Erfasste Rückerstattungen: 0 · Erstattet 0 EUR · Übrig 4.2 EUR"]}
        const foot = ["Timer", "Milestones", "Connections", "Review", "Credits", "Links", "TimeSettings", "Rules", "Server", "Time", "TimeState"].map(name => "menu" + name)
            .concat("signOut", "signOutMessage", "appearanceSystem", "languageChoice")
        open(offers.concat("api.overlay-links.v1", "api.setup-time.v1", "api.setup-rules.v1", "api.contribution-review.v1"))
        answer(page([tip()]))
        press("signOut")
        verify(orbit.signOutReply(503))
        item("menuServer").forceActiveFocus(Qt.TabFocusReason)
        for (let i = 0; i < 9 && !item("creditsRefresh").activeFocus; ++i)
            keyClick(Qt.Key_Tab)
        verify(item("creditsRefresh").activeFocus && marked(item("creditsRefresh")), "reached by Tab, with its mark")
        keyClick(Qt.Key_Space)
        settle()
        compare(win.activeFocusItem.objectName, "menuCredits")
        answer(page([tip()]))
        reads(null, null)
        for (const [language, [title, ...said]] of Object.entries(words)) {
            for (const darkTheme of [false, true]) {
                choose(language, darkTheme)
                const entry = shown("menuCredits"), stops = foot.map(shown), panel = shown("creditsPanel"), sizes = labels(panel).map(label => label.font.pixelSize)
                compare([entry.text, orbit.nameOf(entry), orbit.tabOf(entry), shown("pageTitle").text, texts(panel)], [title, title, "chosen", title, said])
                verify(stops.every((stop, i) => orbit.inView(stop) && (!i || at(stop).y >= at(stops[i - 1]).bottom)), "the menu, one below the other")
                for (const scale of [1, 1.5]) {
                    labels(panel).forEach((label, i) => label.font.pixelSize = Math.round(sizes[i] * scale))
                    legible(panel, ...said)
                    compare(labels(panel).filter(label => orbit.nameOf(label.parent.contentItem === label ? label.parent : label) !== label.text), [])
                    const spots = labels(panel).map(at)
                    verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
                    compare(view().contentWidth, view().width, "no scrolling sideways")
                    frame("credits-" + scale * 100, panel, language, darkTheme)
                }
                labels(panel).forEach((label, i) => label.font.pixelSize = sizes[i])
            }
        }
    }

    // #1599: the refunds of one tip. Rows R2-R10 are in the examples table of its pull request.
    readonly property var both: offers.concat("api.support-refund.v1")
    readonly property string zero: "0:00:00"
    readonly property string denied: "Only the signed-in owner can see and change this."
    // What the server says: the two refunds of the tip, each recorded at 5000 and with these changes.
    function legs(main_removed_ms, restored_ms = "0", deficit_debt_ms = "0", unapplied_main_ms = "0", unapplied_restoration_ms = "0") {
        return {main_removed_ms, restored_ms, deficit_debt_ms, unapplied_main_ms, unapplied_restoration_ms}
    }
    function wanted(main_ms, units, restoration_ms = "0") { return {time: {main_ms, restoration_ms}, units: [{request_ordinal: "1", kind: "score", units}]} }
    function refund(position, more = {}) {
        const [amount, refund_receipt_id, policy, main, units] = {"1": ["0.42", "2", "stop_at_zero", "200", "250000"], "2": ["378e-2", "3", "carry_time_debt", "1800", "2250000"]}[position]
        return Object.assign({contribution_id: "0", receipt_id: "1", amount, currency: "EUR", position, refund_receipt_id, recorded_utc_ms: "5000", source: "owner_report", actor: "you", reason: "checked", policy,
                              asked: wanted(main, units), disposition: "applied", timer: legs(main), time_debt_ms: "0"}, more)
    }
    function history(entry, resolution = null) { return JSON.stringify({entry, resolution}) }

    // What the page says about them.
    function moved(removed, restored = zero, added = zero, left = zero, kept = zero) {
        return "Removed " + removed + " · Debt restored " + restored + " · New debt " + added + " · Not removed " + left + " · Not restored " + kept
    }
    function debt(duration = zero) { return "Outstanding time debt: " + duration + "." }
    function asked(main, points, restore = zero) { return ["Requested: remove " + main + " · restore time debt " + restore, "Points removed " + points] }
    function head(number, amount, when = "1 January 1970, 05:45:05 (UTC+5:45)") { return "Refund " + number + " · " + amount + " · " + when }
    function mine(choice, reason = "checked") { return ["You recorded this refund. Reason", reason, "Choice at recording", choice] }
    readonly property var spent: paid("Refunds recorded: 2 · Refunded 4.2 EUR · Left 0 EUR")
    readonly property var first: [head(1, "0.42 EUR"), ...mine("Remove, stop at zero"), ...asked("0:00:00.200", "0.25"), "Applied", moved("0:00:00.200"), debt()]
    readonly property var second: [head(2, "3.78 EUR"), ...mine("Remove, keep the rest as time debt"), ...asked("0:00:01.800", "2.25"), "Applied", moved("0:00:01.800"), debt()]

    // Every read of them as the pair and the position, whatever the order of the members.
    function pasts(...expected) {
        const sorted = object => JSON.stringify(Object.entries(object).sort())
        compare(Array.from(orbit.refundReads()).map(body => sorted(JSON.parse(body))), expected.map(([contribution_id, receipt_id, position]) => sorted({contribution_id, receipt_id, position})))
    }
    // Opens the refunds of the first card, which says this.
    function past(card, body, status) {
        shown("refundHistory0")
        says(...card, "History")
        press("refundHistory0")
        says("Close", "Please wait…", ...card)
        verify(!item("creditsRefresh").enabled)
        if (body !== undefined)
            answer(body, status)
    }
    function regain(served) {
        orbit.loseServer()
        settle()
        orbit.serve(served)
        orbit.nextAttempt()
        settle()
    }

    function test_R2_steps() {
        open(both)
        answer(page([tip(2)]))
        past(spent, history(refund("2")))
        says("Earlier refund", "Close", ...spent, ...second)
        press("refundEarlier")
        answer(history(refund("1")))
        says("Close", ...spent, ...first)
        refresh(history(refund("2")))
        says("Earlier refund", "Close", ...spent, ...second)
        pasts(["0", "1", "0"], ["0", "1", "1"], ["0", "1", "0"])
        compare(labels(item("creditsPanel")).filter(label => label.textFormat !== Text.PlainText), [])
        reads(null)
        // A reason can be this one character, which the server sends as it is.
        const mark = "\ufeff", body = history(refund("2", {reason: mark}))
        verify(body.includes('"' + mark + '"'))
        refresh(body)
        says("Earlier refund", "Close", ...spent, second[0], ...mine("Remove, keep the rest as time debt", mark), ...second.slice(5))
    }

    // The choice has no effect on a tip without time, so its refund does not name it, whoever made it.
    function untimed(heading) {
        const all = texts(item("creditsPanel"))
        compare([all.slice(-4), all.filter(text => ["Choice at recording", "Remove, stop at zero", "Remove, keep the rest as time debt"].includes(text))],
                [[heading, "You recorded this refund. Reason", "checked", "This credit had no time component."], []])
    }

    function test_R3_untimed_and_unknown() {
        const whole = "5039999999999999999", name = "StreamElements tip · Anyone can enter a name.", usd = more => Object.assign({currency: "USD", comparison_currency: "EUR"}, more)
        const about = (amount, comparison, ...last) => [name, "Amount", amount, "Name", "<b>A</b>", "Arrival time", arrival, "Provider reports payment complete. Refund coverage is unverified.", "Comparison", comparison, ...last]
        const less = refunds(2, {position: "1", accepted_money: fraction(whole + "/1000000000000000000"), time: null, units: [], timer: legs("0")})
        open(both)
        answer(page([tip(2, usd({amount: "5.039999999999999999", comparison_money: fraction(whole + "/1200000000000000000"), refunds: less}), {timed: false, actual: actual("0", "0", "0")})]))
        past(about("5.039999999999999999 USD", "4.199999… EUR", "This credit had no time component.", "Score change (points)", "0", "Refunds recorded: 1 · Refunded 5.039999… USD · Left 0 USD"),
             history(refund("2", {amount: whole + "e-18", currency: "USD", position: "1", refund_receipt_id: "2", asked: {time: null, units: []}, disposition: null, timer: null})))
        untimed(head(1, "5.039999… USD"))
        press("refundClose")
        refresh(page([tip(0, usd({amount: "5.04", history: "unavailable", refunds: undefined}))]))
        past(about("5.04 USD", "4.2 EUR", ...effects(), "History", "Unknown"),
             history(refund("1", {amount: "5.04", currency: "USD", source: "unknown", actor: null, reason: null, policy: null, asked: wanted("2000", "2500000"), timer: legs("2000")})))
        compare(texts(item("creditsPanel")).slice(-7), [head(1, "5.04 USD"), "Origin unknown.", ...asked("0:00:02", "2.5"), "Applied", moved("0:00:02"), debt()])
    }

    function test_R4_none() {
        const card = paid(none)
        card.splice(card.indexOf("Arrival time"), 2, "Arrival time (UTC ms)", "-2000")
        open(both)
        answer(page([tip(0, {}, {arrival_utc_ms: "-2000"})]))
        past(card, history(null))
        says("Close", "Preview refund", "No refunds recorded.", ...card)
        refresh(history(refund("1", {amount: "0.00000001", recorded_utc_ms: "-1", actor: "another_owner", asked: wanted("0", "0"), timer: legs("0")})))
        says("Close", "Preview refund", ...card, head(1, "0.00000001 EUR", "-1 ms"), "Another owner recorded this refund. Reason", "checked", "Choice at recording", "Remove, stop at zero", ...asked(zero, "0"), "Applied", moved(zero), debt())
        press("refundClose")
        says(...card, "History")
        pasts(["0", "1", "0"], ["0", "1", "0"])
        reads(null)
    }

    function test_R5_held() {
        const held = {amount: "4.20", source: "unknown", actor: null, reason: null, policy: null, asked: wanted("2000", "2500000", "1000"), disposition: "held", timer: legs("0", "0", "0", "2000", "1000")}
        const waits = [head(1, "4.20 EUR"), "Origin unknown.", ...asked("0:00:02", "2.5", "0:00:01"), "Time change pending.", moved(zero, zero, zero, "0:00:02", "0:00:01"), debt()], card = paid(none)
        card[card.indexOf("Time debt repaid") + 1] = "0:00:01"
        open(both)
        answer(page([tip(0, {refunds: refunds(0, {time: {main_ms: "0", restoration_ms: "0", unused_main_ms: "2000", unused_restoration_ms: "1000"}, outcome: {disposition: "applied", timer: legs("2000", "1000"), time_debt_ms: "1000"}})},
                         {actual: Object.assign(actual("2000", "3000"), {debt_repaid_ms: "1000"})})]))
        past(card, history(refund("1", held)))
        says("Close", "Preview refund", ...card, ...waits)
        refresh(history(refund("1", held), {disposition: "applied", timer: legs("500", "1000", "1500"), time_debt_ms: "2500"}))
        says("Close", "Preview refund", ...card, ...waits, "Later time change", "Applied", moved("0:00:00.500", "0:00:01", "0:00:01.500"), debt("0:00:02.500"))
        refresh(history(refund("1", held), {disposition: "finished", timer: legs("0", "0", "0", "2000", "1000"), time_debt_ms: "0"}))
        says("Close", "Preview refund", ...card, ...waits, "Later time change", "The timer has already finished.", moved(zero, zero, zero, "0:00:02", "0:00:01"), debt())
    }

    function test_R6_lost() {
        const later = page([tip(0, {}, {contribution_id: "1", receipt_id: "2"})]), ask = ["1", "2", "0"], card = paid(none)
        open(both)
        answer(page([cheer()], "1"))
        press("creditsNext")
        answer(later)
        past(card)
        orbit.script("negotiate", 0)
        answer("", 0)
        says(gone)
        orbit.serve(both)
        orbit.nextAttempt()
        settle()
        says("Retry", gone)
        reads(null, "1")
        pasts(ask)
        press("creditsRetry")
        answer(later)
        reads(null, "1", "1")
        pasts(ask)
        past(card, "", 503)
        says("Close", gone, ...card)
        refresh('{"code":"invalid_primitive","correlation_id":null}', 400)
        says("Close", "The server rejected the request or its values.", ...card)
        refresh("", 403)
        says(denied)
        pasts(ask, ask, ask, ask)
        reads(null, "1", "1")
        refresh(later)
        reads(null, "1", "1", null)
        past(card, "", 401)
        verify(hidden("creditsPanel", "menuCredits") && shown("signIn"))
    }

    function test_R7_late() {
        const states = {1: [tip(1), paid("Refunds recorded: 1 · Refunded 0.42 EUR · Left 3.78 EUR"), ["Close", "Preview refund"], first], 2: [tip(2), spent, ["Earlier refund", "Close"], second]}
        let last = history(null)
        open(both)
        answer(page([tip()]))
        past(paid(none), last)
        // The page is left, or the person signs out and another account signs in. The late answer comes last. A late
        // report is older than the one that was read since.
        for (const [account, status, count] of [[0, 200, 1], [0, 401, 1], [1, 200, 2], [2, 401, 2]]) {
            const [fresh, card, buttons, report] = states[count], before = last
            last = history(refund("" + count))
            press("creditsRefresh")
            press(account ? "signOut" : "menuTimer")
            if (account) {
                verify(orbit.signOutReply(200))
                settle()
                orbit.account(account)
                item("username").text = "uab"[account].repeat(8) // never the name before
                item("password").text = "p".repeat(8)
                press("signIn")
            }
            press("menuCredits")
            answer(page([fresh]))
            past(card, last)
            answer(status === 200 ? before : "", status, true)
            says(...buttons, ...card, ...report)
        }
        reads(null, null, null, null, null)
    }

    function test_R8_withdrawn() {
        const card = paid(none), one = ["0", "1", "0"], title = () => shown("pageTitle").text
        open(offers.concat("api.support-refund.v10"))
        answer(page([tip()]))
        says(...card)
        orbit.close()
        open(both)
        answer(page([cheer()]))
        says(...twitch())
        refresh(page([tip()]))
        past(card, history(refund("1")))
        for (const [served, ...button] of [[offers], [both, "History"]]) { // the refunds alone
            regain(served)
            says("Retry", gone)
            compare(title(), "Credited support")
            press("creditsRetry")
            answer(page([tip()]))
            says(...card, ...button)
            pasts(one)
        }
        past(card, history(refund("1")))
        for (const served of [everything.concat("api.support-refund.v1"), both]) { // then the page
            regain(served)
            compare([title(), hidden("menuCredits"), hidden("creditsPanel")], ["Timer", served !== both, true])
        }
        press("menuCredits")
        answer(page([tip()]))
        pasts(one, one)
        past(card, history(refund("1")))
        pasts(one, one, one)
        reads(null, null, null, null, null)
    }

    function test_R9_damaged() {
        const without = {time: null, units: []}, good = history(refund("2"))
        open(both)
        answer(page([tip(2)]))
        past(spent, good)
        for (const [tag, body] of Object.entries({pair: history(refund("1", {contribution_id: "1"})), position: good, amount: history(refund("1", {amount: "0"})),
                actor: history(refund("1", {source: "unknown", reason: null, policy: null})), number: history(refund("1", {asked: wanted("200", 250000)})),
                basis: history(refund("1", {asked: Object.assign(wanted("200", "250000"), {time: null}), disposition: null, timer: null})), resolution: history(refund("1"), {disposition: "applied", timer: legs("200"), time_debt_ms: "0"}), none: history(null),
                escape: history(refund("1", {reason: "@"})).replace("@", "\\\ufeff")})) {
            press("refundEarlier")
            answer(body)
            compare(texts(item("creditsPanel")), ["Refresh from start", "Close", gone, ...spent], tag)
            refresh(good)
            says("Earlier refund", "Close", ...spent, ...second)
        }
        // A timer without a time, on a tip that has neither.
        press("refundClose")
        refresh(page([tip(0, {history: "unavailable", refunds: undefined}, {timed: false, actual: actual("0", "0", "0")})]))
        press("refundHistory0")
        answer(history(refund("1", {asked: without, disposition: null})))
        compare([texts(item("creditsPanel")).slice(0, 3), texts(item("creditsPanel")).includes(first[0])], [["Refresh from start", "Close", gone], false])
        refresh(history(refund("1", {asked: without, disposition: null, timer: null})))
        untimed(first[0])
    }

    function test_R10_whole() {
        const reason = "<b>A</b> {amount}", body = history(refund("2", {reason})), when = "1 January 1970, 05:45:05 (UTC+5:45)"
        const words = {en: [["Refresh from start", "Earlier refund", "Close"], [second[0], ...mine("Remove, keep the rest as time debt", reason), ...second.slice(5)]],
            de: [["Von vorn aktualisieren", "Frühere Rückerstattung", "Schließen"], ["Rückerstattung 2 · 3.78 EUR · " + when, "Sie haben diese Rückerstattung erfasst. Begründung", reason, "Auswahl bei der Erfassung", "Abziehen, Rest als Zeitschuld behalten",
                 "Angefordert: 0:00:01.800 abziehen · 0:00:00 Zeitschuld wiederherstellen", "Abgezogene Punkte 2.25", "Angewendet",
                 "Abgezogen 0:00:01.800 · Zeitschuld wiederhergestellt 0:00:00 · Neue Zeitschuld 0:00:00 · Nicht abgezogen 0:00:00 · Nicht wiederhergestellt 0:00:00", "Offene Zeitschuld: 0:00:00."]]}
        const foot = ["Server", "Time", "TimeState"].map(name => "menu" + name).concat("signOut", "signOutMessage", "appearanceSystem", "languageChoice")
        const reach = name => {
            item("menuServer").forceActiveFocus(Qt.TabFocusReason)
            for (let i = 0; i < 12 && !item(name).activeFocus; ++i)
                keyClick(Qt.Key_Tab)
            verify(item(name).activeFocus && marked(item(name)), "reached by Tab, with its mark: " + name)
            keyClick(Qt.Key_Space)
            settle()
            compare([win.activeFocusItem.objectName, win.activeFocusItem.visible, win.activeFocusItem.enabled, orbit.inView(win.activeFocusItem)], ["menuCredits", true, true, true], "after " + name)
        }
        open(both.concat("api.overlay-links.v1", "api.setup-time.v1", "api.setup-rules.v1", "api.contribution-review.v1"))
        answer(page([tip(2)]))
        press("signOut")
        verify(orbit.signOutReply(503))
        shown("refundHistory0")
        compare(names(["refundHistory0"]), ["History"])
        reach("refundHistory0")
        answer(body)
        for (const [language, [buttons, said]] of Object.entries(words)) {
            for (const darkTheme of [false, true]) {
                choose(language, darkTheme)
                const stops = foot.map(shown), panel = shown("creditsPanel"), all = texts(panel), sizes = labels(panel).map(label => label.font.pixelSize)
                compare([all.slice(0, 3), all.slice(-said.length), all.length], [buttons, said, 3 + spent.length + said.length])
                verify(stops.every((stop, i) => orbit.inView(stop) && (!i || at(stop).y >= at(stops[i - 1]).bottom)), "the foot of the menu, one below the other")
                for (const scale of [1, 1.5]) {
                    labels(panel).forEach((label, i) => label.font.pixelSize = Math.round(sizes[i] * scale))
                    legible(panel, ...all)
                    compare(labels(panel).filter(label => orbit.nameOf(label.parent.contentItem === label ? label.parent : label) !== label.text), [])
                    const spots = labels(panel).map(at)
                    verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
                    compare(view().contentWidth, view().width, "no scrolling sideways")
                    frame("refund-tip-" + scale * 100, panel, language, darkTheme)
                    frame("refund-" + scale * 100, labels(panel).find(label => label.text === said[0]), language, darkTheme)
                }
                labels(panel).forEach((label, i) => label.font.pixelSize = sizes[i])
            }
        }
        reach("refundClose")
        compare(texts(shown("creditsPanel")).length, 2 + spent.length)
    }

    // #1599 part 3A: the preview of a refund of this tip. Rows P2-P10 are in the examples table of its pull request.
    readonly property string large: "The result is too large."
    readonly property string failed: "Preview unavailable. Refresh the list or try again later."
    // What the server says to one: that all of the 2 s and 2.5 points can be taken, with these changes.
    function projected(timer, time_debt_ms = "0", disposition = "applied") { return {disposition, timer, time_debt_ms} }
    function preview(amount, more = {}) {
        const body = Object.assign({contribution_id: "0", receipt_id: "1", amount, currency: "EUR", position: "0", accepted_money: fraction("0/1"), remaining_money: fraction("21/5"), asked: wanted("2000", "2500000"),
                                    refusal: null, status: "determined", outcome: projected(legs("2000")), stop: null, carry: null}, more)
        return JSON.stringify(Object.assign(body, {expected_revision: body.status === "determined" || body.stop || body.carry ? "0".repeat(64) : null}))
    }
    function choice(amount, stop, carry) { return preview(amount, {status: "choice_required", outcome: null, stop, carry}) }
    function tenth(more = {}) { return preview("0.42", Object.assign({asked: wanted("200", "250000"), outcome: projected(legs("200"))}, more)) }

    // What the page says about it, all below the proof that the tip has no refund.
    function quote(amount, left = "4.2 EUR", back = "0 EUR", number = 0) { return ["Refunds recorded: " + number + " · Refunded " + back + " · Left " + left, "If recorded now · " + amount] }
    function wants(main, points) { return ["Requested: remove " + main + " · restore time debt " + zero, "Points to remove " + points] }
    readonly property var small: [...quote("0.42 EUR"), ...wants("0:00:00.200", "0.25"), "Would apply", moved("0:00:00.200"), debt()]
    function plans(lines, card = paid(none), currency = "EUR") {
        says("Close", "No refunds recorded.", ...card, "Preview only. No refund is recorded and no money is sent. Time and debt can still change.", "Amount (" + currency + ")", "Reason (needed to record)", "Calculate", "Preview full remainder", ...lines)
    }
    function asks(...amounts) {
        const sorted = object => JSON.stringify(Object.entries(object).sort())
        compare(Array.from(orbit.refundPreviews()).map(body => sorted(JSON.parse(body))), amounts.map(([amount, currency = "EUR"]) => sorted({contribution_id: "0", receipt_id: "1", amount, currency})))
    }
    function usual() { verify(win.activeFocusItem.visible && win.activeFocusItem.enabled && orbit.inView(win.activeFocusItem), "the focus stays usable") }
    function type(text) {
        item("refundAmount").text = text
        settle()
    }
    function ask(text) {
        type(text)
        press("refundCalculate")
    }
    // Opens the preview of the first tip, which has no refund and says this.
    function plan(card = paid(none), currency = "EUR") {
        past(card, history(null))
        shown("refundPreview")
        press("refundPreview")
        plans([], card, currency)
        compare([win.activeFocusItem.objectName, item("refundAmount").text], ["refundAmount", ""])
    }

    function test_P2_partial() {
        const usable = () => ["refundCalculate", "refundFull", "creditsRefresh", "refundClose"].filter(name => item(name).enabled)
        open(both)
        answer(page([tip()]))
        plan()
        compare(usable(), ["refundFull", "creditsRefresh", "refundClose"])
        ask("0.42")
        plans(["Please wait…"])
        compare([usable(), item("refundAmount").readOnly], [["refundClose"], true])
        item("refundCalculate").clicked() // a second press from before the lock
        settle()
        asks(["0.42"])
        usual()
        answer(tenth())
        plans(small)
        compare(labels(item("creditsPanel")).filter(label => label.textFormat !== Text.PlainText && !["Amount (EUR)", "Reason (needed to record)"].includes(label.text)), [])
        type("0.4")
        plans([])
        asks(["0.42"])
        reads(null)
        pasts(["0", "1", "0"])
    }

    function test_P3_typed() {
        const words = {en: [".", ",", "1,000.00", "Enter an amount above zero, for example 4.20, without spaces or thousands separators.", "If recorded now · 0.420 EUR"],
                      de: [",", ".", "1.000,00", "Geben Sie einen Betrag über null ein, zum Beispiel 4,20, ohne Leerzeichen und Tausendertrennzeichen.", "Wenn jetzt erfasst · 0.420 EUR"]}
        const state = problem => [texts(shown("creditsPanel")).includes(problem), item("refundCalculate").enabled]
        open(both)
        answer(page([tip()]))
        plan()
        for (const [language, [sign, other, grouped, problem, quoted]] of Object.entries(words)) {
            choose(language, false)
            compare([item("refundAmount").text, ...state(problem)], ["", false, false], "untouched")
            ask("0" + sign + "420")
            answer(tenth({amount: "0.420"}))
            verify(texts(shown("creditsPanel")).includes(quoted))
            for (const typed of ["0", "-1", "", " ", "1 000", "4" + sign + "20 ", "1".repeat(257), "1e257", "1" + other + "5", grouped, "01", sign + "5"]) {
                type(typed)
                compare(state(problem), [true, false], typed)
            }
            for (const typed of ["1".repeat(256), "1e256", "1" + sign + "5E-3"]) {
                type(typed)
                compare(state(problem), [false, true], typed)
            }
        }
        asks(["0.420"], ["0.420"])
        reads(null)
        pasts(["0", "1", "0"])
    }

    function test_P4_choice() {
        const stop = projected(legs("1000", "0", "0", "1000")), carry = projected(legs("1000", "0", "1000"), "1000")
        open(both)
        answer(page([tip()]))
        plan()
        type("1")
        for (const [first, second] of [[stop, carry], [stop, null], [null, null]]) {
            press("refundFull")
            compare(item("refundAmount").text, "")
            answer(choice("42e-1", first, second))
            plans([...quote("4.2 EUR"), ...wants("0:00:02", "2.5"), "Remove, stop at zero", ...(first ? ["Would apply", moved("0:00:01", zero, zero, "0:00:01"), debt()] : [large]),
                   "Remove, keep the rest as time debt", ...(second ? ["Would apply", moved("0:00:01", zero, "0:00:01"), debt("0:00:01")] : [large])])
        }
        asks(["42e-1"], ["42e-1"], ["42e-1"])
        reads(null)
        pasts(["0", "1", "0"])
    }

    function test_P5_untimed_and_others() {
        const whole = "5039999999999999999", left = fraction(whole + "/1000000000000000000"), usd = "5.039999… USD", without = {time: null, units: []}
        const card = [...paid().slice(0, 9), "4.199999… EUR", "This credit had no time component.", "Score change (points)", "0", "Refunds recorded: 0 · Refunded 0 USD · Left " + usd]
        card[2] = "5.039999999999999999 USD"
        open(both)
        answer(page([tip(0, {amount: "5.039999999999999999", currency: "USD", comparison_money: fraction(whole + "/1200000000000000000"),
                             refunds: refunds(0, {remaining_money: left, time: null, units: [], timer: legs("0"), outcome: null, offer: whole + "e-18"})}, {timed: false, actual: actual("0", "0", "0")})]))
        plan(card, "USD")
        press("refundFull")
        answer(preview(whole + "e-18", {currency: "USD", remaining_money: left, asked: without, outcome: null}))
        plans([...quote(usd, usd, "0 USD"), "This credit had no time component."], card, "USD")
        press("refundClose")
        const counted = wanted("2000", "2500000"), whole_count = {request_ordinal: "3", kind: "whole_count"}
        refresh(page([tip(0, {refunds: refunds(0, {units: [...refunds(0).units, Object.assign({cumulative: "0", unused: "1"}, whole_count)]})})]))
        plan()
        const kept = legs("0", "0", "0", "2000"), effects = [moved(zero, zero, zero, "0:00:02"), debt()]
        counted.units.push(Object.assign({units: "1"}, whole_count))
        for (const [more, ...said] of [[{outcome: projected(kept, "0", "held")}, "Time change pending.", ...effects], [{outcome: projected(kept, "0", "finished")}, "The timer has already finished.", ...effects],
                                       [{status: "unavailable", outcome: null}, failed], [{status: "debt_overflow", outcome: null}, large]]) {
            ask("4.20")
            answer(preview("4.20", Object.assign({asked: counted}, more)))
            plans([...quote("4.20 EUR"), ...wants("0:00:02", "2.5"), "Count to remove 1", ...said])
        }
        asks([whole + "e-18", "USD"], ["4.20"], ["4.20"], ["4.20"], ["4.20"])
    }

    function test_P6_refused() {
        const all = {position: "1", accepted_money: fraction("21/5"), remaining_money: fraction("0/1")}
        open(both)
        answer(page([tip()]))
        plan()
        for (const [amount, refusal, said, more, ...balance] of [["4.21", "exceeds_remaining", "The amount exceeds what is left."], ["0.01", "resource_limit", "A server limit was reached."], ["0.02", "exhausted", "Nothing is left to record.", all, "0 EUR", "4.2 EUR", 1],
                ["0.03", "wrong_currency", "The currency does not match this tip."], ["0.04", "original_time_overflow", large], ["0.05", "target_out_of_range", large], ["0.06", "score_overflow", large]]) {
            ask(amount)
            answer(preview(amount, Object.assign({asked: null, refusal, status: "unavailable", outcome: null}, more)))
            plans([...quote(amount + " EUR", ...balance), said])
        }
    }

    function test_P7_damaged() {
        const short = legs("200")
        delete short.restored_ms
        open(both)
        answer(page([tip()]))
        plan()
        type("0.42")
        for (const [tag, body] of Object.entries({pair: tenth({receipt_id: "2"}), spelling: tenth({amount: "0.420"}), balance: tenth({remaining_money: fraction("21/0")}), number: tenth({asked: wanted("200", 250000)}), leg: tenth({outcome: projected(short)}),
                carry: tenth({status: "choice_required", outcome: null, stop: projected(legs("100", "0", "0", "100")), carry: projected(legs("100", "0", "100"), "100", "held")}), code: tenth({asked: null, refusal: "frozen", status: "unavailable", outcome: null})})) {
            press("refundCalculate")
            answer(body)
            compare(texts(item("creditsPanel")).slice(-2), ["Preview full remainder", failed], tag)
            press("refundCalculate")
            answer(tenth())
            plans(small)
        }
        // Nothing is left exactly when the refusal says so.
        compare([tenth({position: "1", accepted_money: fraction("21/5"), remaining_money: fraction("0/1")}), tenth({asked: null, refusal: "exhausted", status: "unavailable", outcome: null})].map(body => {
            press("refundCalculate")
            answer(body)
            return texts(item("creditsPanel")).slice(-2).join(" | ")
        }), Array(2).fill("Preview full remainder | " + failed))
    }

    function test_P8_lost() {
        const card = paid(none), list = page([tip()])
        open(both)
        answer(list)
        plan()
        for (const status of [200, 401]) { // The page is left. The late answer comes last.
            ask("0.42")
            press("menuTimer")
            press("menuCredits")
            answer(list)
            plan()
            answer(status === 200 ? tenth() : "", status, true)
            plans([])
        }
        ask("0.42")
        choose("de", false)
        answer(tenth(), 200, true)
        choose("en", false)
        compare(item("refundAmount").text, "")
        plans([])
        ask("0.42")
        press("refundClose")
        usual()
        answer(tenth(), 200, true)
        says(...card, "History")
        plan()
        ask("0.42")
        answer(tenth())
        refresh(history(null)) // which ends the preview
        says("Close", "Preview refund", "No refunds recorded.", ...card)
        press("refundPreview")
        plans([])
        ask("0.42")
        for (const [served, ...button] of [[offers], [both, "History"]]) { // the refunds alone
            regain(served)
            usual()
            says("Retry", gone)
            compare(shown("pageTitle").text, "Credited support")
            press("creditsRetry")
            answer(list)
            says(...card, ...button)
        }
        plan()
        for (const [status, body, said] of [[400, '{"code":"invalid_primitive","correlation_id":null}', "The server rejected the request or its values."], [503, "", failed]]) {
            ask("0.42")
            answer(body, status)
            plans([said])
        }
        ask("0.42")
        answer("", 403)
        says(denied)
        refresh(list)
        plan()
        ask("0.42")
        asks(...Array(10).fill(["0.42"]))
        answer("", 401)
        verify(hidden("creditsPanel", "menuCredits") && shown("signIn"))
    }

    function test_P9_whole() {
        const words = {en: ["Amount (EUR)", "Reason (needed to record)", "Calculate", "Preview full remainder", "4.20", "Enter an amount above zero, for example 4.20, without spaces or thousands separators.", "Preview refund",
                 ["Preview only. No refund is recorded and no money is sent. Time and debt can still change."], [...quote("4.20 EUR"), ...wants("0:00:02", "2.5"), "Remove, stop at zero", "Would apply", moved("0:00:01", zero, zero, "0:00:01"), debt(),
                 "Remove, keep the rest as time debt", "Would apply", moved("0:00:01", zero, "0:00:01"), debt("0:00:01")]],
            de: ["Betrag (EUR)", "Begründung (nötig zum Erfassen)", "Berechnen", "Gesamten Restbetrag prüfen", "4,20", "Geben Sie einen Betrag über null ein, zum Beispiel 4,20, ohne Leerzeichen und Tausendertrennzeichen.", "Rückerstattung prüfen",
                 ["Nur Vorschau. Es wird keine Rückerstattung erfasst und kein Geld gesendet. Zeit und Zeitschuld können sich noch ändern."],
                 ["Erfasste Rückerstattungen: 0 · Erstattet 0 EUR · Übrig 4.2 EUR", "Wenn jetzt erfasst · 4.20 EUR", "Angefordert: 0:00:02 abziehen · 0:00:00 Zeitschuld wiederherstellen", "Abzuziehende Punkte 2.5", "Abziehen, bei null stoppen", "Würde angewendet",
                  "Abgezogen 0:00:01 · Zeitschuld wiederhergestellt 0:00:00 · Neue Zeitschuld 0:00:00 · Nicht abgezogen 0:00:01 · Nicht wiederhergestellt 0:00:00", "Offene Zeitschuld: 0:00:00.", "Abziehen, Rest als Zeitschuld behalten", "Würde angewendet",
                  "Abgezogen 0:00:01 · Zeitschuld wiederhergestellt 0:00:00 · Neue Zeitschuld 0:00:01 · Nicht abgezogen 0:00:00 · Nicht wiederhergestellt 0:00:00", "Offene Zeitschuld: 0:00:01."]]}
        const foot = ["Server", "Time", "TimeState"].map(name => "menu" + name).concat("signOut", "signOutMessage", "appearanceSystem", "languageChoice")
        const reach = (name, next) => {
            for (let i = 0; i < 12 && !item(name).activeFocus; ++i)
                keyClick(Qt.Key_Tab)
            verify(item(name).activeFocus && marked(item(name)), "reached by Tab, with its mark: " + name)
            keyClick(Qt.Key_Space)
            settle()
            compare(win.activeFocusItem.objectName, next, "after " + name)
            usual()
        }
        open(both.concat("api.overlay-links.v1", "api.setup-time.v1", "api.setup-rules.v1", "api.contribution-review.v1"))
        answer(page([tip()]))
        press("signOut")
        verify(orbit.signOutReply(503))
        past(paid(none), history(null))
        for (const [language, [label, why, calculate, full, typed, problem, opener, notice, said]] of Object.entries(words)) {
            for (const darkTheme of [false, true]) {
                choose(language, darkTheme)
                shown("refundPreview")
                compare(names(["refundPreview"]), [opener])
                item("menuServer").forceActiveFocus(Qt.TabFocusReason)
                reach("refundPreview", "refundAmount")
                keyClick("0")
                settle()
                compare([names(["refundAmount"]), orbit.describe(item("refundAmount")), item("refundCalculate").enabled], [[label], problem, false])
                legible(shown("creditsPanel"), label, problem)
                frame("refund-wrong", item("refundAmount"), language, darkTheme)
                keyClick(Qt.Key_Backspace)
                Array.from(typed).forEach(key => keyClick(key))
                settle()
                compare(item("refundAmount").text, typed)
                reach("refundCalculate", "refundAmount")
                answer(choice("4.20", projected(legs("1000", "0", "0", "1000")), projected(legs("1000", "0", "1000"), "1000")))
                const expected = [...notice, label, why, calculate, full, ...said], stops = foot.map(shown), panel = shown("creditsPanel"), all = texts(panel), sizes = labels(panel).map(each => each.font.pixelSize)
                compare(all.slice(-expected.length), expected)
                verify(stops.every((stop, i) => orbit.inView(stop) && (!i || at(stop).y >= at(stops[i - 1]).bottom)), "the foot of the menu, one below the other")
                for (const scale of [1, 1.5]) {
                    labels(panel).forEach((each, i) => each.font.pixelSize = Math.round(sizes[i] * scale))
                    legible(panel, ...all)
                    compare(labels(panel).filter(each => orbit.nameOf(each.parent.contentItem === each ? each.parent : each) !== each.text), [])
                    const spots = labels(panel).concat(item("refundAmount")).map(at)
                    verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
                    compare(view().contentWidth, view().width, "no scrolling sideways")
                    frame("refund-preview-" + scale * 100, labels(panel).find(each => each.text === label), language, darkTheme)
                    const last = labels(panel).pop(), page = view()
                    page.contentY = 0
                    settle()
                    compare([last.text, orbit.inView(last), item("refundAmount").activeFocus], [said[said.length - 1], false, true])
                    for (let i = 0; i < 6 && !orbit.inView(last); ++i) {
                        keyClick(Qt.Key_PageDown)
                        settle()
                    }
                    verify(orbit.inView(last), "the last line is reached by Page Down")
                    frame("refund-effects-" + scale * 100, null, language, darkTheme)
                }
                labels(panel).forEach((each, i) => each.font.pixelSize = sizes[i])
                item("menuServer").forceActiveFocus(Qt.TabFocusReason)
                reach("creditsRefresh", "menuCredits")
                answer(history(null))
            }
        }
        item("menuServer").forceActiveFocus(Qt.TabFocusReason)
        reach("refundClose", "menuCredits")
        shown("refundHistory0")
        compare(orbit.refundPreviews().length, 4)
    }

    // Undo brings back what was deleted in the same preview, but never an amount that was typed for one that ended.
    function begin(row) {
        press("refundHistory" + row)
        answer(history(null))
        press("refundPreview")
    }
    function test_P10_undo_data() {
        return [{tag: "another tip", end: () => { press("refundClose"); begin(1) }}, {tag: "another language", end: () => choose("de", false)}, {tag: "another sign-in", end: list => {
            press("signOut")
            verify(orbit.signOutReply(200))
            settle()
            orbit.account(1)
            item("username").text = item("password").text = "a".repeat(8)
            press("signIn")
            press("menuCredits")
            answer(list)
            begin(0)
        }}]
    }
    function test_P10_undo(row) {
        const list = page([tip(), tip(0, {}, {contribution_id: "2", receipt_id: "2"})]), state = () => [win.activeFocusItem.objectName, item("refundAmount").text, item("refundCalculate").enabled]
        const empty = () => {
            keySequence(StandardKey.SelectAll)
            keyClick(Qt.Key_Delete)
            compare(state(), ["refundAmount", "", false])
        }
        open(both)
        answer(list)
        begin(0)
        Array.from("4.2").forEach(key => keyClick(key))
        empty()
        keySequence(StandardKey.Undo)
        compare(state(), ["refundAmount", "4.2", true])
        empty()
        row.end(list)
        compare(state(), ["refundAmount", "", false])
        keySequence(StandardKey.Undo)
        compare(state(), ["refundAmount", "", false], "Undo in the next preview")
        compare(orbit.refundPreviews().length, 0)
    }

    // #1599 part 3B: the recording of a refund. Rows B2-B11 are in the examples table of its pull request.
    readonly property string pending: "The refund may already be recorded. Check the recorded refunds. Retrying can record it now."
    readonly property string conflict: "This preview is out of date. Check the recorded refunds and calculate again."
    readonly property string advanced: "More refunds have been recorded. Check them before continuing."
    readonly property string rejected: "The server rejected the request or its values."
    readonly property string tenthBack: "Refunds recorded: 1 · Refunded 0.42 EUR · Left 3.78 EUR"
    readonly property var intent: ["Amount", "0.42 EUR", "Reason (needed to record)", "checked", "Choice at recording", "Remove, stop at zero", "Retry"]
    function failure(code) { return JSON.stringify({code, correlation_id: null}) }
    // All that a tenth has left, with this digit as its revision.
    function rest(digit) {
        return preview("378e-2", {position: "1", accepted_money: fraction("21/50"), remaining_money: fraction("189/50"), asked: wanted("1800", "2250000"), outcome: projected(legs("1800"))}).replace("0".repeat(64), digit.repeat(64))
    }
    function recorded(operation_id, position = "1", more = {}) { return JSON.stringify({operation_id, entry: refund(position, more)}) }

    // Opens the editor of the first tip, whose latest refund is this.
    function edit(list = page([tip()]), latest = history(null)) {
        open(both)
        answer(list)
        press("refundHistory0")
        answer(latest)
        press("refundPreview")
        shown("refundReason")
    }
    function explain(text) {
        item("refundReason").text = text
        settle()
    }
    // Asks for the amount of this answer, which with an exponent is all that is left.
    function calculate(body) {
        const {amount} = JSON.parse(body)
        amount.includes("e") ? press("refundFull") : ask(amount)
        answer(body)
    }
    function confirm(body, button = "refundStop") {
        calculate(body)
        explain("checked")
        if (button)
            press(button)
        press("refundConfirm")
        compare([texts(item("creditsPanel")).slice(0, 3), win.activeFocusItem.objectName], [["Refresh from start", "Close", "Please wait…"], "refundClose"])
        usual()
    }
    // The ID of the newest command, if it is exactly this one and says it once.
    function command(count, amount, policy, more = {}) {
        const all = Array.from(orbit.refundRecords()), sent = JSON.parse(all[count - 1]), sorted = object => JSON.stringify(Object.entries(object).sort())
        compare([all.length, /^[0-9a-f]{32}$/.test(sent.operation_id)], [count, true])
        compare(sorted(sent), sorted(Object.assign({contribution_id: "0", receipt_id: "1", amount, currency: "EUR", position: "0", expected_revision: "0".repeat(64), operation_id: sent.operation_id, reason: "checked", policy}, more)))
        compare(Object.keys(sent).filter(name => all[count - 1].split('"' + name + '":').length !== 2), [])
        return sent.operation_id
    }
    // So many commands went out, each byte for byte the first one.
    function repeated(count) { compare(Array.from(orbit.refundRecords()), Array(count).fill(orbit.refundRecords()[0])) }

    function test_B2_choices() {
        const stop = projected(legs("1000", "0", "0", "1000")), carry = projected(legs("1000", "0", "1000"), "1000"), full = choice("42e-1", stop, carry)
        const state = name => hidden(name) ? "hidden" : !item(name).enabled ? "locked" : name !== "refundConfirm" && orbit.checkedOf(item(name)) ? "chosen" : "open", states = () => ["refundStop", "refundCarry", "refundConfirm"].map(state)
        for (const [button, other, policy, word, timer, time_debt_ms, ...effects] of [["refundStop", "refundCarry", "stop_at_zero", "Remove, stop at zero", legs("500", "0", "0", "1500"), "0", moved("0:00:00.500", zero, zero, "0:00:01.500"), debt()],
                ["refundCarry", "refundStop", "carry_time_debt", "Remove, keep the rest as time debt", legs("500", "0", "1500"), "1500", moved("0:00:00.500", zero, "0:00:01.500"), debt("0:00:01.500")]]) {
            edit()
            explain("checked")
            for (const [body, ...expected] of [[choice("42e-1", stop, null), "open", "locked", "locked"], [choice("42e-1", null, null), "hidden", "hidden", "hidden"], [preview("42e-1"), "open", "open", "locked"],
                                               [full.replace("0".repeat(64), "0".repeat(63)), "hidden", "hidden", "hidden"], [full, "open", "open", "locked"]]) {
                calculate(body)
                compare(states(), expected)
                compare(texts(item("creditsPanel")).includes(failed), body.includes('"' + "0".repeat(63) + '"'))
            }
            const all = texts(item("creditsPanel"))
            compare(all.slice(all.indexOf("Remove, stop at zero"), -4), ["Remove, stop at zero", "Would apply", moved("0:00:01", zero, zero, "0:00:01"), debt(), "Remove, keep the rest as time debt", "Would apply", moved("0:00:01", zero, "0:00:01"), debt("0:00:01")])
            press(other)
            press(button)
            press(button)
            compare([states(), orbit.refundRecords().length], [button === "refundStop" ? ["chosen", "open", "open"] : ["open", "chosen", "open"], 0])
            press("refundConfirm")
            answer(recorded(command(1, "42e-1", policy), "1", {amount: "42e-1", policy, asked: wanted("2000", "2500000"), timer, time_debt_ms}))
            says("Close", ...paid(), head(1, "4.2 EUR"), ...mine(word), ...asked("0:00:02", "2.5"), "Applied", ...effects)
            orbit.close()
        }
    }

    function test_B3_conflict() {
        const card = paid(tenthBack)
        edit()
        confirm(tenth())
        const old = command(1, "0.42", "stop_at_zero")
        answer(failure("conflict"), 409)
        says("Close", conflict, ...paid())
        reads(null)
        refresh(page([tip(1)]))
        reads(null, null)
        past(card, history(refund("1", {actor: "another_owner"})))
        press("refundPreview")
        confirm(rest("1"))
        asks(["0.42"], ["378e-2"])
        pasts(["0", "1", "0"], ["0", "1", "0"])
        const id = command(2, "378e-2", "stop_at_zero", {position: "1", expected_revision: "1".repeat(64)})
        verify(id !== old)
        answer(recorded(id, "2", {policy: "stop_at_zero"}))
        says("Earlier refund", "Close", ...paid(), second[0], ...mine("Remove, stop at zero"), ...second.slice(5))
        press("refundClose")
        answer(page([tip(2)]))
        says(...spent, "History")
        reads(null, null, null)
    }

    // The server goes away with the answer and comes back. The page is read again by hand.
    function lose(list) {
        orbit.script("negotiate", 0)
        answer("", 0)
        says(gone)
        orbit.serve(both)
        orbit.nextAttempt()
        settle()
        says("Retry", gone)
        press("creditsRetry")
        answer(list)
    }

    function test_B4_recorded() {
        const card = paid(tenthBack)
        edit()
        confirm(tenth())
        command(1, "0.42", "stop_at_zero")
        lose(page([tip(1)]))
        past([...card, pending], history(refund("1")))
        says("Close", "Preview refund", advanced, ...card, ...first)
        repeated(1)
        reads(null, null)
    }

    function test_B5_overtaken() {
        const others = {actor: "another_owner"}, [heading, , ...lines] = first
        edit()
        confirm(tenth())
        command(1, "0.42", "stop_at_zero")
        lose(page([tip(1)]))
        past([...paid(tenthBack), pending], history(refund("1", others)))
        says("Close", "Preview refund", advanced, ...paid(tenthBack), heading, "Another owner recorded this refund. Reason", ...lines)
        repeated(1)
        orbit.close()
        // More refunds than the server checks at once: the list and every command fail from now on.
        const without = {time: null, units: []}, timeless = {timed: false, actual: actual("0", "0", "0")}, money = {position: "30", accepted_money: fraction("3/1"), remaining_money: fraction("6/5")}
        const at = (position, amount) => refund("1", Object.assign({position, amount, refund_receipt_id: String(+position + 1), asked: without, disposition: null, timer: null}, others))
        const card = [...paid().slice(0, 10), "This credit had no time component.", "Score change (points)", "0", "History", "Unknown"]
        edit(page([tip(0, {refunds: refunds(0, Object.assign({time: null, units: [], timer: legs("0"), outcome: null, offer: "12e-1"}, money))}, timeless)]), history(at("30", "0.10")))
        calculate(tenth(Object.assign({asked: without, outcome: null}, money)))
        explain("checked")
        verify(hidden("refundStop", "refundCarry"))
        press("refundConfirm")
        command(1, "0.42", "stop_at_zero", {position: "30"})
        answer(failure("unavailable"), 503)
        press("refundClose")
        refresh(page([tip(0, {history: "unavailable", refunds: undefined}, timeless)]))
        past([...card, pending], history(at("31", "0.42")))
        says("Earlier refund", "Close", "Preview refund", advanced, ...card, head(31, "0.42 EUR"), "Another owner recorded this refund. Reason", "checked", "This credit had no time component.")
        repeated(1)
    }

    function test_B6_unsure() {
        const kept = [...paid(none), pending], other = tip(0, {}, {contribution_id: "2", receipt_id: "2"})
        edit(page([tip(), other]))
        confirm(tenth())
        const id = command(1, "0.42", "stop_at_zero")
        for (const [i, [status, body]] of [[503, failure("outcome_unknown")], [503, failure("unavailable")], [200, recorded("0".repeat(32))], [409, '{"code":"conflict"}']].entries()) {
            answer(body, status)
            says("Close", ...kept)
            refresh("", 503)
            says("Close", gone, ...kept)
            press("refundClose")
            says(...kept, "History", ...paid(none), "History")
            press("refundHistory1")
            answer(history(null))
            says("Close", "No refunds recorded.", ...paid(none))
            press("refundClose")
            press("refundHistory0")
            answer(history(null))
            says("Close", "No refunds recorded.", ...kept, ...intent)
            repeated(i + 1)
            press("refundRetry")
            says("Close", "Please wait…", ...paid(none))
            usual()
            repeated(i + 2)
        }
        answer(recorded(id))
        says("Close", ...paid(), ...first)
        pasts(["0", "1", "0"], ...Array(4).fill([["0", "1", "0"], ["2", "2", "0"], ["0", "1", "0"]]).reduce((all, each) => all.concat(each), []))
        reads(null)
    }

    function test_B7_new_session() {
        const all = page([tip(1)]), latest = history(refund("1"))
        for (const name of ["u", "b", ""]) { // the same account, another one, and the program closed and opened again
            edit(all, latest)
            confirm(rest("0"))
            const old = command(1, "378e-2", "stop_at_zero", {position: "1"})
            if (name) {
                press("signOut")
                verify(orbit.signOutReply(200))
                settle()
                orbit.account(1)
                item("username").text = name.repeat(8)
                item("password").text = "p".repeat(8)
                press("signIn")
                press("menuCredits")
            } else {
                orbit.close()
                open(both)
            }
            if (name === "b") {
                answer(failure("not_authorized"), 403)
                answer(recorded(old, "2", {policy: "stop_at_zero"}), 200, true)
                says(denied)
            } else { // whose server can be an older copy of itself
                const card = paid(name ? none : tenthBack)
                answer(name ? page([tip()]) : all)
                if (name)
                    answer(recorded(old, "2", {policy: "stop_at_zero"}), 200, true)
                past(card, name ? history(null) : latest)
                says("Close", "Preview refund", ...(name ? ["No refunds recorded.", ...card] : [...card, ...first]))
                press("refundPreview")
                compare([item("refundAmount").text, item("refundReason").text], ["", ""])
                confirm(name ? tenth() : rest("0"))
                verify((name ? command(2, "0.42", "stop_at_zero") : command(1, "378e-2", "stop_at_zero", {position: "1"})) !== old)
            }
            orbit.close()
        }
    }

    function test_B8_left_and_refused() {
        const list = page([tip()]), kept = [...paid(none), pending], denial = "", again = () => {
            past(kept, history(null))
            says("Close", "No refunds recorded.", ...kept, ...intent)
            press("refundRetry")
        }
        for (const [status, body, said, next, ...after] of [[400, failure("invalid_primitive"), ["Close", rejected, ...paid(none)], history(null), "Close", "Preview refund", "No refunds recorded.", ...paid(none)], [403, denial, [denied], list, ...paid(none), "History"], [401, denial]]) {
            edit()
            confirm(tenth())
            answer(body, status)
            if (said) {
                says(...said)
                refresh(next)
                says(...after)
            } else {
                verify(hidden("creditsPanel", "menuCredits") && shown("signIn"))
            }
            orbit.close()
        }
        edit()
        confirm(tenth())
        const id = command(1, "0.42", "stop_at_zero")
        press("menuTimer")
        press("menuCredits")
        answer(list)
        answer(recorded(id), 200, true)
        again()
        regain(offers) // the refunds alone are withdrawn, then the page
        says("Retry", gone)
        press("creditsRetry")
        answer(list)
        says(...paid(none))
        for (const served of [everything.concat("api.support-refund.v1"), both])
            regain(served)
        answer(denial, 401, true)
        compare([shown("pageTitle").text, hidden("creditsPanel"), hidden("menuCredits")], ["Timer", true, false])
        reads(null, null, null)
        repeated(2)
        press("menuCredits")
        answer(list)
        again()
        answer(denial, 403)
        says(denied)
        refresh(list)
        again()
        answer(failure("invalid_primitive"), 400)
        says("Close", rejected, ...kept)
        refresh(history(null))
        press("refundRetry")
        repeated(5)
        answer(denial, 401)
        verify(hidden("creditsPanel", "menuCredits") && shown("signIn"))
    }

    function test_B9_whole() {
        const words = {en: [".", "Reason (needed to record)", "Record only a refund that you have already paid out elsewhere. This sends no money. Time and debt can still change until you record it.", pending, "Choose what happens if the timer has too little time left.",
                            "Remove, stop at zero", "Remove, keep the rest as time debt", "Record refund"],
                       de: [",", "Begründung (nötig zum Erfassen)", "Erfassen Sie nur eine Rückerstattung, die Sie bereits anderswo ausgezahlt haben. Dabei wird kein Geld gesendet. Zeit und Zeitschuld können sich bis zum Erfassen noch ändern.",
                            "Die Rückerstattung ist möglicherweise schon erfasst. Prüfen Sie die erfassten Rückerstattungen. Ein erneuter Versuch kann sie jetzt erfassen.", "Wählen Sie, was geschieht, wenn der Timer zu wenig Restzeit hat.",
                            "Abziehen, bei null stoppen", "Abziehen, Rest als Zeitschuld behalten", "Rückerstattung erfassen"]}
        const controls = ["refundStop", "refundCarry", "refundConfirm"], foot = ["Server", "Time", "TimeState"].map(name => "menu" + name).concat("signOut", "signOutMessage", "appearanceSystem", "languageChoice")
        const list = page([tip(), tip(0, {}, {contribution_id: "2", receipt_id: "2"})]), said = text => texts(shown("creditsPanel")).includes(text)
        const state = () => [controls.filter(name => !hidden(name)).length, orbit.checkedOf(item("refundStop")), item("refundConfirm").enabled, said(small[small.length - 2])]
        const reach = name => {
            for (let i = 0, limit = 12; i < limit && !item(name).activeFocus; ++i) {
                keyClick(Qt.Key_Tab)
                if (item("formatChoice").activeFocus)
                    limit = 13
            }
            verify(item(name).activeFocus && marked(item(name)), "reached by Tab, with its mark: " + name)
            usual()
        }
        const empty = () => {
            keySequence(StandardKey.SelectAll)
            keyClick(Qt.Key_Delete)
            compare(item("refundReason").text, "")
        }
        open(both.concat("api.overlay-links.v1", "api.setup-time.v1", "api.setup-rules.v1", "api.contribution-review.v1"))
        answer(list)
        press("signOut")
        verify(orbit.signOutReply(503))
        begin(0)
        shown("refundReason")
        // Undo brings back a deleted reason, but never in the next preview.
        reach("refundReason")
        Array.from("ab").forEach(key => keyClick(key))
        empty()
        keySequence(StandardKey.Undo)
        compare(item("refundReason").text, "ab")
        empty()
        press("refundClose")
        begin(1)
        reach("refundReason")
        keySequence(StandardKey.Undo)
        compare(item("refundReason").text, "")
        press("refundClose")
        begin(0)
        calculate(tenth())
        compare(state(), [0, false, false, true])
        for (const [reason, right, chosen] of [["checked", true, false], ["", false, true], ["checked", true, true], ["   ", false, true], ["é".repeat(128), true, true], ["é".repeat(129), false, true], ["verified", true, true]]) {
            explain(reason)
            compare([...state(), said("Check the reason or shorten it."), said(words.en[2])], [right ? 3 : 0, chosen, right && chosen, true, !right, right], reason)
            if (!chosen)
                press("refundStop")
        }
        asks(["0.42"])
        type("0.4")
        compare([state(), item("refundReason").text], [[0, false, false, false], "verified"])
        calculate(tenth())
        compare(state(), [3, false, false, true])
        press("refundClose")
        let count = 0
        for (const [language, [sign, why, notice, unsure, ...last]] of Object.entries(words)) {
            for (const darkTheme of [false, true]) {
                choose(language, darkTheme)
                begin(0)
                ask("0" + sign + "42")
                answer(tenth())
                reach("refundReason")
                Array.from("checked").forEach(key => keyClick(key))
                reach("refundStop")
                keyClick(Qt.Key_Space)
                explain("verified")
                compare(state().slice(0, 3), [3, true, true])
                compare([names(["refundReason"].concat(controls)), controls.map(name => orbit.checkedOf(item(name)))], [[why, ...last.slice(1)], [true, false, false]])
                const stops = foot.map(shown), panel = shown("creditsPanel"), all = texts(panel), sizes = labels(panel).map(each => each.font.pixelSize)
                compare([all.slice(-4), all.includes(notice)], [last, true])
                verify(stops.every((stop, i) => orbit.inView(stop) && (!i || at(stop).y >= at(stops[i - 1]).bottom)), "the foot of the menu, one below the other")
                for (const scale of [1, 1.5]) {
                    labels(panel).forEach((each, i) => each.font.pixelSize = Math.round(sizes[i] * scale))
                    legible(panel, ...all)
                    const spots = labels(panel).concat(item("refundAmount"), item("refundReason")).map(at)
                    verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
                    compare(view().contentWidth, view().width, "no scrolling sideways")
                    compare(labels(panel).filter(each => orbit.nameOf(each.parent.contentItem === each ? each.parent : each) !== each.text), [])
                    frame("refund-confirm-" + scale * 100, labels(panel).find(each => each.text === notice), language, darkTheme)
                    view().contentY = 0
                    settle()
                    for (let i = 0; i < 6 && !orbit.inView(item("refundConfirm")); ++i) {
                        keyClick(Qt.Key_PageDown)
                        settle()
                    }
                    verify(orbit.inView(item("refundConfirm")), "the last button is reached by Page Down")
                    frame("refund-record-" + scale * 100, null, language, darkTheme)
                }
                labels(panel).forEach((each, i) => each.font.pixelSize = sizes[i])
                reach("refundConfirm")
                keyClick(Qt.Key_Space)
                settle()
                compare(win.activeFocusItem.objectName, "refundClose")
                const id = command(++count, "0.42", "stop_at_zero", {reason: "verified"})
                answer(failure("unavailable"), 503)
                refresh(history(null))
                compare(labels(panel).filter(label => label.textFormat !== Text.PlainText), [])
                legible(panel, ...texts(panel), unsure)
                frame("refund-unsure", labels(panel).find(each => each.text === unsure), language, darkTheme)
                reach("refundRetry")
                keyClick(Qt.Key_Space)
                settle()
                compare([command(++count, "0.42", "stop_at_zero", {reason: "verified"}), win.activeFocusItem.objectName], [id, "refundClose"])
                answer(recorded(id, "1", {reason: "verified"}))
                legible(panel, ...texts(panel), "verified")
                frame("refund-result", labels(panel).pop(), language, darkTheme)
                press("refundClose")
                answer(list)
            }
        }
    }

    // Another owner recorded a refund after the history was read and before the calculation.
    function test_B10_outdated() {
        const later = tenth({position: "1", accepted_money: fraction("21/50"), remaining_money: fraction("189/50")})
        edit()
        calculate(later)
        usual()
        choose("de", false)
        verify(texts(item("creditsPanel")).includes("Diese Vorschau ist veraltet. Prüfen Sie die erfassten Rückerstattungen und berechnen Sie erneut."), "the warning in the other language")
        choose("en", false)
        says("Close", conflict, ...paid())
        refresh(page([tip(1)]))
        past(paid(tenthBack), history(refund("1", {actor: "another_owner"})))
        press("refundPreview")
        calculate(later)
        explain("checked")
        press("refundStop")
        verify(shown("refundConfirm").enabled)
        asks(["0.42"], ["0.42"])
        reads(null, null)
        pasts(["0", "1", "0"], ["0", "1", "0"])
    }

    function test_B11_parts() {
        for (const timer of [legs("201"), legs("200", "1")]) { // more than was asked
            edit()
            confirm(tenth())
            answer(recorded(command(1, "0.42", "stop_at_zero"), "1", {timer}))
            says("Close", ...paid(none), pending)
            orbit.close()
        }
    }
}
