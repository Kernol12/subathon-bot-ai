// SPDX-License-Identifier: GPL-3.0-or-later
// #2108: the page Exchange rates of the shipped window. Rows A2-A8 and B2-B9 are in the examples tables of its pull requests.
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
    // A part of the page without "Check status", and that button and the facts together, wherever it stands.
    function rest(name) { return labels(shown(name)).filter(label => label.parent !== item("ratesCheck")) }
    function whole() { return labels(shown("ratesCheck")).concat(rest("ratesPanel")) }
    function wording(labels) { return labels.map(label => label.text) }
    function saysAlone(text, tag) { compare(wording(whole()), ["Check status", text], tag) }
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
            const all = wording(whole())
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
        const before = orbit.timerAnswers(), shownNow = wording(whole())
        tryVerify(() => orbit.timerAnswers() > before) // time has passed
        settle()
        compare(wording(whole()), shownNow)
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
            compare(wording(whole()).filter(text => text.includes("9")), [], tag + ": no number of an attempt")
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
        verify(hidden("ratesPanel", "ratesCommands", "menuRates") && shown("signIn"))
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
                compare([win.activeFocusItem.objectName, wording(whole())], ["menuRates", [said[0], running]])
                answer(body)
                const entry = shown("menuRates"), stops = foot.map(shown), panel = shown("ratesPanel"), all = whole(), sizes = all.map(label => label.font.pixelSize)
                compare([entry.text, orbit.nameOf(entry), orbit.tabOf(entry), shown("pageTitle").text, wording(all)], [title, title, "chosen", title, said])
                verify(stops.every((stop, i) => orbit.inView(stop) && (!i || at(stop).y >= at(stops[i - 1]).bottom)), "the menu, one below the other")
                for (const stop of entries.map(item)) {
                    const label = labels(stop)[0]
                    verify(stop.height === 21 && label.contentHeight <= stop.height && label.contentWidth <= label.width, "whole in its entry: " + label.text)
                }
                compare(all.filter(label => label.textFormat !== Text.PlainText || orbit.nameOf(label.parent.contentItem === label ? label.parent : label) !== label.text), [])
                for (const scale of [1, 1.5]) {
                    all.forEach((label, i) => label.font.pixelSize = Math.round(sizes[i] * scale))
                    readAll("Rates")
                    const spots = all.map(at), last = all[all.length - 1], page = view()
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
                all.forEach((label, i) => label.font.pixelSize = sizes[i])
            }
        }
        orbit.appearanceModel().appearance = AppearanceModel.System
        settle()
        compare(wording(whole()), languages.de.slice(2))
        reads(5)
    }

    // Part B: the two commands, whose buttons, outcome and repeat stand above the facts.
    readonly property string pick: "Choose a rate source"
    readonly property string choice: "Use Frankfurter/ECB"
    readonly property string fetch: "Fetch rates"
    readonly property string saved: "Request saved. Check the status to see what happened."
    readonly property string conflict: "The request was not accepted. Check the current state."
    readonly property string lost: "No clear answer. Retrying may carry out the request now."
    readonly property string restart: "The request may have been saved. The server must restart before it can fetch again."
    readonly property string selected: status(facts())
    readonly property var unsure: [choice, fetch, lost, fetch, "Retry"]
    function above(...expected) { compare(wording(rest("ratesCommands")), expected) }
    function apart(a, b) { return a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x }
    function sends(...expected) { compare(Array.from(orbit.ratesAsked()), expected) }
    function refuse(status, code) { answer(JSON.stringify({code, correlation_id: null}), status) }
    function receipt(outcome, more = {}, late = false) {
        take(orbit.ratesReceipt(JSON.stringify(Object.assign({outcome, cause: null, attempt: null, eligible_utc_ms: null, replayed: false}, more)), late))
    }
    // Presses a button and answers the command, and then the read that follows if there is one.
    function act(name, reply, read) {
        press(name)
        reply()
        if (read)
            answer(read)
    }
    // Opens the page with this answer, which offers the button that the row begins with.
    function begin(name, body = selected) {
        open()
        answer(body)
        verify(shown(name).enabled)
    }

    function test_B2_outcomes() {
        const fetching = status(facts({newest: "9"}))
        begin("ratesChoose", none)
        above(pick, choice)
        act("ratesChoose", () => receipt("accepted"))
        saysAlone("Please wait…")
        above(pick, choice, saved)
        answer(status(facts({history: "never_succeeded", fetch_warning: "no_fetch", success_utc_ms: null, fetch_age_ms: null, basis: []})))
        says(words({last: ["No fetch has succeeded yet."], age: "Unknown", days: []})) // 12, 24 and 72 hours
        above(choice, fetch, saved)
        // From the top: Check status, the commands, their outcome and the facts. Tab goes the same way.
        const parts = [item("ratesCheck"), item("ratesChoose"), rest("ratesCommands").pop(), item("ratesPanel")].map(at)
        verify(parts.every((part, i) => !i || part.y >= parts[i - 1].bottom), "the order of the page")
        item("ratesCheck").forceActiveFocus(Qt.TabFocusReason)
        for (const name of ["ratesChoose", "ratesFetch"]) {
            keyClick(Qt.Key_Tab)
            compare(win.activeFocusItem.objectName, name)
        }
        act("ratesChoose", () => receipt("unchanged"))
        answer("", 503)
        for (const [code, ...buttons] of [[503], [200, choice, fetch]]) { // It stays until a good read stood beside it.
            refresh(code === 200 ? fetching : "", code)
            above(...buttons, "Nothing changed.")
        }
        act("ratesFetch", () => receipt("joined", {attempt: "9"}), fetching)
        above(choice, fetch, "Sharing a fetch already in progress.")
        says(words({work: ["Fetching now."]})) // and the scheduled fetch stays
        sends("choose 0", "choose 1", "refresh 1")
        reads(6)
    }

    function test_B3_waits() {
        const waiting = status(facts({waits: ["provider_wait"]})), held = "The request has to wait.", last = [held, "The time is unknown."]
        begin("ratesFetch", waiting)
        for (const [i, [outcome, cause, more, ...said]] of [["pending", "busy", {}, "Waiting for other work.", "Another request is running."],
                ["held", "provider_wait", {attempt: "9", eligible_utc_ms: "1000"}, held, "The source asked us to wait.", "Earliest allowed", moment("05:45:01", "1 January 1970")],
                ["held", "retry", {}, held, "Waiting to try again."], ["held", "denied", {}, held, "Permission is missing."], ["held", "clock_unknown", {}, ...last]].entries()) {
            act("ratesFetch", () => receipt(outcome, Object.assign({cause}, more)))
            reads(i + 2)
            answer(waiting)
            above(choice, fetch, ...said)
        }
        const before = orbit.timerAnswers()
        tryVerify(() => orbit.timerAnswers() > before) // time has passed
        settle()
        above(choice, fetch, ...last)
        sends(...Array(5).fill("refresh 1"))
        reads(6)
    }

    function test_B4_unclear() {
        const replies = [() => refuse(503, "outcome_unknown"), () => refuse(503, "unavailable"), () => answer(JSON.stringify({operation_id: "0".repeat(32), outcome: "accepted", cause: null, attempt: null, eligible_utc_ms: null, replayed: false})),
                         () => receipt("joined"), () => receipt("accepted", {attempt: undefined}), () => receipt("held"), () => receipt("accepted", {eligible_utc_ms: "1000"}), () => receipt("accepted", {replayed: "true"}), () => answer('{"code":"conflict"}', 409)]
        const sent = ["refresh 1"]
        begin("ratesFetch")
        press("ratesFetch")
        for (const [i, reply] of replies.entries()) {
            const said = i ? [lost] : [restart, lost]
            reply()
            above(choice, fetch, ...said)
            answer("", 503)
            saysAlone(failed, "a failed read after reply " + i)
            above(...said)
            refresh(status(facts(), {revision: "" + (i + 2)}))
            above(choice, fetch, ...said, fetch, "Retry")
            verify(!item("ratesChoose").enabled && !item("ratesFetch").enabled)
            sends(...sent)
            press("ratesRetry")
            sent.push("again")
            sends(...sent)
            above(choice, fetch, ...said)
        }
        receipt("accepted", {replayed: true})
        above(choice, fetch, saved)
        answer(status(facts({requests: "8"}), {revision: "20"}))
        above(choice, fetch, saved)
        says(words({usage: ["8", "2"]}))
        press("ratesFetch")
        sends(...sent, "refresh 20")
    }

    // F4 (#501): another format changes the spelling of the facts and of the kept outcome, and nothing else.
    function test_B4_format() {
        const body = status(facts({requests: "1234", uncertain: "1001", fetch_age_ms: "3600001", last_failure: {attempt: "8", utc_ms: "-82800000"}})), held = "The request has to wait."
        const west = (clock, date) => date + ", " + clock + " (UTC-5)", after = (caption, all = texts(shown("ratesPanel"))) => all[all.indexOf(caption) + 1]
        // The whole page in New York, and the outcome, whose zone is the one of its answer.
        const both = (first, last, before, decimal, group) => {
            says(words({last: ["Last successful fetch", west("19:00:01", last + " 2026")], age: "1:00:00" + decimal + "001 · Within limit", work: ["Last failed attempt", west("20:00", before + " 1969")],
                        slot: west("05:00", first), earliest: west("05:02", first), days: [[first + " · Within limit", west("19:00:01", last + " 2026")]], usage: ["1" + group + "234", "1" + group + "001"]}))
            above(choice, fetch, held, "The source asked us to wait.", "Earliest allowed", moment("15:47", first))
        }
        const german = () => both("1. Januar 2027", "31. Dezember", "30. Dezember", ",", "."), english = () => both("1 January 2027", "31 December", "30 December", ".", ",")
        const format = name => { orbit.languageModel().formatChoice = name; settle() }
        begin("ratesFetch")
        act("ratesFetch", () => refuse(503, "outcome_unknown"), body)
        keyClick(Qt.Key_PageDown)
        settle()
        const place = () => [view().contentY, win.activeFocusItem.objectName], before = place()
        verify(before[0] > 0)
        compare(after("This server’s usage"), "1,234")
        format("de_DE")
        compare(after("This server’s usage"), "1.234")
        compare([after("Of those, delivery uncertain"), after("Age at last check")], ["1.001", "1:00:00,001 · Within limit"])
        compare(place(), before)
        above(choice, fetch, restart, lost, fetch, "Retry")
        reads(2)
        sends("refresh 1")
        act("ratesRetry", () => receipt("held", {cause: "provider_wait", attempt: "9", eligible_utc_ms: utc(36120000)}))
        orbit.newYork()
        for (const [name, date] of [["en_US", "1 January 2027"], ["de_DE", "1. Januar 2027"]]) {
            format(name)
            saysAlone("Please wait…")
            compare(after("Earliest allowed", wording(rest("ratesCommands"))), moment("15:47", date))
        }
        answer(body)
        german()
        for (const [name, shows] of [["en_US", english], ["de_DE", german], ["", english]]) {
            format(name)
            shows()
        }
        reads(3)
        sends("refresh 1", "again")
    }

    function test_B5_lost_choice() {
        begin("ratesChoose", none)
        orbit.script("negotiate", 0)
        const spot = at(item("ratesChoose"))
        act("ratesChoose", () => answer("", 0))
        saysAlone(failed)
        above(lost)
        reads(1)
        orbit.serve(offers)
        orbit.nextAttempt()
        settle()
        above(lost)
        answer(selected)
        above(choice, fetch, lost, choice, "Retry")
        verify(apart(at(item("ratesRetry")), spot), "a second tap at Choose does not reach Retry")
        reads(2)
        sends("choose 0")
        act("ratesRetry", () => refuse(409, "conflict"))
        above(conflict)
        reads(3)
        answer(status(facts(), {revision: "2"}))
        above(choice, fetch, conflict)
        press("ratesChoose")
        sends("choose 0", "again", "choose 2")
    }

    function test_B6_refused() {
        const reloaded = status(facts(), {revision: "2"}), rejected = "The server rejected the request or its values."
        begin("ratesFetch")
        act("ratesFetch", () => refuse(409, "conflict"))
        above(conflict)
        answer(reloaded)
        sends("refresh 1")
        for (const [code, word, said] of [[400, "invalid_primitive", rejected], [413, "resource_limit", "A server limit was reached."]]) {
            act("ratesFetch", () => refuse(code, word), reloaded)
            above(choice, fetch, said)
        }
        act("ratesFetch", () => answer("", 403))
        saysAlone(denied)
        above()
        reads(4)
        refresh(reloaded)
        above(choice, fetch)
        act("ratesFetch", () => answer("", 503), reloaded)
        above(...unsure)
        act("ratesRetry", () => answer("", 403))
        saysAlone(denied)
        above()
        refresh(reloaded)
        above(...unsure)
        act("ratesRetry", () => refuse(400, "invalid_primitive"), reloaded)
        above(choice, fetch, rejected, ...unsure.slice(2))
        act("ratesRetry", () => answer("", 401))
        sends("refresh 1", ...Array(4).fill("refresh 2"), ...Array(3).fill("again"))
        verify(hidden("ratesPanel", "ratesCommands", "menuRates") && shown("signIn"))
    }

    function test_B7_sessions() {
        const now = () => [shown("pageTitle").text, win.activeFocusItem.objectName, hidden("ratesCommands"), hidden("signIn")], away = ["Timer", "menuTimer", true, true]
        const again = () => {
            press("menuRates")
            above(lost)
            answer(selected)
            above(...unsure)
        }
        begin("ratesFetch")
        press("ratesFetch")
        press("menuTimer")
        receipt("accepted", {}, true)
        compare(now(), away)
        again()
        press("ratesRetry")
        for (const served of [everything, offers]) {
            regain(served)
            compare([now(), hidden("menuRates")], [away, served === everything])
        }
        answer("", 401, true)
        compare(now(), away)
        reads(2)
        again()
        sends("refresh 1", "again")
        // Nothing of it is left in a new session: renewed, the same account, another one, and the program opened again.
        for (const name of ["", "u", "b", null]) {
            orbit.close()
            begin("ratesFetch")
            press("ratesFetch")
            if (name === null) {
                orbit.close()
                open()
            } else if (name) {
                press("signOut")
                take(orbit.signOutReply(200))
                orbit.account(1)
                item("username").text = name.repeat(8)
                item("password").text = "p".repeat(8)
                press("signIn")
                press("menuRates")
            } else {
                orbit.account(1)
                take(orbit.renew())
                press("ratesCheck")
            }
            if (name !== null)
                receipt("accepted", {}, true)
            above()
            answer(selected)
            above(choice, fetch)
            press("ratesFetch")
            sends(...Array(name === null ? 1 : 2).fill("refresh 1"))
        }
    }

    function test_B8_keyboard() {
        const words = {en: [pick, choice, fetch, saved, restart, lost, "Retry", "Nothing changed.", "Sharing a fetch already in progress.", "Waiting for other work.", "The request has to wait.", "Another request is running."],
                       de: ["Kursquelle wählen", "Frankfurter/EZB wählen", "Kurse abrufen", "Anfrage gespeichert. Prüfen Sie den Stand, um das Ergebnis zu sehen.", "Die Anfrage wurde möglicherweise gespeichert. Der Server kann erst nach einem Neustart wieder Kurse abrufen.",
                            "Keine eindeutige Antwort. Ein erneuter Versuch kann die Anfrage jetzt ausführen.", "Erneut versuchen", "Nichts geändert.", "Ein laufender Abruf wird mitgenutzt.", "Warten auf andere Vorgänge.", "Die Anfrage muss warten.", "Eine andere Anfrage läuft."]}
        const sent = []
        // Presses it twice by the keyboard, which sends one command. The focus goes to the entry of the page.
        const activate = (name, command) => {
            for (let i = 0; i < 12 && !item(name).activeFocus; ++i)
                keyClick(Qt.Key_Tab)
            verify(item(name).activeFocus && marked(item(name)), "reached by Tab, with its mark: " + name)
            for (let i = 0; i < 2; ++i) {
                keyClick(Qt.Key_Space)
                settle()
                compare(win.activeFocusItem.objectName, "menuRates")
            }
            sent.push(command)
            sends(...sent)
        }
        begin("ratesChoose", none)
        for (const [language, [pick, choice, fetch, saved, restart, lost, retry, unchanged, joined, pending, held, busy]] of Object.entries(words)) {
            for (const darkTheme of [false, true]) {
                choose(language, darkTheme)
                refresh(none)
                above(pick, choice)
                const spot = at(item("ratesChoose"))
                activate("ratesChoose", "choose 0")
                receipt("accepted")
                answer(selected)
                above(choice, fetch, saved)
                for (const [outcome, more, ...said] of darkTheme ? [] : [["unchanged", {}, unchanged], ["joined", {attempt: "8"}, joined], ["pending", {cause: "busy"}, pending, busy], ["held", {cause: "busy"}, held, busy]]) {
                    act("ratesFetch", () => receipt(outcome, more), selected)
                    sent.push("refresh 1")
                    above(choice, fetch, ...said)
                }
                activate("ratesFetch", "refresh 1")
                refuse(503, "outcome_unknown")
                answer(selected)
                above(choice, fetch, restart, lost, fetch, retry)
                verify(["ratesFetch", "ratesRetry"].every(name => apart(at(item(name)), spot)), "a second tap at Choose reaches neither")
                const all = labels(item("ratesCommands")), sizes = all.map(label => label.font.pixelSize)
                compare(all.filter(label => label.textFormat !== Text.PlainText || orbit.nameOf(label.parent.contentItem === label ? label.parent : label) !== label.text), [])
                for (const scale of [1, 1.5]) {
                    all.forEach((label, i) => label.font.pixelSize = Math.round(sizes[i] * scale))
                    settle()
                    const spots = all.map(at), drawn = orbit.survey(win.contentItem).drawn
                    verify(spots.every((a, i) => spots.slice(i + 1).every(b => apart(a, b))), "no text over another")
                    compare([all.filter(label => !drawn.includes(label.text)), view().contentWidth], [[], view().width], "all of it is drawn, and no scrolling sideways")
                    frame("rates-commands-" + scale * 100, null, language, darkTheme)
                }
                all.forEach((label, i) => label.font.pixelSize = sizes[i])
                activate("ratesRetry", "again")
                receipt("accepted", {replayed: true})
                answer(selected)
                above(choice, fetch, saved)
            }
        }
        orbit.appearanceModel().appearance = AppearanceModel.System
        settle()
        above(...words.de.slice(1, 4))
        sends(...sent)
        reads(25)
    }

    // Check status is clicked twice at one point, and a good read comes in between (2108.6).
    function test_B9_second_click() {
        open()
        answer("", 503)
        for (const language of ["en", "de"]) {
            choose(language, false)
            for (const body of [selected, none]) {
                const spot = at(shown("ratesCheck"))
                for (const y of [spot.y + 2, spot.bottom - 2]) {
                    for (const next of [body, ""]) { // the second one is a read at most, and fails
                        mouseClick(win.contentItem, spot.x + 20, y)
                        settle()
                        sends()
                        answer(next, next ? 200 : 503)
                    }
                }
            }
        }
        reads(17)
    }
}
