// SPDX-License-Identifier: GPL-3.0-or-later
// The page of held support (#416): rows AU1-AU4, U1, U2, PU1, PU2, DU1-DU3, RU1, RU2, EU1 and EU2 are the tables of its briefs.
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
             credit: "The credit was interrupted.", resume: "Resume credit", cancel: "Cancel", question: "Resume this credit? The server will try once more under its usual rules. The time and limits in effect when it tries will apply. A pause delays the credit.",
             released: "The server released this credit for another attempt. It has not confirmed the credit itself.", unsure: "It is not certain that this worked. The list was read again. If the support is still here, you can resume it again.",
             503: "The list is not available right now. It needs Twitch or StreamElements to be set up.",
             end: "End attempt", endQuestion: "End this interrupted acceptance? This adds no credit. The support stays on hold for a new decision.", ended: "Attempt ended. Nothing was credited. Preview the support again before deciding.", endUnsure: "The server did not confirm the end of the attempt. Check the new list before trying again.",
             preview: "Preview credit", calculate: "Calculate", close: "Close", blocked: ["This support cannot be accepted now.", "Payment has not been cleared."],
             estimate: ["If accepted now", "Time change after the cap", "Time debt repaid", "Time limited by the cap", "Score change (points)", "Milestones reached (points)"],
             count: ["Count this tip despite the pause.", "Accept the reported payment even though refund coverage is unverified."],
             why: "Reason for accepting", wrong: "Check the reason or shorten it.", accept: "Accept", accepted: "Support accepted", again: "Retry acceptance",
             conflict: "The server declined this acceptance. Preview the support again if it is still listed.",
             unclear: "Acceptance is unconfirmed. Retry it before accepting other support, resuming a credit or ending an attempt.", locked: "Close the open card first.",
             ways: ["Use the recorded rate in effect now.", "Enter a rate by hand: what 1 USD is worth in the reporting currency.", "Enter a rate by hand: what 1 unit of the reporting currency is worth in USD."],
             rateInput: "Exchange rate for this tip only", rateWrong: "Enter a positive number of up to 256 digits, with a decimal point if needed and no thousands separators.",
             decline: "Preview rejection", whyNot: "Reason for rejecting", reject: "Reject", final: "Rejecting this support is final. Nothing will be credited.", rejected: "Support rejected. Nothing was credited.",
             kept: "This support cannot be rejected now.", rejectConflict: "The server declined this request. Preview the support again if it is still listed.", rejectAgain: "Retry rejection", rejectUnclear: "Rejection is unconfirmed. Retry it before accepting or rejecting support, resuming a credit or ending an attempt.",
             entered: "Entered rate", rate: "Exchange rate", converted: "Converted amount", fetched: "Rate provider", pinned: "Fixed rate", temporary: "Temporary rate", day: "Rate date"},
        de: {title: "Zur Prüfung", refresh: "Von vorn aktualisieren", next: "Nächste Seite", unknown: "Unbekannt", reason: "Grund unbekannt", empty: "Nichts wartet.", wait: "Bitte warten…",
             tip: "StreamElements-Tip · Jeder kann einen Namen angeben.", bundle: "Geschenkpaket", sub: "Neues Abonnement", resub: "Im Chat geteilte Verlängerung", gifts: "Geschenke", amount: "Betrag",
             arrival: "Eingangszeit", payment: "Zahlungsstatus", interrupted: "Die Annahme wurde unterbrochen.", reported: "Der Anbieter meldet die Zahlung als abgeschlossen. Ob Erstattungen erfasst werden, ist ungeklärt.",
             rates: "Die Wechselkurse waren nicht nutzbar.", repeated: "Ein früherer Tip hat dieselbe Zahlungsreferenz.", 403: "Nur der angemeldete Inhaber kann das sehen und ändern.",
             five: ["Die Zahlung wurde nicht bestätigt.", "Die Zahlung muss geprüft werden.", "Dieser Server zeichnet Tips nur auf.", "Beim Eingang fehlte der Wechselkurs.", "Beim Eingang war der Timer pausiert."],
             credit: "Die Gutschrift wurde unterbrochen.", resume: "Gutschrift fortsetzen", cancel: "Abbrechen", question: "Diese Gutschrift fortsetzen? Der Server versucht es nach den üblichen Regeln noch einmal. Es gelten die Zeit und die Grenzen zum Zeitpunkt des Versuchs. Eine Pause verzögert die Gutschrift.",
             released: "Der Server hat die Gutschrift für einen weiteren Versuch freigegeben. Die Gutschrift selbst hat er noch nicht bestätigt.", unsure: "Es ist ungewiss, ob das geklappt hat. Die Liste wurde erneut geladen. Wenn die Unterstützung noch hier steht, können Sie die Gutschrift erneut fortsetzen.",
             503: "Die Liste ist gerade nicht verfügbar. Dafür muss Twitch oder StreamElements eingerichtet sein.",
             end: "Versuch beenden", endQuestion: "Diese unterbrochene Annahme beenden? Dabei wird nichts gutgeschrieben. Die Unterstützung wartet weiter auf eine neue Entscheidung.", ended: "Versuch beendet. Es wurde nichts gutgeschrieben. Prüfen Sie vor der Entscheidung die Vorschau erneut.", endUnsure: "Der Server hat das Ende des Versuchs nicht bestätigt. Prüfen Sie vor einem neuen Versuch die aktualisierte Liste.",
             preview: "Vorschau der Gutschrift", calculate: "Berechnen", close: "Schließen", blocked: ["Diese Unterstützung kann derzeit nicht angenommen werden.", "Die Zahlung ist nicht freigegeben."],
             estimate: ["Bei jetziger Annahme", "Zeitänderung nach Begrenzung", "Getilgte Zeitschuld", "Zeit durch Höchstzeit begrenzt", "Änderung des Punktestands (Punkte)", "Erreichte Meilensteine (Punkte)"],
             count: ["Diesen Tip trotz der Pause zählen.", "Die gemeldete Zahlung annehmen, obwohl unklar ist, ob Erstattungen erfasst werden."],
             why: "Grund für die Annahme", wrong: "Prüfen oder kürzen Sie die Begründung.", accept: "Annehmen", accepted: "Unterstützung angenommen", again: "Annahme erneut versuchen",
             conflict: "Der Server hat diese Annahme abgelehnt. Prüfen Sie die Vorschau erneut, falls die Unterstützung noch aufgeführt ist.",
             unclear: "Die Annahme ist unbestätigt. Versuchen Sie sie erneut, bevor Sie weitere Unterstützung annehmen, eine Gutschrift fortsetzen oder einen Versuch beenden.", locked: "Schließen Sie zuerst die geöffnete Karte.",
             ways: ["Den aktuell gespeicherten Wechselkurs verwenden.", "Kurs von Hand eingeben: Wert von 1 USD in der Berichtswährung.", "Kurs von Hand eingeben: Wert von 1 Einheit der Berichtswährung in USD."],
             rateInput: "Wechselkurs nur für diesen Tip", rateWrong: "Geben Sie eine positive Zahl mit höchstens 256 Ziffern ein, bei Bedarf mit Dezimalkomma und ohne Tausendertrennzeichen.",
             decline: "Vorschau der Ablehnung", whyNot: "Grund für die Ablehnung", reject: "Ablehnen", final: "Die Ablehnung dieser Unterstützung ist endgültig. Es wird nichts gutgeschrieben.", rejected: "Unterstützung abgelehnt. Es wurde nichts gutgeschrieben.",
             kept: "Diese Unterstützung kann derzeit nicht abgelehnt werden.", rejectConflict: "Der Server hat diese Anfrage abgelehnt. Prüfen Sie die Vorschau erneut, falls die Unterstützung noch aufgeführt ist.", rejectAgain: "Ablehnung erneut versuchen", rejectUnclear: "Die Ablehnung ist unbestätigt. Versuchen Sie sie erneut, bevor Sie Unterstützung annehmen oder ablehnen, eine Gutschrift fortsetzen oder einen Versuch beenden.",
             entered: "Eingegebener Kurs", rate: "Wechselkurs", converted: "Umgerechneter Betrag", fetched: "Kursanbieter", pinned: "Festgelegter Kurs", temporary: "Vorübergehender Kurs", day: "Kursdatum"}})
    // Numbers and dates follow the machine, not the language of the program (#1991).
    property string machine
    function initTestCase() { machine = orbit.fixLocale(true) }
    function cleanupTestCase() { compare(orbit.fixLocale(false), machine, "the locale is back") }
    function row(id, kind, amount, name, more = {}) {
        return Object.assign({contribution_id: "" + id, receipt_id: "" + (id + 1), kind, amount, arrival_utc_ms: "1000", supporter_name: name, needs_resume: false, resume_unit: null}, more)
    }
    function tip(id, amount, currency, name, settlement_reason, ...reasons) { return row(id, "tip", null, name, {tip: {amount, currency, settlement_reason, reasons}}) }
    function answer(items, next = null, status = 200) {
        verify(orbit.reviewAnswer(status, status === 200 ? JSON.stringify({items, next_after_receipt_id: next}) : ""), "a read of the session waits")
        settle()
    }
    function reads(...after) { compare(orbit.reviewReads(), after.map(receipt => JSON.stringify({after_receipt_id: receipt})).join(" ")) }
    // The texts that a screen reader hears otherwise; a button has the name of its text.
    function misnamed(panel) {
        return labels(panel).filter(part => orbit.nameOf(part.parent.contentItem === part ? part.parent : part) !== part.text)
    }
    // The page says exactly this, to a screen reader too, and all of it can be read on the way down by the page keys.
    function check(picture, language, dark, expected, stop = "menuReview") {
        choose(language, dark)
        const flick = view(), panel = shown("reviewPanel"), tab = item("menuReview"), title = words[language].title, parts = labels(panel)
        compare([texts(panel), misnamed(panel), win.activeFocusItem?.objectName], [expected, [], stop])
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
        const first = w => [w.refresh, w.next, "Twitch", "Cheer", "Bits", "250", "Name", "Ada", w.arrival, at, w.reason, w.preview, w.decline,
                            w.tip, w.amount, "4.20 USD", "Name", "<b>A</b>  B", w.arrival, at, w.payment, w.unknown, ...w.five, w.preview, w.decline]
        const second = w => [w.refresh, "Twitch", w.sub, w.amount, w.unknown, "Name", w.unknown, w.arrival, at, w.reason, w.preview, w.decline,
                             "Twitch", w.resub, w.amount, w.unknown, "Name", "Ada", w.arrival, at, w.reason, w.preview, w.decline]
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
        const said = w => [w.refresh, w.tip, w.amount, "5.04 USD", "Name", "é".repeat(80) + "…", w.arrival, at, w.reported, w.rates, w.preview, w.decline,
                           w.tip, w.amount, "4.20 EUR", "Name", "Ada", w.arrival, at, w.reported, w.repeated, w.preview, w.decline,
                           "Twitch", w.bundle, w.gifts, "3", "Name", "Ada", w.arrival, at, w.reason, w.interrupted, w.end]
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

    // The page P: a gift bundle whose acceptance was cut off, a Cheer and a tip whose credit was.
    function answerP() {
        const open = {needs_resume: true, resume_unit: "U1"}, credit = Object.assign({automatic: true}, open)
        answer([row(0, "gift_bundle", "3", "Ada", open), row(1, "cheer", "250", "Ada", credit), Object.assign(tip(2, "5.04", "USD", "Ada", reported), credit)], "3")
    }
    // What P says in the words `w`, with the question on the row `asked` and a notice.
    function saidP(w, asked = 0, ...notice) {
        const below = row => row === asked ? [w.question, w.resume, w.cancel] : [w.resume]
        return [w.refresh, w.next, ...notice, "Twitch", w.bundle, w.gifts, "3", "Name", "Ada", w.arrival, at, w.reason, w.interrupted, w.end,
                "Twitch", "Cheer", "Bits", "250", "Name", "Ada", w.arrival, at, w.credit, ...below(1),
                w.tip, w.amount, "5.04 USD", "Name", "Ada", w.arrival, at, w.reported, w.credit, ...below(2)]
    }
    // P while `stop` on a card has the focus.
    function checkCard(picture, asked, stop) {
        checkStop(picture, stop, w => saidP(w, asked), w => asked ? [w.question, w.resume, w.cancel] : [w.resume])
    }
    // The page says exactly this while `stop` has the focus: every text, and those `near` it with its mark in view.
    function checkStop(picture, stop, said, near) {
        for (const [language, dark, ink] of [["de", true, "#52bfe0"], ["en", false, "#0b6685"]]) {
            choose(language, dark)
            const w = words[language], panel = shown("reviewPanel"), button = shown(stop)
            compare([texts(panel), misnamed(panel), win.activeFocusItem?.objectName, orbit.nameOf(button)], [said(w), [], stop, stop === "reviewReason" ? said(w).includes(w.why) ? w.why : w.whyNot : stop === "reviewRate" ? w.rateInput : button.text])
            verify(orbit.inView(button) && orbit.framePixels(button, ink) > 2 * button.width, "focus mark")
            const spots = labels(panel).map(part => part.mapToItem(panel, 0, 0, part.width, part.height))
            verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
            const seen = orbit.survey(win.contentItem)
            compare([seen.problems, near(w).filter(text => !seen.drawn.includes(text))], ["", []])
            verify(orbit.capture(["review", picture, language].join("-")) && view().contentWidth <= view().width + 0.5, "picture, nothing sideways")
        }
    }
    function key(code, stop) {
        keyClick(code)
        settle()
        compare([win.activeFocusItem.objectName, orbit.inView(win.activeFocusItem)], [stop, true])
    }

    function test_ReviewU1_released() {
        const {en, de} = words
        enter({capabilities: withRules.concat("api.contribution-review.v1")})
        orbit.timeZone(false)
        press("menuReview")
        answerP()
        check("held", "en", false, saidP(en))
        check("held", "de", true, saidP(de))
        tabTo("reviewResume1")
        view().contentY = 150 // Here the question has room below, so that nothing moves.
        key(Qt.Key_Space, "reviewCancel")
        compare(view().contentY, 150, "a question turns no page")
        checkCard("ask", 1, "reviewCancel")
        for (const [code, stop] of [[Qt.Key_Backtab, "reviewConfirm"], [Qt.Key_Backtab, "reviewEnd0"], [Qt.Key_Backtab, "reviewNext"], [Qt.Key_Tab, "reviewEnd0"], [Qt.Key_Tab, "reviewConfirm"],
                                    [Qt.Key_Tab, "reviewCancel"], [Qt.Key_Tab, "reviewResume2"], [Qt.Key_Backtab, "reviewCancel"]])
            key(code, stop)
        key(Qt.Key_Space, "reviewResume1")
        checkCard("kept", 0, "reviewResume1")
        compare(orbit.resumes(), [])
        key(Qt.Key_Space, "reviewCancel")
        key(Qt.Key_Backtab, "reviewConfirm")
        checkCard("confirm", 1, "reviewConfirm")
        reads(null)
        key(Qt.Key_Space, "menuReview")
        verify(!item("reviewRefresh").enabled && hidden("reviewNext", "reviewResume1", "reviewResume2", "reviewConfirm", "reviewCancel"))
        check("sending", "en", false, [en.refresh, en.wait])
        reads(null)
        verify(orbit.resumeAnswer(200), "one Resume waits")
        reads(null, null)
        answer([])
        check("released", "en", false, [en.refresh, en.released, en.empty])
        check("released", "de", true, [de.refresh, de.released, de.empty])
        reads(null, null)
        compare(orbit.resumes(), ["1 2 U1"])
    }

    function test_ReviewU2_unsure() {
        const {en, de} = words
        enter({capabilities: withRules.concat("api.contribution-review.v1"), language: "de"})
        orbit.timeZone(false)
        click("menuReview")
        answerP()
        check("mouse-p", "de", true, saidP(de))
        click("reviewResume2")
        checkCard("tip", 2, "reviewCancel")
        click("menuServer")
        click("menuReview")
        reads(null, null)
        answerP()
        check("back", "en", false, saidP(en))
        compare(orbit.resumes(), [])
        click("reviewResume2")
        click("reviewConfirm")
        compare(orbit.resumes(), ["2 3 U1"])
        verify(orbit.resumeAnswer(503), "one Resume waits")
        reads(null, null, null)
        answerP()
        check("unsure", "en", false, saidP(en, 0, en.unsure))
        check("unsure", "de", true, saidP(de, 0, de.unsure))
        reads(null, null, null)
        compare(orbit.resumes(), ["2 3 U1"])
    }

    // The texts of a page while the end of its cut-off acceptance is asked for, and its card while `stop` has the focus.
    function asking(said, w) {
        const at = said.indexOf(w.end)
        return [...said.slice(0, at), w.endQuestion, w.end, w.cancel, ...said.slice(at + 1)]
    }
    function checkEnd(picture, stop, said) { checkStop(picture, stop, w => asking(said(w), w), w => [w.endQuestion, w.end, w.cancel]) }

    function test_ReviewDU1_keyboard() {
        const {en, de} = words
        const held = w => [w.refresh, w.ended, "Twitch", w.bundle, w.gifts, "3", "Name", "Ada", w.arrival, at, w.reason, w.preview, w.decline]
        enter({capabilities: withRules.concat("api.contribution-review.v1")})
        orbit.timeZone(false)
        press("menuReview")
        answerP()
        tabTo("reviewEnd0")
        key(Qt.Key_Space, "reviewCancel")
        checkEnd("end-ask", "reviewCancel", saidP)
        key(Qt.Key_Escape, "reviewEnd0")
        checkStop("end-kept", "reviewEnd0", saidP, w => [w.end])
        key(Qt.Key_Space, "reviewCancel")
        key(Qt.Key_Backtab, "reviewConfirm")
        key(Qt.Key_Space, "menuReview")
        check("end-sending", "en", false, [en.refresh, en.wait])
        reads(null)
        verify(orbit.resumeAnswer(200), "one Resume waits")
        answer([row(0, "gift_bundle", "3", "Ada")])
        check("ended", "en", false, held(en))
        check("ended", "de", true, held(de))
        reads(null, null)
        compare([orbit.previews(), orbit.resumes()], [[], ["0 1 U1"]])
    }

    function test_ReviewDU2_mouse() {
        const {en, de} = words
        const open = Object.assign(tip(0, "4.20", "EUR", "Ada", reported, "settlement_review_required", "paused"), {needs_resume: true, resume_unit: "U1"})
        const said = (w, ...notice) => [w.refresh, ...notice, w.tip, w.amount, "4.20 EUR", "Name", "Ada", w.arrival, at, w.reported, w.five[1], w.five[4], w.interrupted, w.end]
        enter({capabilities: withRules.concat("api.contribution-review.v1"), language: "de"})
        orbit.timeZone(false)
        click("menuReview")
        answer([open])
        click("reviewEnd0")
        checkEnd("end-tip", "reviewCancel", w => said(w))
        click("reviewCancel")
        compare([win.activeFocusItem.objectName, orbit.resumes()], ["reviewEnd0", []])
        click("reviewEnd0")
        click("reviewConfirm")
        verify(orbit.resumeAnswer(503), "one Resume waits")
        answer([open])
        check("end-unsure", "en", false, said(en, en.endUnsure))
        check("end-unsure", "de", true, said(de, de.endUnsure))
        reads(null, null)
        click("reviewRefresh")
        answerP()
        click("reviewResume2")
        checkCard("credit-ask", 2, "reviewCancel")
        click("reviewCancel")
        click("reviewResume1")
        click("reviewConfirm")
        compare(orbit.resumes(), ["0 1 U1", "1 2 U1"])
        verify(orbit.resumeAnswer(200), "one Resume waits")
        answer([])
        check("credit-released", "en", false, [en.refresh, en.released, en.empty])
        reads(null, null, null, null)
        compare([orbit.previews(), orbit.resumes()], [[], ["0 1 U1", "1 2 U1"]])
    }

    // Clicks twice at one point near the left edge of this button. The first click shows `next`, the second one hits what is there now.
    function clickTwice(name, next) {
        shown(name).forceActiveFocus(Qt.TabFocusReason)
        settle()
        const spot = item(name).mapToItem(win.contentItem, 8, item(name).height / 2)
        for (let i = 0; i < 2; ++i) {
            mouseClick(win.contentItem, spot.x, spot.y)
            settle()
            verify(i || shown(next))
        }
    }

    // #2004: no place holds a button that opens and then the one that sends.
    function test_ReviewDU3_again() {
        const {en} = words, said = () => texts(shown("reviewPanel"))
        enterB(click, "en")
        clickTwice("reviewPreview0", "reviewCalculate")
        compare([orbit.previews(), orbit.resumes()], [[], []], "a second click asks for nothing")
        verify(shown("reviewCalculate").enabled && orbit.capture("review-again-preview"))
        click("reviewRefresh")
        answerP()
        clickTwice("reviewEnd0", "reviewConfirm")
        compare([said(), orbit.resumes(), orbit.capture("review-again-end")], [asking(saidP(en), en), [], true])
        clickTwice("reviewConfirm", "reviewRefresh")
        compare([said(), orbit.capture("review-again-sending")], [[en.refresh, en.wait], true])
        reads(null, null)
        compare([orbit.previews(), orbit.resumes()], [[], ["0 1 U1"]])
    }

    // Opens the page B: a Cheer, and a tip of the pause whose payment waits for a review.
    function enterB(by, language) {
        enter({capabilities: withRules.concat("api.contribution-review.v1"), language})
        orbit.timeZone(false)
        by("menuReview")
        answer([row(0, "cheer", "250", "Ada"), tip(1, "4.20", "EUR", "Ada", reported, "settlement_review_required", "paused")], "2")
    }
    // B while `stop` has the focus and the preview of the card `open` is shown with these answers, if one is. All of it can be read by the page keys too.
    function checkB(picture, stop, open = -1, answered = w => []) {
        const below = (w, card) => card !== open ? [w.preview, w.decline] : [...(card ? w.count : []), ...answered(w), w.calculate, w.close]
        const said = w => [w.refresh, w.next, "Twitch", "Cheer", "Bits", "250", "Name", "Ada", w.arrival, at, w.reason, ...below(w, 0),
                           w.tip, w.amount, "4.20 EUR", "Name", "Ada", w.arrival, at, w.reported, w.five[1], w.five[4], ...below(w, 1)]
        checkStop(picture, stop, said, w => below(w, open < 0 ? 0 : open))
        const before = view().contentY
        view().contentY = 0
        check(picture, "en", false, said(words.en), stop)
        view().contentY = before
    }
    function figures(w) {
        const [title, change, repaid, limited, score, crossings] = w.estimate
        return [title, change, "+0:00:02", repaid, "0:00:00", limited, "0:00:03", score, "+2.5", crossings, "1\n2"]
    }
    function ready(w) { return [...figures(w), w.why, w.accept] }
    // An Accept that was credited: only what the server says, without the milestones of the estimate.
    function won(w) { return [w.accepted, ...figures(w).slice(1, 9)] }
    // Both choices are checkboxes with these states and the names of their texts.
    function boxes(...on) {
        const found = ["reviewPaused", "reviewReported"].map(shown)
        compare(found.map(box => [orbit.roleOf(box), orbit.nameOf(box), orbit.checkedOf(box)]), on.map((state, i) => [Accessible.CheckBox, words.en.count[i], state]))
    }

    function test_ReviewPU1_keyboard() {
        enterB(press, "en")
        tabTo("reviewPreview0")
        key(Qt.Key_Space, "reviewCalculate")
        checkB("open", "reviewCalculate", 0)
        compare(orbit.previews(), [])
        key(Qt.Key_Space, "reviewClose")
        checkB("asking", "reviewClose", 0, w => [w.wait])
        verify(["reviewRefresh", "reviewNext", "reviewCalculate"].every(name => !shown(name).enabled), "one request at a time")
        verify(orbit.previewAnswer(), "one preview waits")
        checkB("ready", "reviewClose", 0, ready)
        for (const [code, stop] of [[Qt.Key_Backtab, "reviewCalculate"], [Qt.Key_Backtab, "reviewReason"], [Qt.Key_Backtab, "reviewNext"], [Qt.Key_Tab, "reviewReason"], [Qt.Key_Tab, "reviewCalculate"],
                                    [Qt.Key_Tab, "reviewClose"], [Qt.Key_Tab, "reviewPreview1"], [Qt.Key_Backtab, "reviewClose"], [Qt.Key_Space, "reviewPreview0"]])
            key(code, stop)
        checkB("closed", "reviewPreview0")
        reads(null)
        compare([orbit.previews(), orbit.resumes()], [["0 1 accept"], []])
    }

    function test_ReviewPU2_mouse() {
        const both = "1 2 accept paused,accept_labelled_completion"
        enterB(click, "de")
        click("reviewPreview1")
        checkB("choices", "reviewPaused", 1)
        boxes(false, false)
        click("reviewReported")
        click("reviewPaused")
        boxes(true, true)
        click("reviewCalculate")
        verify(["reviewPaused", "reviewReported", "reviewCalculate"].every(name => !shown(name).enabled), "one request at a time")
        verify(orbit.previewAnswer(), "one preview waits")
        checkB("both", "reviewClose", 1, ready)
        press("reviewReported")
        checkB("changed", "reviewReported", 1)
        boxes(true, false)
        compare(orbit.previews(), [both])
        click("reviewCalculate")
        verify(orbit.previewAnswer("settlement"), "one preview waits")
        checkB("blocked", "reviewClose", 1, w => w.blocked)
        click("reviewClose")
        compare(win.activeFocusItem.objectName, "reviewPreview1")
        click("reviewPreview1")
        boxes(false, false)
        reads(null)
        compare([orbit.previews(), orbit.resumes()], [[both, "1 2 accept paused"], []])
    }

    // The page without a card says exactly this, in both languages.
    function checkBoth(picture, said) {
        check(picture, "en", false, said(words.en))
        check(picture, "de", true, said(words.de))
    }
    // What was typed as the reason, and whether it can be sent.
    function typed(text, sends) { compare([shown("reviewReason").text, shown("reviewAccept").enabled], [text, sends]) }

    function test_ReviewAU3_keyboard() {
        enterB(press, "en")
        tabTo("reviewPreview0")
        key(Qt.Key_Space, "reviewCalculate")
        key(Qt.Key_Space, "reviewClose")
        verify(orbit.previewAnswer(), "one preview waits")
        settle()
        key(Qt.Key_Backtab, "reviewCalculate")
        key(Qt.Key_Backtab, "reviewReason")
        typed("", false)
        type("reviewReason", "é".repeat(128) + "x")
        typed("é".repeat(128) + "x", false)
        compare(orbit.describe(item("reviewReason")), words.en.wrong)
        checkB("invalid", "reviewReason", 0, w => [...figures(w), w.why, w.wrong, w.accept])
        type("reviewReason", "checked")
        key(Qt.Key_Return, "reviewReason")
        typed("checked", true)
        key(Qt.Key_Tab, "reviewAccept")
        checkB("enabled", "reviewAccept", 0, ready)
        compare(orbit.decisions(), [])
        key(Qt.Key_Space, "menuReview")
        checkBoth("deciding", w => [w.refresh, w.wait])
        verify(!item("reviewRefresh").enabled && orbit.decisionAnswer(200), "one decision waits")
        answer([])
        checkBoth("credited", w => [w.refresh, ...won(w), w.empty])
        for (const language of ["de", "en"]) {
            choose(language)
            compare(qsTrId("review.conflict"), words[language].conflict) // The models show when it is said.
        }
        reads(null, null)
        compare([orbit.previews(), orbit.decisions()], [["0 1 accept"], ["0 1 : checked"]])
    }

    function test_ReviewAU4_mouse() {
        const both = "paused,accept_labelled_completion"
        const unclear = w => [w.unclear, w.tip, w.amount, "4.20 EUR", "Name", "Ada", w.arrival, at, w.again]
        enterB(click, "en")
        for (const button of ["reviewPreview1", "reviewReported", "reviewPaused", "reviewCalculate"])
            click(button)
        verify(orbit.previewAnswer(), "one preview waits")
        settle()
        type("reviewReason", "checked")
        typed("checked", true)
        click("reviewPaused")
        typed("checked", false)
        click("reviewPaused")
        boxes(true, true)
        typed("checked", false)
        click("reviewCalculate")
        typed("checked", false)
        verify(orbit.previewAnswer(), "one preview waits")
        settle()
        typed("checked", true)
        checkB("again", "reviewClose", 1, ready)
        // No place of Accept is one of a choice, of a button that opens or of one at the right, also after a scroll.
        for (const language of ["de", "en"]) {
            choose(language)
            const strip = name => shown(name).mapToItem(win.contentItem, 0, 0, shown(name).width, 1), accept = strip("reviewAccept")
            const near = ["reviewPaused", "reviewReported", "reviewPreview0", "reviewReason", "reviewCalculate", "reviewClose"].map(strip)
            compare(near.map(part => part.right <= accept.x || part.x >= accept.right), near.map(() => true))
        }
        clickTwice("reviewAccept", "reviewRefresh")
        check("sending-accept", "en", false, [words.en.refresh, words.en.wait])
        compare(orbit.decisions(), ["1 2 " + both + ": checked"])
        verify(orbit.decisionAnswer(503), "one decision waits")
        settle()
        checkBoth("unclear", w => [w.refresh, ...unclear(w)])
        click("menuServer")
        click("menuReview")
        reads(null, null)
        answer([])
        checkBoth("unclear-empty", w => [w.refresh, ...unclear(w), w.empty])
        click("reviewRetry")
        check("retrying", "en", false, [words.en.refresh, words.en.wait])
        verify(orbit.decisionAnswer(200), "the same decision waits")
        answer([])
        checkBoth("retried", w => [w.refresh, ...won(w), w.empty])
        reads(null, null, null)
        const asked = "1 2 accept " + both
        compare([orbit.previews(), orbit.decisions()], [[asked, asked], ["1 2 " + both + ": checked", "again"]])

        // R416D2-1: without its estimate the page gets shorter, and Retry can come to rest where a choice of another card was
        // clicked. A second click there sends nothing, because an open card locks Retry.
        const sent = orbit.decisions().concat("0 1 : checked"), where = name => shown(name).mapToItem(win.contentItem, 0, 0, shown(name).width, shown(name).height)
        const calculated = (...buttons) => {
            buttons.concat("reviewCalculate").forEach(click)
            verify(orbit.previewAnswer(), "one preview waits")
            settle()
        }
        choose("en")
        click("reviewRefresh")
        answer([row(0, "cheer", "250", "Ada")])
        calculated("reviewPreview0")
        type("reviewReason", "checked")
        click("reviewAccept")
        verify(orbit.decisionAnswer(503), "one decision waits")
        settle()
        click("reviewRefresh")
        answer([tip(1, "4.20", "EUR", "Ada", reported, "paused")])
        calculated("reviewPreview0", "reviewPaused")
        view().contentY = view().contentHeight - view().height
        settle()
        const choice = where("reviewPaused"), spot = Qt.point(choice.x + 24, choice.y + 12)
        mouseClick(win.contentItem, spot.x, spot.y)
        settle()
        const retry = where("reviewRetry")
        console.info("clicked", spot, "in the choice", choice, "which leaves its place to Retry", retry)
        verify(spot.x > retry.x && spot.x < retry.right && spot.y > retry.y && spot.y < retry.bottom, "Retry is under the pointer")
        mouseClick(win.contentItem, spot.x, spot.y)
        settle()
        compare(orbit.decisions(), sent, "a second click sends nothing")
        verify(!shown("reviewRetry").enabled && !shown("reviewPaused").checked && orbit.capture("review-retry-locked"), "an open card locks Retry")
        for (const language of ["de", "en"]) {
            choose(language)
            const {locked} = words[language], why = labels(shown("reviewPanel")).find(part => part.text === locked), button = where("reviewRetry")
            verify(!!why, "it says why it is locked")
            const beside = why.mapToItem(win.contentItem, 0, 0, why.width, why.height)
            verify(beside.x >= button.right && beside.y >= button.y && beside.bottom <= button.bottom, "beside the button")
            compare([orbit.describe(item("reviewRetry")), orbit.survey(win.contentItem).problems, orbit.capture("review-retry-why-" + language)], [locked, "", true])
        }
        clickTwice("reviewClose", "reviewRetry")
        verify(!texts(shown("reviewPanel")).includes(words.en.locked) && !orbit.describe(item("reviewRetry")), "no card locks it now")
        compare([orbit.decisions(), shown("reviewRetry").enabled], [sent, true], "Close sends nothing and frees Retry")
        click("reviewRetry")
        verify(orbit.decisionAnswer(200), "the same decision waits")
        answer([])
        check("retried-cheer", "en", false, [words.en.refresh, ...won(words.en), words.en.empty])
        reads(null, null, null, null, null, null)
        compare([orbit.previews(), orbit.decisions()], [[asked, asked, "0 1 accept", "1 2 accept paused"], sent.concat("again")])
    }

    // The three ways to a rate are checkboxes with these states and the names of their texts.
    function ways(...on) {
        const found = ["reviewRecorded", "reviewDirect", "reviewInverse"].map(shown)
        compare(found.map(box => [orbit.roleOf(box), orbit.nameOf(box), orbit.checkedOf(box)]), on.map((state, i) => [Accessible.CheckBox, words.en.ways[i], state]))
    }
    // Opens the tip that waits only for a rate, and its card, on which nothing is chosen.
    function enterR(by) {
        enter({capabilities: withRules.concat("api.contribution-review.v1")})
        orbit.timeZone(false)
        by("menuReview")
        answer([tip(0, "5.04", "USD", "Ada", reported, "missing_rate")])
        by("reviewPreview0")
        ways(false, false, false)
        compare([win.activeFocusItem.objectName, hidden("reviewRate"), orbit.previews()], ["reviewRecorded", true, []])
    }
    // That page while `stop` has the focus, with what the input and the answer say, and what is `near` it. The rest is read by the page keys.
    function checkR(picture, stop, input, answered, near) {
        const said = w => [w.refresh, w.tip, w.amount, "5.04 USD", "Name", "Ada", w.arrival, at, w.reported, w.five[3], ...w.ways, ...input(w), ...answered(w), w.calculate, w.close]
        checkWhole(picture, stop, said, near)
    }
    // The page says exactly this while `stop` has the focus, and all of it can be read by the page keys too, in both languages.
    function checkWhole(picture, stop, said, near) {
        checkStop(picture, stop, said, near)
        const before = view().contentY
        for (const language of ["de", "en"]) {
            choose(language, language === "de")
            view().contentY = 0
            check(picture, language, language === "de", said(words[language]), stop)
        }
        view().contentY = before
    }
    function valued(w) { return [w.rate, "1 USD = 0.833333… EUR", w.converted, "4.2 EUR"] }
    // Accept has no place above or below a choice, an input, the button that opened the card or one at the right, whatever is scrolled.
    function apart(...inputs) {
        for (const language of ["de", "en"]) {
            choose(language)
            const strip = name => item(name).mapToItem(win.contentItem, 0, 0, item(name).width, 1), accept = strip("reviewAccept")
            const others = ["reviewRecorded", "reviewDirect", "reviewInverse", "reviewPreview0", "reviewReason", "reviewCalculate", "reviewClose", ...inputs].map(strip)
            compare(others.map(part => part.right <= accept.x || part.x >= accept.right), others.map(() => true))
        }
    }

    function test_ReviewRU1_keyboard() {
        const asked = "0 1 accept use_recorded_rate", none = w => [], near = w => [w.why, w.accept, w.calculate, w.close]
        enterR(press)
        checkR("rate-open", "reviewRecorded", none, none, w => w.ways)
        for (const [code, stop] of [[Qt.Key_Tab, "reviewDirect"], [Qt.Key_Tab, "reviewInverse"], [Qt.Key_Tab, "reviewCalculate"], [Qt.Key_Tab, "reviewClose"], [Qt.Key_Backtab, "reviewCalculate"],
                                    [Qt.Key_Backtab, "reviewInverse"], [Qt.Key_Backtab, "reviewDirect"], [Qt.Key_Backtab, "reviewRecorded"], [Qt.Key_Space, "reviewRecorded"]])
            key(code, stop)
        ways(true, false, false)
        tabTo("reviewCalculate")
        key(Qt.Key_Space, "reviewClose")
        checkR("rate-asking", "reviewClose", none, w => [w.wait], w => [w.wait, w.calculate, w.close])
        verify(["reviewRecorded", "reviewDirect", "reviewInverse", "reviewCalculate"].every(name => !shown(name).enabled), "one request at a time")
        // The same rate and value from the provider, then from a temporary rate and a provider that is not known, then from a fixed one.
        const steps = [["rate-fetched", [["Frankfurter/ECB", "2026-12-01"]], w => [w.fetched, "Frankfurter/ECB", w.day, "1 December 2026"]],
                       ["rate-temporary", [["temporary"], ["a"]], w => [w.temporary, w.day, w.unknown, w.fetched, w.unknown, w.day, w.unknown]],
                       ["rate-pinned", [["pinned"]], w => [w.pinned, w.day, w.unknown]]]
        steps.forEach(([picture, sources, lines], i) => {
            if (i) {
                tabTo("reviewCalculate")
                key(Qt.Key_Space, "reviewClose")
                typed("checked", false)
            }
            verify(orbit.rateAnswer("5/6 21/5", sources.map(source => orbit.rateSource(...source)).join(",")), "one preview waits")
            settle()
            checkR(picture, "reviewClose", none, w => [...valued(w), ...lines(w), ...ready(w)], near)
            if (!i)
                type("reviewReason", "checked")
            typed("checked", true)
        })
        apart()
        compare(orbit.rateDecisions(), [])
        tabTo("reviewAccept")
        key(Qt.Key_Space, "menuReview")
        verify(orbit.decisionAnswer(200), "one decision waits")
        answer([])
        checkBoth("rate-credited", w => [w.refresh, ...won(w), w.empty])
        reads(null, null)
        compare([orbit.ratePreviews(), orbit.rateDecisions()], [[asked, asked, asked], [asked + ": checked"]])
    }

    function test_ReviewRU2_mouse() {
        const {en} = words, asked = "0 1 accept manual_inverse_rate 1.2000", none = w => [], label = w => [w.rateInput]
        const calculated = () => {
            click("reviewCalculate")
            verify(orbit.rateAnswer("5/6 21/5", "manual_inverse_rate 1.2000"), "one preview waits")
            settle()
        }
        enterR(click)
        click("reviewDirect")
        ways(false, true, false)
        compare([shown("reviewRate").text, shown("reviewCalculate").enabled, orbit.describe(item("reviewRate"))], ["", false, ""])
        type("reviewRate", "1,2")
        key(Qt.Key_Return, "reviewRate")
        compare([shown("reviewCalculate").enabled, orbit.describe(item("reviewRate")), orbit.previews()], [false, en.rateWrong, []])
        checkR("rate-invalid", "reviewRate", w => [w.rateInput, w.rateWrong], none, w => [w.rateInput, w.rateWrong])
        compare(item("reviewRate").text, "1,2")
        click("reviewInverse")
        ways(false, false, true)
        compare(shown("reviewRate").text, "")
        item("reviewRate").forceActiveFocus(Qt.TabFocusReason)
        for (const sign of "1.2000")
            keyClick(sign)
        compare(item("reviewRate").text, "1.2000")
        calculated()
        checkR("rate-by-hand", "reviewClose", label, w => [w.entered, "1 EUR = 1.2000 USD", ...valued(w), ...ready(w)], w => [w.why, w.accept, w.calculate, w.close])
        type("reviewReason", "checked")
        typed("checked", true)
        orbit.setByTool(item("reviewRate"), "1.200")
        settle()
        typed("checked", false)
        checkR("rate-edited", "reviewReason", label, w => [w.why, w.accept], w => [w.why, w.accept])
        type("reviewRate", "1.2000")
        typed("checked", false)
        calculated()
        typed("checked", true)
        apart("reviewRate")
        clickTwice("reviewAccept", "reviewRefresh")
        check("rate-sending", "en", false, [en.refresh, en.wait])
        compare(orbit.rateDecisions(), [asked + ": checked"])
        verify(orbit.decisionAnswer(503), "one decision waits")
        settle()
        checkBoth("rate-unclear", w => [w.refresh, w.unclear, w.tip, w.amount, "5.04 USD", "Name", "Ada", w.arrival, at, w.again])
        click("reviewRetry")
        verify(orbit.decisionAnswer(200), "the same decision waits")
        answer([])
        checkBoth("rate-retried", w => [w.refresh, ...won(w), w.empty])
        reads(null, null)
        compare([orbit.ratePreviews(), orbit.rateDecisions()], [[asked, asked], [asked + ": checked", "again"]])
    }

    // The lines and the parts of a card of a rejection: that are always there, and to reject it.
    function refusing(w) { return [w.final, w.whyNot, w.reject, w.close] }
    function cheer(w) { return ["Twitch", "Cheer", "Bits", "250", "Name", "Ada", w.arrival, at, w.reason] }

    function test_ReviewEU1_keyboard() {
        const {en} = words, asked = "0 1 reject", ready = w => [...figures(w), ...refusing(w)]
        const page = below => w => [w.refresh, ...cheer(w), ...below(w)]
        enter({capabilities: withRules.concat("api.contribution-review.v1")})
        orbit.timeZone(false)
        press("menuReview")
        answer([row(0, "cheer", "250", "Ada")])
        tabTo("reviewRejection0")
        key(Qt.Key_Space, "reviewClose")
        compare(orbit.previews(), [asked])
        checkStop("reject-asking", "reviewClose", page(w => [w.wait, w.close]), w => [w.wait, w.close])
        verify(hidden("reviewReason", "reviewReject", "reviewAccept", "reviewCalculate") && orbit.rejectAnswer(), "one preview waits")
        settle()
        checkWhole("reject-ready", "reviewClose", page(ready), refusing)
        key(Qt.Key_Escape, "reviewRejection0")
        checkStop("reject-openers", "reviewRejection0", page(w => [w.preview, w.decline]), w => [w.preview, w.decline])
        key(Qt.Key_Space, "reviewClose")
        verify(orbit.rejectAnswer(), "another preview waits")
        settle()
        for (const [code, stop] of [[Qt.Key_Backtab, "reviewReason"], [Qt.Key_Backtab, "reviewRefresh"], [Qt.Key_Tab, "reviewReason"], [Qt.Key_Tab, "reviewClose"], [Qt.Key_Backtab, "reviewReason"]])
            key(code, stop)
        type("reviewReason", "é".repeat(128) + "x")
        compare([shown("reviewReject").enabled, orbit.describe(item("reviewReason"))], [false, en.wrong])
        checkStop("reject-invalid", "reviewReason", page(w => [...figures(w), w.final, w.whyNot, w.wrong, w.reject, w.close]), w => [w.final, w.whyNot, w.wrong, w.reject])
        type("reviewReason", "checked")
        key(Qt.Key_Return, "reviewReason")
        compare([shown("reviewReject").enabled, orbit.decisions()], [true, []])
        for (const [code, stop] of [[Qt.Key_Tab, "reviewReject"], [Qt.Key_Tab, "reviewClose"], [Qt.Key_Backtab, "reviewReject"]])
            key(code, stop)
        checkWhole("reject-reason", "reviewReject", page(ready), refusing)
        compare([item("reviewReason").text, orbit.describe(item("reviewReject"))], ["checked", en.final])
        key(Qt.Key_Space, "menuReview")
        checkBoth("rejecting", w => [w.refresh, w.wait])
        verify(!item("reviewRefresh").enabled && orbit.decisionAnswer(200), "one decision waits")
        answer([])
        checkBoth("rejected", w => [w.refresh, w.rejected, w.empty])
        for (const language of ["de", "en"]) {
            choose(language)
            compare(qsTrId("review.reject_conflict"), words[language].rejectConflict) // The models show when it is said.
        }
        reads(null, null)
        compare([orbit.previews(), orbit.decisions()], [[asked, asked], ["0 1 reject: checked"]])
    }

    function test_ReviewEU2_mouse() {
        const {en} = words, open = {needs_resume: true, resume_unit: "U1"}, places = []
        // Where these stand across the window, in both languages and whatever is scrolled.
        const note = (...names) => {
            for (const language of ["de", "en"]) {
                choose(language, language === "de")
                places.push(...names.map(name => ({name, language, at: shown(name).mapToItem(win.contentItem, 0, 0, shown(name).width, 1)})))
            }
        }
        const summary = w => [w.tip, w.amount, "4.20 EUR", "Name", "Ada", w.arrival, at], unclear = w => [w.refresh, w.rejectUnclear, ...summary(w), w.rejectAgain]
        enter({capabilities: withRules.concat("api.contribution-review.v1")})
        orbit.timeZone(false)
        click("menuReview")
        answer([tip(0, "5.04", "USD", "Ada", reported, "settlement_review_required", "valuation_unresolved", "paused"), tip(1, "4.20", "EUR", "Ada", reported, "repeated_payment_reference"),
                row(2, "cheer", "250", "Ada", Object.assign({automatic: true}, open)), row(3, "gift_bundle", "3", "Ada", open)])
        note("reviewRejection0", "reviewPreview0", "reviewRejection1", "reviewPreview1")
        for (const name of ["reviewResume2", "reviewEnd3"]) {
            click(name)
            note("reviewConfirm")
            click("reviewCancel")
        }
        for (const button of ["reviewPreview0", "reviewReported", "reviewPaused", "reviewInverse"])
            click(button)
        type("reviewRate", "1.2000")
        click("reviewCalculate")
        verify(orbit.rateAnswer("5/6 21/5", "manual_inverse_rate 1.2000"), "one preview waits")
        settle()
        note("reviewPaused", "reviewReported", "reviewRecorded", "reviewDirect", "reviewInverse", "reviewRate", "reviewReason", "reviewAccept", "reviewCalculate", "reviewClose", "reviewRejection1")
        click("reviewClose")
        click("reviewRejection1")
        verify(orbit.rejectAnswer("repeated_payment", false), "one preview waits")
        settle()
        for (const language of ["de", "en"]) {
            choose(language, language === "de")
            const said = texts(shown("reviewPanel")), {kept, repeated, close} = words[language]
            compare([said.slice(said.indexOf(kept), said.indexOf(close) + 1), hidden("reviewReason", "reviewReject"), win.activeFocusItem.objectName], [[kept, repeated, close], true, "reviewClose"])
            compare([orbit.survey(win.contentItem).problems, orbit.capture("review-reject-refused-" + language)], ["", true])
        }
        note("reviewClose")
        click("reviewClose")
        compare(win.activeFocusItem.objectName, "reviewRejection1")
        click("reviewRefresh")
        answer([tip(4, "4.20", "EUR", "Ada", reported, "settlement_review_required")])
        click("reviewRejection0")
        verify(orbit.rejectAnswer("settlement"), "one preview waits")
        settle()
        checkWhole("reject-settlement", "reviewClose", w => [w.refresh, ...summary(w), w.reported, w.five[1], ...w.blocked, ...refusing(w)], refusing)
        type("reviewReason", "checked")
        note("reviewReject", "reviewReason", "reviewClose")
        view().contentY = view().contentHeight - view().height
        note("reviewReject")
        clickTwice("reviewReject", "reviewRefresh")
        compare([orbit.decisions(), orbit.decisionAnswer(503)], [["4 5 reject: checked"], true], "one decision")
        settle()
        checkBoth("reject-unclear", unclear)
        click("reviewRefresh")
        answer([row(5, "cheer", "250", "Ada")])
        checkBoth("reject-elsewhere", w => [...unclear(w), ...cheer(w), w.preview, w.decline])
        note("reviewRetry")
        click("reviewPreview0")
        checkStop("reject-locked", "reviewCalculate", w => [...unclear(w), w.locked, ...cheer(w), w.calculate, w.close], w => [w.calculate, w.close])
        compare([shown("reviewRetry").enabled, orbit.describe(item("reviewRetry"))], [false, en.locked])
        click("reviewClose")
        click("reviewRetry")
        verify(orbit.decisionAnswer(200), "the same decision waits")
        answer([])
        checkBoth("reject-retried", w => [w.refresh, w.rejected, w.empty])
        // Accept and Reject share one place, which nothing else ever has.
        const final = ["reviewAccept", "reviewReject"]
        for (const one of places.filter(place => final.includes(place.name)))
            compare(places.filter(place => place.language === one.language && (final.includes(place.name) ? place.at.x !== one.at.x || place.at.width !== one.at.width
                                                                                                         : place.at.x < one.at.right && place.at.right > one.at.x)), [], one.name)
        reads(null, null, null, null)
        compare([orbit.previews(), orbit.decisions()], [["0 1 accept paused,accept_labelled_completion manual_inverse_rate 1.2000", "1 2 reject", "4 5 reject"], ["4 5 reject: checked", "again"]])
    }
}
