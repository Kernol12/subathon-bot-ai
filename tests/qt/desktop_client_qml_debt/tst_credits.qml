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
}
