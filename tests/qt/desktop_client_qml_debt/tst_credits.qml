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

    function test_R3_untimed_and_unknown() {
        const whole = "5039999999999999999", name = "StreamElements tip · Anyone can enter a name.", usd = more => Object.assign({currency: "USD", comparison_currency: "EUR"}, more)
        const about = (amount, comparison, ...last) => [name, "Amount", amount, "Name", "<b>A</b>", "Arrival time", arrival, "Provider reports payment complete. Refund coverage is unverified.", "Comparison", comparison, ...last]
        const less = refunds(2, {position: "1", accepted_money: fraction(whole + "/1000000000000000000"), time: null, units: [], timer: legs("0")})
        open(both)
        answer(page([tip(2, usd({amount: "5.039999999999999999", comparison_money: fraction(whole + "/1200000000000000000"), refunds: less}), {timed: false, actual: actual("0", "0", "0")})]))
        past(about("5.039999999999999999 USD", "4.199999… EUR", "This credit had no time component.", "Score change (points)", "0", "Refunds recorded: 1 · Refunded 5.039999… USD · Left 0 USD"),
             history(refund("2", {amount: whole + "e-18", currency: "USD", position: "1", refund_receipt_id: "2", asked: {time: null, units: []}, disposition: null, timer: null})))
        compare(texts(item("creditsPanel")).slice(-6), [head(1, "5.039999… USD"), ...mine("Remove, keep the rest as time debt"), "This credit had no time component."])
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
        says("Close", "No refunds recorded.", ...card)
        refresh(history(refund("1", {amount: "0.00000001", recorded_utc_ms: "-1", actor: "another_owner", asked: wanted("0", "0"), timer: legs("0")})))
        says("Close", ...card, head(1, "0.00000001 EUR", "-1 ms"), "Another owner recorded this refund. Reason", "checked", "Choice at recording", "Remove, stop at zero", ...asked(zero, "0"), "Applied", moved(zero), debt())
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
        says("Close", ...card, ...waits)
        refresh(history(refund("1", held), {disposition: "applied", timer: legs("500", "1000", "1500"), time_debt_ms: "2500"}))
        says("Close", ...card, ...waits, "Later time change", "Applied", moved("0:00:00.500", "0:00:01", "0:00:01.500"), debt("0:00:02.500"))
        refresh(history(refund("1", held), {disposition: "finished", timer: legs("0", "0", "0", "2000", "1000"), time_debt_ms: "0"}))
        says("Close", ...card, ...waits, "Later time change", "The timer has already finished.", moved(zero, zero, zero, "0:00:02", "0:00:01"), debt())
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
        const states = {1: [tip(1), paid("Refunds recorded: 1 · Refunded 0.42 EUR · Left 3.78 EUR"), ["Close"], first], 2: [tip(2), spent, ["Earlier refund", "Close"], second]}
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
        compare(texts(item("creditsPanel")).slice(-6), [...first.slice(0, 5), "This credit had no time component."])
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
}
