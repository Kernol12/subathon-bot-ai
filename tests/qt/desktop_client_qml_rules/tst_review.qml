// SPDX-License-Identifier: GPL-3.0-or-later
// The page of held support (#416): rows AU1 and AU2 are the table of its brief.
import QtQuick
import QtTest
import Subathon.Desktop
import "../desktop_client_qml_pages"

PageCase {
    name: "Review"

    readonly property string at: "1 January 1970, 05:45:01 (UTC+5:45)"
    readonly property string reported: "refund_coverage_unverified"
    readonly property var words: ({
        en: {title: "Held support", refresh: "Refresh from start", next: "Next page", unknown: "Unknown", reason: "Reason unknown", empty: "Nothing is waiting.", wait: "Please wait…",
             tip: "StreamElements tip · Anyone can enter a name.", bundle: "Gift bundle", sub: "New subscription", resub: "Renewal shared in chat", gifts: "Gifts", amount: "Amount",
             arrival: "Arrival time", payment: "Payment status", interrupted: "Acceptance was interrupted.", reported: "Provider reports payment complete. Refund coverage is unverified.",
             rates: "The exchange rates could not be used.", repeated: "An earlier tip has the same payment reference.", 403: "Only the signed-in owner can see and change this.",
             five: ["Payment was not confirmed.", "Payment needs review.", "This server only records tips.", "No exchange rate was available on arrival.", "The timer was paused on arrival."],
             503: "The list is not available right now. It needs Twitch or StreamElements to be set up."},
        de: {title: "Zur Prüfung", refresh: "Von vorn aktualisieren", next: "Nächste Seite", unknown: "Unbekannt", reason: "Grund unbekannt", empty: "Nichts wartet.", wait: "Bitte warten…",
             tip: "StreamElements-Tip · Jeder kann einen Namen angeben.", bundle: "Geschenkpaket", sub: "Neues Abonnement", resub: "Im Chat geteilte Verlängerung", gifts: "Geschenke", amount: "Betrag",
             arrival: "Eingangszeit", payment: "Zahlungsstatus", interrupted: "Die Annahme wurde unterbrochen.", reported: "Der Anbieter meldet die Zahlung als abgeschlossen. Ob Erstattungen erfasst werden, ist ungeklärt.",
             rates: "Die Wechselkurse waren nicht nutzbar.", repeated: "Ein früherer Tip hat dieselbe Zahlungsreferenz.", 403: "Nur der angemeldete Inhaber kann das sehen und ändern.",
             five: ["Die Zahlung wurde nicht bestätigt.", "Die Zahlung muss geprüft werden.", "Dieser Server zeichnet Tips nur auf.", "Beim Eingang fehlte der Wechselkurs.", "Beim Eingang war der Timer pausiert."],
             503: "Die Liste ist gerade nicht verfügbar. Dafür muss Twitch oder StreamElements eingerichtet sein."}})
    function row(id, kind, amount, name, more = {}) {
        return Object.assign({contribution_id: "" + id, receipt_id: "" + (id + 1), kind, amount, arrival_utc_ms: "1000", supporter_name: name, needs_resume: false, resume_unit: null}, more)
    }
    function tip(id, amount, currency, name, settlement_reason, ...reasons) { return row(id, "tip", null, name, {tip: {amount, currency, settlement_reason, reasons}}) }
    function answer(items, next = null, status = 200) {
        verify(orbit.reviewAnswer(status, status === 200 ? JSON.stringify({items, next_after_receipt_id: next}) : ""), "a read of the session waits")
        settle()
    }
    function reads(...after) { compare(orbit.reviewReads(), after.map(receipt => JSON.stringify({after_receipt_id: receipt})).join(" ")) }
    // The page says exactly this, to a screen reader too, and all of it can be read on the way down by the page keys.
    function check(picture, language, dark, expected) {
        choose(language, dark)
        const flick = view(), panel = shown("reviewPanel"), tab = item("menuReview"), title = words[language].title, parts = labels(panel)
        const named = part => /^review/.test(part.parent.objectName) ? part.parent : part // a button has the name of its text
        compare([texts(panel), parts.filter(part => orbit.nameOf(named(part)) !== part.text), win.activeFocusItem?.objectName], [expected, [], "menuReview"])
        compare([orbit.tabOf(tab), orbit.nameOf(tab), shown("pageTitle").text, flick.contentY], ["chosen", title, title, 0])
        const spots = parts.map(part => part.mapToItem(panel, 0, 0, part.width, part.height))
        verify(spots.every((spot, i) => !i || spot.y >= spots[i - 1].bottom || spot.x >= spots[i - 1].right), "no text over another")
        let drawn = []
        for (let y = -1; flick.contentY > y; keyClick(Qt.Key_PageDown), settle()) {
            y = flick.contentY
            const seen = orbit.survey(win.contentItem)
            compare([seen.problems, orbit.capture(["review", picture, language, y.toFixed()].join("-"))], ["", true])
            drawn = drawn.concat(seen.drawn)
        }
        compare(expected.filter(text => !drawn.includes(text)), [], "every text was drawn")
        verify(flick.contentWidth <= flick.width + 0.5, "nothing sideways")
        for (let i = 0; i < 9; ++i)
            keyClick(Qt.Key_PageUp)
    }

    function test_ReviewAU1_read() {
        const first = w => [w.refresh, w.next, "Twitch", "Cheer", "Bits", "250", "Name", "Ada", w.arrival, at, w.reason,
                            w.tip, w.amount, "4.20 USD", "Name", "<b>A</b>  B", w.arrival, at, w.payment, w.unknown, ...w.five]
        const second = w => [w.refresh, "Twitch", w.sub, w.amount, w.unknown, "Name", w.unknown, w.arrival, at, w.reason,
                             "Twitch", w.resub, w.amount, w.unknown, "Name", "Ada", w.arrival, at, w.reason]
        enter({capabilities: withRules.concat("api.contribution-review.v1"), timer: "awaiting", setup: 1})
        orbit.timeZone(false)
        press("menuReview")
        answer([row(0, "cheer", "250", "Ada"), tip(1, "4.20", "USD", "<b>A</b>\n\u202eB", "unclassified", "evidence_review_required", "settlement_review_required",
                                                   "settlement_record_only", "missing_rate", "paused")], "2")
        signOut(503)
        item("menuReview").forceActiveFocus(Qt.TabFocusReason)
        for (const language of ["en", "de"]) {
            check("first", language, language === "de", first(words[language]))
            compare(item("signOutMessage").text, signOutWords[language][2])
            const foot = ["Timer", "Milestones", "Connections", "Review", "Links", "TimeSettings", "Rules", "Server", "Time", "TimeState"].map(part => "menu" + part)
                .concat("signOut", "signOutMessage", "appearanceSystem", "languageChoice").map(shown)
            verify(foot.every((part, i) => orbit.inView(part) && (!i || upper(part) >= upper(foot[i - 1]) + foot[i - 1].height)), "one below the other")
        }
        reads(null)
        press("reviewNext")
        reads(null, "2")
        answer([row(2, "new_subscription", null, null), row(3, "reported_resub", null, "Ada")])
        verify(hidden("reviewNext"))
        check("second", "de", true, second(words.de))
        check("second", "en", true, second(words.en))
        reads(null, "2")
    }

    function test_ReviewAU2_refresh() {
        const {en, de} = words, stops = ["menuReview", "menuServer"].concat(always.slice(pages.length), "reviewRefresh")
        const said = w => [w.refresh, w.tip, w.amount, "5.04 USD", "Name", "é".repeat(80) + "…", w.arrival, at, w.reported, w.rates,
                           w.tip, w.amount, "4.20 EUR", "Name", "Ada", w.arrival, at, w.reported, w.repeated,
                           "Twitch", w.bundle, w.gifts, "3", "Name", "Ada", w.arrival, at, w.reason, w.interrupted]
        enter({capabilities: ["api.login.v1", "api.contribution-review.v1"], language: "de"})
        orbit.timeZone(false)
        click("menuReview")
        answer([tip(0, "5.04", "USD", "é".repeat(81), reported, "valuation_unresolved"), tip(1, "4.20", "EUR", "Ada", reported, "repeated_payment_reference"),
                row(2, "gift_bundle", "3", "Ada", {needs_resume: true, resume_unit: "U1"})])
        check("mouse", "de", false, said(de))
        check("mouse", "en", true, said(en))
        const plain = orbit.framePixels(item("reviewRefresh"), "#52bfe0")
        for (const [key, names] of [[Qt.Key_Tab, stops.slice(1)], [Qt.Key_Backtab, stops.slice(0, -1).reverse()]]) {
            for (const name of names) {
                keyClick(key)
                compare(win.activeFocusItem.objectName, name)
            }
            settle()
            verify(key === Qt.Key_Backtab || orbit.framePixels(item("reviewRefresh"), "#52bfe0") > plain, "focus mark")
        }
        click("reviewRefresh")
        reads(null, null)
        verify(!item("reviewRefresh").enabled)
        check("waiting", "en", true, [en.refresh, en.wait])
        answer([], null, 403)
        check("denied", "en", true, [en.refresh, en[403]])
        click("reviewRefresh")
        answer([])
        check("empty", "en", true, [en.refresh, en.empty])
        check("empty", "de", true, [de.refresh, de.empty])
        click("reviewRefresh")
        answer([], null, 503)
        check("unavailable", "de", true, [de.refresh, de[503]])
        check("unavailable", "en", true, [en.refresh, en[503]])
        reads(null, null, null, null)
    }
}
