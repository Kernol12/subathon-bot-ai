// SPDX-License-Identifier: GPL-3.0-or-later
// #2108: the page Exchange rates of the shipped window. Rows A2-A8 are in the examples table of its pull request.
// OrbitCase.qml holds what the files for the main window share.
import QtQuick
import QtTest
import Subathon.Desktop
import "../desktop_client_qml_main"

OrbitCase {
    name: "OrbitRates"
    readonly property var offers: everything.concat("api.rates.v1")
    readonly property string failed: "Settings unavailable."
    readonly property string denied: "Only the signed-in owner can see and change this."
    readonly property string about: "Frankfurter gives a date but no publication time. It publishes no quota and may limit requests. There is no backup source."
    readonly property string none: status(null, {revision: "0"})
    property string machine
    function initTestCase() { machine = orbit.fixLocale(true) }
    function cleanupTestCase() { compare(orbit.fixLocale(false), machine, "the locale is back") }

    // What the server says, with these changes: one fetch a second after 2027 began in UTC, read an hour later.
    // Nothing here has a 9, see A4.
    function utc(ms) { return "" + (1798761600000 + ms) }
    function day(rate_date = "2027-01-01", date_warning = "clear", fetched_utc_ms = utc(1000)) { return {rate_date, date_warning, fetched_utc_ms} }
    function facts(more = {}) {
        return Object.assign({source: "frankfurter_ecb", interval_ms: "43200000", fetch_threshold_ms: "86400000", publication_threshold_ms: "259200000", newest: null, press: null, next_slot_utc_ms: utc(36000000),
            permitted_utc_ms: utc(36120000), history: "succeeded", success_utc_ms: utc(1000), fetch_age_ms: "3600000", fetch_warning: "clear", result: null, last_failure: null, basis: [day()], requests: "7", uncertain: "2", waits: []}, more)
    }
    function status(state, more = {}) { return JSON.stringify(Object.assign({available: ["frankfurter_ecb"], revision: "1", state}, more)) }

    // What the page says about them, in the same way.
    function moment(clock, date = "1 January 2027") { return date + ", " + clock + " (UTC+5:45)" }
    function words(more = {}) {
        const w = Object.assign({last: ["Last successful fetch", moment("05:45:01")], age: "1:00:00 · Within limit", work: [], slot: moment("15:45"), earliest: moment("15:47"),
                                 days: [["1 January 2027 · Within limit", moment("05:45:01")]], usage: ["7", "2"]}, more)
        return ["Rate provider", "Frankfurter/ECB", ...w.last, "Age at last check", w.age, ...w.work, "Scheduled fetch", w.slot, "Earliest allowed", w.earliest,
                ...w.days.reduce((all, [date, fetched]) => all.concat("Rate date", date, "Fetched on", fetched), []), "Fetch interval", "12:00:00", "Warn when fetch age reaches", "24:00:00",
                "Warning period from midnight UTC after the rate date", "72:00:00", "This server’s usage", w.usage[0], "Of those, delivery uncertain", w.usage[1], about]
    }

    // From the source on, whatever can be pressed above it.
    function says(expected, tag) {
        const all = texts(shown("ratesPanel"))
        compare(all.slice(all.indexOf(expected[0])), expected, tag)
    }
    function saysAlone(text, tag) { compare(texts(shown("ratesPanel")), ["Check status", text], tag) }
    function reads(count) { compare(Array.from(orbit.rateReads()), Array(count).fill("{}")) }
    function answer(body, code = 200, late = false) {
        verify(orbit.ratesAnswer(code, body, late), "a read of the session waits, or a late one")
        settle()
    }
    function refresh(body, code) {
        press("ratesCheck")
        answer(body, code)
    }
    function open(capabilities = offers) {
        enter({capabilities, timer: "awaiting"})
        orbit.timeZone(false)
        shown("menuRates")
        reads(0)
        press("menuRates")
        reads(1)
    }
    function regain(served) {
        orbit.loseServer()
        settle()
        orbit.serve(served)
        orbit.nextAttempt()
        settle()
    }

    function test_A2_offer() {
        enter({capabilities: everything.concat("api.rates.v10")})
        verify(hidden("menuRates"))
        reads(0)
        orbit.close()
        open()
        verify(texts(shown("ratesPanel")).includes("Please wait…") && !item("ratesCheck").enabled)
        for (let read = 1; read < 3; ++read) {
            answer(none)
            const all = texts(shown("ratesPanel"))
            verify(["No rate source selected.", about].every(text => all.includes(text)) && !all.includes("Please wait…"))
            reads(read)
            if (read === 1)
                press("ratesCheck")
        }
    }

    // The server read its clock at 345600000, which is 72 hours after the day of the rates, and 1 ms later.
    function test_A3_ages() {
        const at = (clock, date) => moment(clock, date + " January 1970"), open_ = {next_slot_utc_ms: null, permitted_utc_ms: null}, unsaid = {slot: "Unknown", earliest: "Unknown"}
        open()
        answer(none)
        for (const [success, age, fetch, date, clock, said] of [["259200001", "86399999", "clear", "clear", "05:45:00.001", "23:59:59.999 · Within limit"], ["259200001", "86400000", "due", "due", "05:45:00.001", "24:00:00 · Too old"],
                                                                ["259200002", "86399999", "clear", "due", "05:45:00.002", "23:59:59.999 · Within limit"], ["259200000", "86400000", "due", "clear", "05:45", "24:00:00 · Too old"]]) {
            refresh(status(facts(Object.assign({success_utc_ms: success, fetch_age_ms: age, fetch_warning: fetch, basis: [day("1970-01-01", date, success)]}, open_))))
            says(words(Object.assign({last: ["Last successful fetch", at(clock, 4)], age: said, days: [["1 January 1970 · " + {clear: "Within limit", due: "Too old"}[date], at(clock, 4)]]}, unsaid)), fetch + "/" + date)
        }
        const before = orbit.timerAnswers(), shownNow = texts(item("ratesPanel"))
        tryVerify(() => orbit.timerAnswers() > before) // time has passed
        settle()
        compare(texts(item("ratesPanel")), shownNow)
        reads(5)
        refresh(status(facts(Object.assign({success_utc_ms: "1000"}, open_))))
        says(words(Object.assign({last: ["Last successful fetch", at("05:45:01", 1)]}, unsaid)))
    }

    function test_A4_states() {
        const record = {attempt: "8", utc_ms: utc(5000)}, record_said = ["Last failed attempt", moment("05:45:05")], never = "No fetch has succeeded yet.", empty = {success_utc_ms: null, fetch_age_ms: null, basis: []}
        const waits = {retry: "Waiting to try again.", provider_wait: "The source asked us to wait.", unreadable_wait: "The wait time is unreadable.", endless_wait: "The end of the wait is too far away to show.",
                       unresolved_date: "The server cannot determine the date yet."}
        const results = {provider_wait: waits.provider_wait, transient: "The fetch failed temporarily.", invalid_reply: "The reply was unusable.", stale_binding: "The settings changed."}
        const reasons = {busy: "Another request is running.", provider_wait: waits.provider_wait, retry: waits.retry, clock_unknown: "The time is unknown.", denied: "Permission is missing."}
        const unknown = {last: ["Last successful fetch", "Unknown"], age: "Unknown", days: []}
        const rows = [["unknown", Object.assign({history: "unknown", fetch_warning: "unknown"}, empty), unknown], ["no fetch", Object.assign({history: "unknown", fetch_warning: "no_fetch"}, empty), Object.assign({}, unknown, {age: never})],
                      ["never", Object.assign({history: "never_succeeded", fetch_warning: "no_fetch"}, empty), Object.assign({}, unknown, {last: [never]})], ["success", {}, {}],
                      ["attempt 9", {newest: "9", last_failure: record}, {work: ["Fetching now.", ...record_said]}], ["recovered", {success_utc_ms: utc(8000), last_failure: record}, {last: ["Last successful fetch", moment("05:45:08")], work: record_said}],
                      ["five waits", {waits: Object.keys(waits), permitted_utc_ms: null}, {work: Object.values(waits), earliest: "Unknown"}], ["no known end", {next_slot_utc_ms: null, permitted_utc_ms: null}, {slot: "Unknown", earliest: "Unknown"}]]
        for (const [id, text] of Object.entries(results))
            rows.push(["result " + id, {result: id, last_failure: record}, {work: [...record_said, text]}])
        for (const [id, text] of Object.entries(waits))
            rows.push(["wait " + id, {waits: [id]}, {work: [text]}])
        for (const [id, text] of Object.entries(reasons))
            rows.push(["press " + id, {press: id}, {work: ["Manual request waiting", text]}])
        open()
        answer(none)
        for (const [tag, more, said] of rows) {
            refresh(status(facts(more)))
            says(words(said), tag)
            compare(texts(item("ratesPanel")).filter(text => text.includes("9")), [], tag + ": no number of an attempt")
        }
    }

    function test_A5_limits() {
        const days = Array.from({length: 13}, (_, i) => "2027-02-" + (i + 16)), count = "18446744073709551615", key = '"requests":'
        const basis = [day("0001-01-01"), day("9999-12-31", "due", null), ...days.map(date => day(date)), day(null, "unknown")], with_ = more => status(facts(Object.assign({basis}, more)))
        const good = with_({success_utc_ms: "-1", next_slot_utc_ms: null, permitted_utc_ms: null, last_failure: {attempt: count, utc_ms: null}, requests: count, uncertain: count})
        const said = words({last: ["Last successful fetch", moment("05:44:59.999", "1 January 1970")], work: ["Last failed attempt", "Unknown"], slot: "Unknown", earliest: "Unknown", usage: Array(2).fill("18,446,744,073,709,551,615"),
                            days: [["1 January 1 · Within limit", moment("05:45:01")], ["31 December 9999 · Too old", "Unknown"], ...days.map(date => [date.slice(8) + " February 2027 · Within limit", moment("05:45:01")]), ["Unknown", moment("05:45:01")]]})
        open()
        answer(good.padEnd(65536))
        says(said)
        for (const [tag, body] of Object.entries({bytes: good.padEnd(65537), zero: status(facts(), {revision: "0"}), one: status(null), source: with_({source: "other"}), available: status(facts(), {available: []}),
                leap: with_({basis: [day("2027-02-29")]}), year: with_({basis: [day("0000-01-01")]}), rows: with_({basis: [...basis, day()]}), nested: with_({basis: [Object.assign(day(), {note: null})]}), warning: with_({basis: [day("2027-01-01", "no_fetch")]}),
                twice: good.replace(key, key + '"7",' + key), number: with_({requests: 7}), sign: with_({fetch_age_ms: "-1"}), padded: with_({success_utc_ms: "01000"}), interval: with_({interval_ms: "0"}), attempt: with_({newest: "0"}),
                more: with_({requests: "1"}), order: with_({waits: ["provider_wait", "retry"]}), again: with_({waits: ["retry", "retry"]}), word: with_({result: "other"}), missing: with_({press: undefined})})) {
            refresh(body)
            saysAlone(failed, tag)
            refresh(good)
            says(said, "after " + tag)
        }
        // 01:00 on 31 December in UTC, so west of it the day before.
        orbit.newYork()
        refresh(status(facts({permitted_utc_ms: "-82800000"})))
        const west = texts(item("ratesPanel"))
        compare(west[west.indexOf("Earliest allowed") + 1], "30 December 1969, 20:00 (UTC-5)")
    }

    function test_A6_left() {
        const now = () => [shown("pageTitle").text, win.activeFocusItem.objectName, !hidden("menuRates"), hidden("signIn")]
        open()
        for (const [count, code] of [[1, 200], [2, 401]]) {
            press("menuTimer")
            answer(status(facts()), code, true)
            compare(now(), ["Timer", "menuTimer", true, true])
            reads(count)
            press("menuRates")
        }
        answer(status(facts()))
        says(words())
        for (const [served, offered] of [[everything, false], [offers, true]]) {
            regain(served)
            compare(now(), ["Timer", "menuTimer", offered, true])
            reads(3)
        }
        press("menuRates")
        reads(4)
    }

    function test_A7_refused() {
        const failure = code => JSON.stringify({code, correlation_id: null})
        open()
        answer(status(facts()))
        press("ratesCheck")
        orbit.script("negotiate", 0)
        answer("", 0)
        saysAlone(failed)
        verify(!item("ratesCheck").enabled)
        orbit.serve(offers)
        orbit.nextAttempt()
        settle()
        reads(3) // once by itself, and not again if that one is lost too
        answer("", 0)
        reads(3)
        saysAlone(failed)
        for (const [code, body, said] of [[503, failure("unavailable"), failed], [400, failure("invalid_primitive"), "The server rejected the request or its values."], [404, failure("invalid_primitive"), "The server rejected the request or its values."],
                                          [413, failure("resource_limit"), "A server limit was reached."], [403, "", denied]]) {
            refresh(body, code)
            saysAlone(said, code)
            refresh(status(facts()))
            says(words(), "after " + code)
        }
        refresh("", 401)
        verify(hidden("ratesPanel", "menuRates") && shown("signIn"))
        orbit.account(1)
        item("username").text = item("password").text = "a".repeat(8)
        press("signIn")
        reads(14)
        press("menuRates")
        reads(15)
        saysAlone("Please wait…")
        answer(none) // only if it was read with the new sign-in
        says(["No rate source selected.", about])
    }

    function test_A8_whole() {
        const waits = ["retry", "provider_wait", "unreadable_wait", "endless_wait", "unresolved_date"], body = status(facts({press: "busy", waits, result: "transient", last_failure: {attempt: "8", utc_ms: utc(5000)}, basis: Array.from({length: 16}, (_, i) => day("2027-01-" + (i + 10), i ? "clear" : "due"))}))
        const english = ["Exchange rates", "Please wait…", "Check status", ...words({work: ["Manual request waiting", "Another request is running.", "Waiting to try again.", "The source asked us to wait.", "The wait time is unreadable.", "The end of the wait is too far away to show.",
            "The server cannot determine the date yet.", "Last failed attempt", moment("05:45:05"), "The fetch failed temporarily."], days: Array.from({length: 16}, (_, i) => [(i + 10) + " January 2027 · " + (i ? "Within limit" : "Too old"), moment("05:45:01")])})]
        const german = {"Exchange rates": "Wechselkurse", "Please wait…": "Bitte warten…", "Check status": "Stand prüfen", "Rate provider": "Kursanbieter", "Frankfurter/ECB": "Frankfurter/EZB", "Last successful fetch": "Letzter erfolgreicher Abruf", "Age at last check": "Alter bei der letzten Prüfung",
            "Manual request waiting": "Manuelle Anfrage wartet", "Another request is running.": "Eine andere Anfrage läuft.", "Waiting to try again.": "Warten auf den nächsten Versuch.", "The source asked us to wait.": "Die Quelle bittet uns zu warten.", "The wait time is unreadable.": "Die Wartezeit ist nicht lesbar.",
            "The end of the wait is too far away to show.": "Das Ende der Wartezeit liegt zu weit in der Zukunft.", "The server cannot determine the date yet.": "Der Server kann das Datum noch nicht bestimmen.", "Last failed attempt": "Letzter fehlgeschlagener Versuch", "The fetch failed temporarily.": "Der Abruf ist vorübergehend nicht möglich.",
            "Scheduled fetch": "Geplanter Abruf", "Earliest allowed": "Frühestens erlaubt", "Rate date": "Kursdatum", "Fetched on": "Abgerufen am", "Fetch interval": "Abrufabstand", "Warn when fetch age reaches": "Warnung ab einem Abrufalter von", "Warning period from midnight UTC after the rate date": "Warnfrist ab Mitternacht UTC nach dem Kurstag",
            "This server’s usage": "Anfragen dieses Servers", "Of those, delivery uncertain": "Davon mit ungewisser Zustellung", [about]: "Frankfurter nennt nur den Tag, keine Uhrzeit. Der Dienst veröffentlicht kein Kontingent und kann Anfragen begrenzen. Es gibt keine Ersatzquelle."}
        const languages = {en: english, de: english.map(text => german[text] ?? text.replace("Within limit", "Im Zeitrahmen").replace("Too old", "Zu alt"))}
        const entries = ["Timer", "Milestones", "Connections", "Review", "Credits", "Links", "TimeSettings", "Rules", "Rates", "Server"].map(name => "menu" + name), foot = entries.concat("menuTime", "menuTimeState", "signOut", "signOutMessage", "appearanceSystem", "languageChoice")
        open(offers.concat("api.credited-support.v1", "api.overlay-links.v1", "api.setup-time.v1", "api.setup-rules.v1", "api.contribution-review.v1"))
        answer(body)
        press("signOut")
        verify(orbit.signOutReply(503))
        for (const [language, [title, running, ...said]] of Object.entries(languages)) {
            for (const darkTheme of [false, true]) {
                choose(language, darkTheme)
                item("menuServer").forceActiveFocus(Qt.TabFocusReason)
                for (let i = 0; i < 9 && !item("ratesCheck").activeFocus; ++i)
                    keyClick(Qt.Key_Tab)
                verify(item("ratesCheck").activeFocus && marked(item("ratesCheck")), "reached by Tab, with its mark")
                keyClick(Qt.Key_Space)
                settle()
                compare([win.activeFocusItem.objectName, texts(item("ratesPanel"))], ["menuRates", [said[0], running]])
                answer(body)
                const entry = shown("menuRates"), stops = foot.map(shown), panel = shown("ratesPanel"), sizes = labels(panel).map(label => label.font.pixelSize)
                compare([entry.text, orbit.nameOf(entry), orbit.tabOf(entry), shown("pageTitle").text, texts(panel)], [title, title, "chosen", title, said])
                verify(stops.every((stop, i) => orbit.inView(stop) && (!i || at(stop).y >= at(stops[i - 1]).bottom)), "the menu, one below the other")
                for (const stop of entries.map(item)) {
                    const label = labels(stop)[0]
                    verify(stop.height === 21 && label.contentHeight <= stop.height && label.contentWidth <= label.width, "whole in its entry: " + label.text)
                }
                compare(labels(panel).filter(label => label.textFormat !== Text.PlainText || orbit.nameOf(label.parent.contentItem === label ? label.parent : label) !== label.text), [])
                for (const scale of [1, 1.5]) {
                    labels(panel).forEach((label, i) => label.font.pixelSize = Math.round(sizes[i] * scale))
                    readAll("Rates")
                    const spots = labels(panel).map(at), last = labels(panel).pop(), page = view()
                    verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
                    compare(page.contentWidth, page.width, "no scrolling sideways")
                    page.contentY = 0
                    settle()
                    frame("rates-" + scale * 100, panel, language, darkTheme)
                    for (const [key, there] of [[Qt.Key_PageDown, () => orbit.inView(last)], [Qt.Key_PageUp, () => page.contentY === 0]]) {
                        verify(!there())
                        for (let i = 0; i < 9 && !there(); ++i) {
                            keyClick(key)
                            settle()
                        }
                        verify(there(), "the whole page is reached by its keys")
                    }
                }
                labels(panel).forEach((label, i) => label.font.pixelSize = sizes[i])
            }
        }
        orbit.appearanceModel().appearance = AppearanceModel.System
        settle()
        compare(texts(item("ratesPanel")), languages.de.slice(2))
        reads(5)
    }
}
