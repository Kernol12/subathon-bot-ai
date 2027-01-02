// SPDX-License-Identifier: GPL-3.0-or-later
// The page Rules (#1784 and later): rows V, BV, CV, SV, WV, AV, OV, GV, TV and FV are the tables of their pull requests.
// They stood in desktop_client_qml_pages/tst_pages.qml until #1983; both files share PageCase.qml.
import QtQuick
import QtTest
import Subathon.Desktop
import "../desktop_client_qml_pages"

PageCase {
    name: "Rules"

    // #1784: the page Rules, which only shows. Rows V0-V6 are the brief's table.
    readonly property var rulesStops: timeStops.slice(0, 5).concat("menuRules", timeStops.slice(5, -2))
    // The page with rule `number` selected: the rules beside it, five at most, then all about it.
    function rulesOf(words, names, number, about, off = []) {
        const first = number - 1 - (number - 1) % 5, titles = names.map((name, i) => (i + 1) + ". " + name)
        return [].concat(...titles.slice(first, first + 5).map((title, i) => [title, off.includes(first + i + 1) ? words.off : words.on]))
            .concat(first ? words.previous : [], first + 5 < names.length ? words.next : [], titles[number - 1], about)
    }
    function plainOf(words, description, when = words.when) {
        return [description, words.on, words.priority, "0", words.group, words.none, words.excludes, words.none, ...when, words.actions, words.minute]
    }
    function exampleOf(words) { return rulesOf(words, ["Subscription or cheer"], 1, plainOf(words, "One minute per qualifying event")) }
    function pairOf(words, number) {
        const group = [words.priority, "20", words.group, "1", words.order, words.excludes]
        return rulesOf(words, ["Alpha", "Beta"], number, number === 1 ? ["<b>A</b>\ne\u0301", words.on, ...group, "2. Beta", ...words.when, words.actions, words.both]
                                                                      : [words.off, ...group, words.none, ...words.when, words.actions, words.none], [2])
    }
    function holdRules() {
        orbit.rules("hold")
        tryVerify(orbit.rulesPending, 3000)
    }
    function answerRules(name) {
        orbit.rules(name)
        settle()
    }

    function test_RulesV0_absent() {
        enter()
        shown("timerPanel")
        compare([hidden("menuRules", "rulesPanel"), orbit.rulesReads()], [true, 0])
    }

    function test_RulesV1_open() {
        enter({capabilities: withRules, timer: "ready", setup: 0})
        shown("timerPanel")
        const entry = shown("menuRules"), en = timeWords.en
        verify(upper(item("menuTimeSettings")) < upper(entry) && upper(entry) < upper(item("menuServer")), "its place")
        compare(orbit.rulesReads(), 0, "no read before the entry")
        mouseClick(entry)
        mouseClick(entry)
        settle()
        compare([orbit.rulesReads(), rulesTexts("loading")], [1, [en.loading]])
        go("Server")
        compare([hidden("rulesPanel"), orbit.rulesPending()], [true, false])
        press("menuRules")
        compare([orbit.rulesReads(), orbit.rulesLate("Pair")], [2, 1])
        settle()
        compare(rulesTexts(), [en.loading])
        answerRules("G")
        verify(rulesTexts().includes("What this rule changes"), "the heading of the changes")
        const both = (picture, expected) => {
            for (const language of ["de", "en"]) {
                choose(language)
                const title = ruleWords[language].title
                compare([orbit.tabOf(entry), orbit.nameOf(entry), shown("pageTitle").text], ["chosen", title, title])
                compare(rulesTexts(picture + "-" + language), expected(ruleWords[language]))
            }
        }
        both("example", exampleOf)
        verify(hidden("trialBits", "password"))
        go("Server")
        orbit.rules("E0")
        press("menuRules")
        both("empty", words => [words.empty])
    }

    function test_RulesV2_use() {
        const {en, de} = ruleWords, many = ["A", "B", "C", "D", "E", "F"], about = "One minute per qualifying event"
        enterRules("Pair", {timer: "paused"})
        compare(rulesTexts("pair"), pairOf(en, 1))
        mouseClick(shown("rule2"))
        choose("de")
        compare(rulesTexts("pair-second"), pairOf(de, 2))
        view().contentY = Math.max(0, view().contentHeight - view().height)
        const at = view().contentY, chosen = item("rule2")
        holdRules()
        answerRules("Pair")
        compare([rulesTexts(), view().contentY, win.activeFocusItem === chosen], [pairOf(de, 2), at, true], "an equal read moves nothing")
        keyClick(Qt.Key_Backtab)
        verify(item("rule1").activeFocus && !item("rule1").checked, "Tab alone chooses nothing")
        keyClick(Qt.Key_Space)
        compare(rulesTexts("pair-first"), pairOf(de, 1))
        choose("en")
        compare(rulesTexts(), pairOf(en, 1))
        orbit.rules("Many")
        tryVerify(() => rulesTexts().includes("5. E"), 3000)
        compare(rulesTexts(), rulesOf(en, many, 1, plainOf(en, about)))
        press("rulesNext")
        compare([rulesTexts("last-page"), item("rule6").activeFocus], [rulesOf(en, many, 6, plainOf(en, about)), true])
        press("rulesPrevious")
        compare([rulesTexts(), item("rule1").activeFocus], [rulesOf(en, many, 1, plainOf(en, about)), true])
    }

    function test_RulesV3_refused_data() { return [{tag: "403"}, {tag: "503"}, {tag: "future"}, {tag: "unusable"}] }
    function test_RulesV3_refused(row) {
        enterRules("G", {timer: "running"})
        press("rule1")
        compare(rulesTexts(), exampleOf(ruleWords.en))
        holdRules()
        answerRules(row.tag)
        compare(rulesTexts("refused-" + row.tag), [ruleWords.en[row.tag] ?? timeWords.en[row.tag]])
        verify(hidden("rule1") && item("menuRules").activeFocus)
    }

    function test_RulesV4_loss() {
        const again = capabilities => {
            orbit.rules("hold")
            orbit.loseServer()
            settle()
            compare(rulesTexts("lost-" + capabilities.length), [timeWords.en[503]])
            verify(texts(view().contentItem).includes("Disconnected") && shown("retry") && item("menuRules").activeFocus)
            orbit.serve(capabilities)
            orbit.nextAttempt()
            settle()
        }
        enterRules("G")
        press("rule1")
        again(withRules)
        compare(rulesTexts(), [timeWords.en.loading])
        answerRules("Pair")
        compare(rulesTexts(), pairOf(ruleWords.en, 1))
        press("rule2")
        again(withTime)
        verify(hidden("menuRules", "rulesPanel"))
        compare([shown("pageTitle").text, win.activeFocusItem?.objectName], ["Timer", "menuTimer"])
    }

    function test_RulesV5_signOut() {
        enterRules("G")
        holdRules()
        signOut(503)
        compare(shown("signOutMessage").text, signOutWords.en[2])
        compare(rulesTexts("sign-out"), exampleOf(ruleWords.en))
        signOut(200)
        compare([hidden("rulesPanel"), texts().filter(text => /\d/.test(text))], [true, [origin]])
        signIn()
        press("menuRules")
        compare(orbit.rulesLate("G"), 1, "cancelled by the sign-out")
        settle()
        compare(rulesTexts(), [timeWords.en.loading])
        answerRules("Pair")
        press("rule2")
        compare(rulesTexts(), pairOf(ruleWords.en, 2))
        orbit.expireSession()
        settle()
        compare([hidden("rulesPanel"), win.activeFocusItem?.objectName], [true, "username"])
    }

    // V6. Seven entries and the longest texts, in the smallest window and in a large one.
    function test_RulesV6_look_data() {
        return [[940, 600, "en-light"], [940, 600, "de-dark"], [1300, 800, "en-dark"], [1300, 800, "de-light"]]
            .map(([width, height, look]) => ({tag: width + "-" + look, width, height, look}))
    }
    function test_RulesV6_look(row) {
        const language = row.look.slice(0, 2), dark = row.look.endsWith("dark"), words = ruleWords[language]
        const names = ["50 gifts", "B", "C", "D", "E", "F"], ink = dark ? "#52bfe0" : "#0b6685"
        enterRules("Long", {timer: "awaiting", setup: 1, language, darkTheme: dark})
        win.width = row.width
        win.height = row.height
        signOut(503)
        const flick = view(), panel = item("rulesPanel")
        const foot = rulesStops.slice(0, 7).concat("menuTime", "menuTimeState", "signOut", "signOutMessage", "appearanceSystem", "languageChoice").map(shown)
        verify(foot.every((part, i) => orbit.inView(part) && (!i || upper(part) >= upper(foot[i - 1]) + foot[i - 1].height)), "one below the other")
        compare([foot[7], foot[8], foot[10]].map(part => orbit.look(part)), ["", "", ""])
        // Everything said is legible and drawn whole somewhere on the way down.
        const check = (part, expected, buttons) => {
            let drawn = []
            for (let y = 0; !y || y < flick.contentHeight - 40; y += flick.height - 40) {
                flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
                settle()
                const seen = orbit.survey(win.contentItem)
                compare([seen.problems, rulesTexts([row.tag, part, y].join("-"))], ["", expected])
                drawn = drawn.concat(seen.drawn)
            }
            compare(expected.filter(text => !drawn.includes(text)), [], part + ": every text was drawn")
            verify(flick.contentWidth <= flick.width + 0.5, "nothing sideways")
            fuzzyCompare(panel.mapToItem(flick, 0, 0).x + panel.width / 2, flick.width / 2, 1, "centred")
            compare(stops(), rulesStops.concat(buttons, trialStops))
        }
        check("first", rulesOf(words, names, 1, plainOf(words, "One minute per qualifying event")), ["rule1", "rule2", "rule3", "rule4", "rule5", "rulesNext"])
        const [one, two] = ["rule1", "rule2"].map(shown), plain = orbit.framePixels(one, ink)
        compare([one, two].map(part => orbit.nameOf(part)), ["1. 50 gifts, " + words.on, "2. B, " + words.on])
        compare([one, two].map(part => orbit.roleOf(part)).concat([one, two].map(part => orbit.checkedOf(part))), [Accessible.RadioButton, Accessible.RadioButton, true, false])
        tabTo("rule1")
        settle()
        verify(orbit.framePixels(one, ink) > plain, "focus mark")
        keyClick(Qt.Key_Backtab)
        compare(win.activeFocusItem.objectName, "languageChoice")
        press("rulesNext")
        check("last", rulesOf(words, names, 6, plainOf(words, "Viele Geschenke ".repeat(40))), ["rule6", "rulesPrevious"])
    }

    // #1785: when the selected rule applies. Rows BV1 and BV3-BV6 are the brief's table; BV2 is V1-V6 above.
    readonly property string minuteAbout: "One minute per qualifying event"
    // The whole page with the one rule Alpha, which applies as said in `when`.
    function alphaOf(words, when) { return rulesOf(words, ["Alpha"], 1, plainOf(words, minuteAbout, when)) }

    function test_RulesBV1_refused_data() {
        return [{tag: "kind", en: ruleWords.en.future, de: ruleWords.de.future}, {tag: "cycle", en: timeWords.en.unusable, de: timeWords.de.unusable}]
    }
    function test_RulesBV1_refused(row) {
        enterRules("G")
        press("rule1")
        holdRules()
        orbit.rules(row.tag)
        orbit.rules("hold")
        settle()
        for (const language of ["de", "en"]) {
            choose(language)
            compare(rulesTexts("refused-" + row.tag + "-" + language), [row[language]])
        }
        verify(hidden("rule1") && item("menuRules").activeFocus)
        tryVerify(orbit.rulesPending, 3000)
        answerRules("G")
        compare(rulesTexts("recovered-" + row.tag), exampleOf(ruleWords.en))
    }

    function test_RulesBV3_or() {
        enterRules("Or")
        compare(rulesTexts("or-en"), alphaOf(ruleWords.en, ["When", "Required for every event", "Paused equal to No", "And at least one of these events",
                                                            "Cheer", "If", "Bits at least 100", "Or", "Cheer", "If", "Bits less than 5", "Or", "Schedule"]))
        choose("de")
        compare(rulesTexts("or-de"), alphaOf(ruleWords.de, ["Wann", "Für jedes Ereignis erforderlich", "Pausiert gleich Nein", "Und mindestens eines dieser Ereignisse",
                                                            "Cheer", "Falls", "Bits mindestens 100", "Oder", "Cheer", "Falls", "Bits kleiner als 5", "Oder", "Zeitplan"]))
    }

    function test_RulesBV4_nested() {
        const when = {
            en: ["When", "Required for every event", "1 All", "1.1 At least one", "1.1.1 Not", "1.1.1.1 Not equal to (Provider “p”, Source account “a”, Person ID “u”)",
                 "1.1.2 Provider equal to Empty text", "1.2 Paused equal to No", "And at least one of these events", "Gift bundle", "If", "Gifts at most 18446744073709551615",
                 "Or", "Payment received", "If", "Original amount less than -0.40 EUR"],
            de: ["Wann", "Für jedes Ereignis erforderlich", "1 Alle", "1.1 Mindestens eine", "1.1.1 Nicht", "1.1.1.1 Ungleich (Anbieter „p“, Quellkonto „a“, Personenkennung „u“)",
                 "1.1.2 Anbieter gleich Leerer Text", "1.2 Pausiert gleich Nein", "Und mindestens eines dieser Ereignisse", "Geschenkpaket", "Falls", "Geschenke höchstens 18446744073709551615",
                 "Oder", "Zahlung eingegangen", "Falls", "Ursprungsbetrag kleiner als -0.40 EUR"]}
        enterRules("Nested")
        for (const language of ["en", "de"]) {
            choose(language)
            compare(rulesTexts("nested-" + language), alphaOf(ruleWords[language], when[language]))
            const lines = labels(item("rulesPanel")).slice(-when.en.length - 2, -2)
            compare(lines.map(line => orbit.nameOf(line)), when[language])
            verify(lines.every(line => orbit.roleOf(line) === Accessible.StaticText), "read as text")
        }
    }

    // Fifteen levels and every kind of event, in the smallest window.
    function test_RulesBV5_deep() {
        const own = " <b>&</b>\ne\u0301 " + "x".repeat(96), path = depth => Array(depth).fill("1").join(".")
        const chain = not => Array.from({length: 15}, (_, i) => path(i + 1) + " " + not)
        const joined = (or, names) => [].concat(...names.map((name, i) => i ? [or, name] : [name]))
        const when = {
            de: ["Wann", "Für jedes Ereignis erforderlich", ...chain("Nicht"), path(16) + " Anzeigename gleich „" + own + "“", "Und mindestens eines dieser Ereignisse",
                 ...joined("Oder", ["Abonnement", "Geschenkpaket", "Cheer", "Zahlung eingegangen", "Zahlung bestätigt", "Erstattung", "Gesamtsumme geändert", "Chatbefehl",
                                    "Manuelle Korrektur", "Zeitplan", "Timer abgelaufen", "Meilenstein erreicht", "Modifikator aktiviert", "Modifikator abgelaufen", "Benanntes Ereignis"])],
            en: ["When", "Required for every event", ...chain("Not"), path(16) + " Display name equal to “" + own + "”", "And at least one of these events",
                 ...joined("Or", ["Subscription", "Gift bundle", "Cheer", "Payment received", "Payment confirmed", "Refund", "Support total changed", "Chat command",
                                  "Manual adjustment", "Schedule", "Timer expired", "Milestone reached", "Modifier started", "Modifier expired", "Named event"])]}
        enterRules("Deep", {language: "de", darkTheme: true})
        const flick = view()
        for (const language of ["de", "en"]) {
            const expected = alphaOf(ruleWords[language], when[language])
            choose(language, language === "de")
            compare(rulesTexts(), expected)
            flick.contentY = 0 // from where the last walk ended
            press("rule1")
            compare(flick.contentY, 0)
            keyClick(Qt.Key_PageDown)
            verify(flick.contentY > 0, "Page Down")
            keyClick(Qt.Key_PageUp)
            compare(flick.contentY, 0)
            let drawn = []
            for (let y = 0; !y || y < flick.contentHeight - 40; y += flick.height - 40) {
                flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
                settle()
                const seen = orbit.survey(win.contentItem)
                compare([seen.problems, rulesTexts(["deep", language, y].join("-"))], ["", expected])
                drawn = drawn.concat(seen.drawn)
            }
            compare(expected.filter(text => !drawn.includes(text)), [], "every text was drawn")
            verify(flick.contentWidth <= flick.width + 0.5, "nothing sideways")
            compare(stops(), rulesStops.concat("rule1", trialStops))
        }
    }

    // The reading place stays in another language, with an equal read and in a new list.
    function test_RulesBV6_place() {
        const numbers = {
            en: ["When", "Required for every event", "1 All", "1.1 Source time (UTC ms) equal to -9223372036854775808", "1.2 Arrival time (UTC ms) equal to 9223372036854775807",
                 "1.3 Source time equal to 1970-01-02 00:00:00.123 UTC", "1.4 Main time left greater than +0:01:00.001", "1.5 Grace left less than 0:00:00", "1.6 Score at least +1.2",
                 "And at least one of these events", "Manual adjustment", "If", "Adjustment equal to -0:01:00"],
            de: ["Wann", "Für jedes Ereignis erforderlich", "1 Alle", "1.1 Quellzeit (UTC ms) gleich -9223372036854775808", "1.2 Eingangszeit (UTC ms) gleich 9223372036854775807",
                 "1.3 Quellzeit gleich 1970-01-02 00:00:00.123 UTC", "1.4 Restzeit größer als +0:01:00,001", "1.5 Restliche Nachfrist kleiner als 0:00:00", "1.6 Punktestand mindestens +1,2",
                 "Und mindestens eines dieser Ereignisse", "Manuelle Korrektur", "Falls", "Korrektur gleich -0:01:00"]}
        const said = (language, names, when) => rulesOf(ruleWords[language], names, names.length, plainOf(ruleWords[language], "Viele Geschenke ".repeat(80), when))
        const moved = numbers.de.map(line => line.replace("+1,2", "+2,3"))
        enterRules("Tall")
        press("rule2")
        const flick = view(), chosen = item("rule2"), found = []
        flick.contentY = 120
        settle()
        verify(flick.contentHeight - flick.height > 120, "room below")
        const note = picture => {
            compare([flick.contentY, win.activeFocusItem === chosen], [120, true])
            found.push(rulesTexts("place-" + picture))
        }
        note("en")
        choose("de", true)
        note("de")
        holdRules()
        answerRules("Tall")
        note("equal")
        holdRules()
        answerRules("Moved")
        verify(item("rule3").checked && flick.contentHeight - flick.height > 120)
        note("moved")
        const two = ["Alpha", "Beta"]
        compare(found, [said("en", two, numbers.en), said("de", two, numbers.de), said("de", two, numbers.de), said("de", ["Alpha", "Gamma", "Beta"], moved)])
    }

    // #418: the rules tried with a number of Bits, below the list. Rows CV0-CV5 are the brief's table.
    readonly property var trialStops: ["rulesBits", "rulesRun"]
    readonly property var trialWords: ({
        en: {intro: ["Trial only · Twitch cheer",
                     "Try a synthetic cheer with the current rules, initial time and maximum. The trial starts at zero points and changes nothing live. Nothing goes to Twitch or chat.",
                     "The trial excludes other events, live state including the hard end, permissions, milestones and providers.", "Bits"],
             run: "Run trial", bad: "Enter 1 to 1000000 Bits using digits only, without leading zeros.", running: "Running trial…", changed: "Settings changed. Try again.",
             facts: ["Bits", "Matched rules", "Time change after the cap", "Time after the trial", "Score change (points)", "Time limited by the cap"],
             result: "Trial result · No live changes", no: "No", selected: "Selected", unmatched: "Condition not met",
             minute: "Time: Requested +0:01:00, Applied +0:01:00, Time limited by the cap: No",
             K: ["100", "1", "+0:00:10", "1:00:10", "+1.2", "Yes", "1. Alpha", "Selected", "Time: Requested +0:01:00, Applied +0:00:10, Time limited by the cap: Yes",
                 "Points: Requested +1.2, Applied +1.2", "2. Beta", "Excluded by: 1. Alpha", "3. Gamma", "Group won by: 1. Alpha", "4. Delta", "Off", "Equal priority", "1. Alpha\n2. Beta\n3. Gamma"],
             missing_fact: ["Trial only · A rule needs information this cheer does not provide.", "1. Alpha", "Missing information"],
             unsupported_rule: ["Trial only · A rule could not be simulated.", "1. Alpha", "Selected"],
             limit_reached: ["Trial only · A simulation limit was reached.", "No selection available"],
             403: "Trials are restricted to the signed-in owner.", 503: "Trials are temporarily unavailable.", unusable: "The server sent an invalid trial result."},
        de: {intro: ["Nur ein Test · Twitch-Cheer",
                     "Testen Sie einen künstlichen Cheer mit den aktuellen Regeln, der Anfangszeit und der Höchstzeit. Der Test startet bei null Punkten und ändert keine Live-Daten. Nichts geht an Twitch oder den Chat.",
                     "Der Test berücksichtigt keine anderen Ereignisse, keinen Livezustand einschließlich des festen Endes, keine Berechtigungen, Meilensteine oder Anbieter.", "Bits"],
             run: "Test starten", changed: "Einstellungen geändert. Bitte erneut testen.",
             facts: ["Bits", "Zutreffende Regeln", "Zeitänderung nach Begrenzung", "Zeit nach dem Test", "Änderung des Punktestands (Punkte)", "Zeit durch Höchstzeit begrenzt"],
             result: "Testergebnis · Keine Änderungen am Livebetrieb", no: "Nein",
             K: ["100", "1", "+0:00:10", "1:00:10", "+1,2", "Ja", "1. Alpha", "Ausgewählt", "Zeit: Angefordert +0:01:00, Angewendet +0:00:10, Zeit durch Höchstzeit begrenzt: Ja",
                 "Punkte: Angefordert +1,2, Angewendet +1,2", "2. Beta", "Ausgeschlossen durch: 1. Alpha", "3. Gamma", "Gewinner der Gruppe: 1. Alpha", "4. Delta", "Aus", "Gleiche Priorität", "1. Alpha\n2. Beta\n3. Gamma"],
             missing_fact: ["Nur ein Test · Eine Regel benötigt Informationen, die dieser Cheer nicht liefert.", "1. Alpha", "Angaben fehlen"],
             unsupported_rule: ["Nur ein Test · Eine Regel konnte nicht simuliert werden.", "1. Alpha", "Ausgewählt"],
             limit_reached: ["Nur ein Test · Ein Simulationslimit wurde erreicht.", "Keine Auswahl verfügbar"],
             403: "Nur der angemeldete Inhaber darf Tests durchführen.", 503: "Tests sind vorübergehend nicht verfügbar.", unusable: "Der Server hat ein ungültiges Testergebnis gesendet."}})
    function trialTexts(picture) {
        verify(!picture || orbit.capture("trial-" + picture), "picture")
        return texts(shown("rulesTrial"))
    }
    // The form, and below it what is said of the trial.
    function trialOf(words, ...said) { return [...words.intro, words.run].concat(...said) }
    // The figures under their names, then the lines about the rules.
    function outcomeOf(words, said) { return trialOf(words, words.result, ...words.facts.map((name, i) => [name, said[i]]), said.slice(6)) }
    function tryRules(answer, bits = "100") {
        type("rulesBits", bits)
        press("rulesRun")
        verify(orbit.tryAnswer(answer), "one trial is out")
        settle()
    }

    // CV0. The owner's check of #1785: a rule chosen on the scrolled page is whole in the window.
    function test_RulesCV0_chosen_data() { return test_RulesV6_look_data() }
    function test_RulesCV0_chosen(row) {
        enterRules("Deep", {language: row.look.slice(0, 2), darkTheme: row.look.endsWith("dark")})
        win.width = row.width
        win.height = row.height
        settle()
        const flick = view(), rule = shown("rule1"), top = () => rule.mapToItem(flick, 0, 0).y
        const whole = () => {
            settle()
            const at = rule.mapToItem(flick, 0, 0)
            verify(rule.checked && rule.visible && rule.activeFocus && orbit.inView(rule))
            verify(at.x >= 0 && at.y >= 0 && at.x + rule.width <= flick.width && at.y + rule.height <= flick.height, "whole")
        }
        rule.forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_PageDown)
        settle()
        verify(flick.contentY > 0 && rule.activeFocus && top() + rule.height < 0, "above the window")
        keyClick(Qt.Key_Space)
        whole()
        flick.contentY = rule.mapToItem(flick.contentItem, 0, 0).y + 5
        settle()
        verify(top() < 0 && top() + rule.height > 0, "cut off")
        mouseClick(rule)
        whole()
    }

    function test_RulesCV1_use() {
        enterRules("G", {timer: "running"})
        const words = trialWords.en, field = shown("rulesBits"), run = shown("rulesRun"), minute = ["1. Subscription or cheer", words.selected, words.minute]
        compare(trialTexts("open"), trialOf(words))
        type("rulesBits", "10000000")
        keyClick(Qt.Key_Return)
        settle()
        compare(trialTexts("bad"), [...words.intro, words.bad, words.run])
        compare([field.text, field.activeFocus, orbit.describe(field), orbit.tries()], ["10000000", true, words.bad, []])
        type("rulesBits", "100")
        view().contentY = view().contentHeight - view().height
        settle()
        mouseClick(run)
        mouseClick(run)
        const reads = orbit.rulesReads()
        tryVerify(() => orbit.rulesReads() > reads, 3000)
        keyClick(Qt.Key_5)
        settle()
        compare([trialTexts("running"), field.text, run.enabled, field.activeFocus], [trialOf(words, words.running), "100", false, true])
        verify(orbit.tryPending() && orbit.tryAnswer("Z"))
        settle()
        compare(trialTexts("result"), outcomeOf(words, ["100", "1", "+0:01:00", "1:01:00", "0", words.no, ...minute]))
        type("rulesBits", "99")
        compare(trialTexts(), trialOf(words))
        press("rulesRun")
        verify(orbit.tryAnswer("99"))
        settle()
        compare(trialTexts(), outcomeOf(words, ["99", "0", "0:00:00", "1:00:00", "0", words.no, minute[0], words.unmatched]))
        compare(orbit.tries(), ["100", "99"])
    }

    function test_RulesCV2_look_data() { return test_RulesV6_look_data() }
    function test_RulesCV2_look(row) {
        const language = row.look.slice(0, 2), dark = row.look.endsWith("dark"), words = trialWords[language], other = language === "en" ? "de" : "en"
        enterRules("K", {language, darkTheme: dark})
        win.width = row.width
        win.height = row.height
        const flick = view(), field = shown("rulesBits"), run = shown("rulesRun"), expected = outcomeOf(words, words.K)
        tryRules("K")
        compare(trialTexts(row.tag), expected)
        const said = labels(item("rulesTrial")).slice(5)
        verify(said[0].text === words.result && orbit.inView(said[0]), "the result is in view")
        compare(said.map(line => orbit.nameOf(line)), expected.slice(5))
        verify(said.every(line => orbit.roleOf(line) === Accessible.StaticText), "read as text")
        compare([field, run].map(part => orbit.nameOf(part)).concat([field, run].map(part => orbit.roleOf(part))), ["Bits", words.run, Accessible.EditableText, Accessible.Button])
        choose(other, dark)
        compare(trialTexts(), outcomeOf(trialWords[other], trialWords[other].K))
        choose(language, dark)
        let drawn = []
        for (let y = 0; !y || y < flick.contentHeight - 40; y += flick.height - 40) {
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            const seen = orbit.survey(win.contentItem)
            compare([seen.problems, trialTexts([row.tag, y].join("-"))], ["", expected])
            // In the card alone, since the list draws the same names.
            drawn = drawn.concat(orbit.survey(item("rulesTrial")).drawn)
        }
        compare(expected.filter(text => !drawn.includes(text)), [], "every text was drawn")
        verify(flick.contentWidth <= flick.width + 0.5, "nothing sideways")
        compare(stops(), rulesStops.concat("rule1", "rule2", "rule3", "rule4", trialStops))
        const marks = [run, field, run].map(part => {
            part.forceActiveFocus(Qt.TabFocusReason)
            settle()
            return [field, run].map(one => orbit.framePixels(one, dark ? "#52bfe0" : "#0b6685"))
        })
        verify(marks[1][0] > marks[0][0] && marks[2][1] > marks[1][1], "focus marks")
        for (let i = 0; i < 4; ++i)
            keyClick(Qt.Key_Backtab)
        verify(item("rule2").activeFocus, "the way back")
        keyClick(Qt.Key_Space)
        settle()
        compare([item("rule2").checked, trialTexts(), orbit.tries()], [true, expected, ["100"]])
    }

    function test_RulesCV3_reasons() {
        const {en, de} = trialWords
        enterRules("E0")
        tryRules("E0")
        compare([rulesTexts(), trialTexts("empty")], [[ruleWords.en.empty], outcomeOf(en, ["100", "0", "0:00:00", "1:00:00", "0", en.no])])
        for (const name of ["missing_fact", "unsupported_rule", "limit_reached"]) {
            holdRules()
            answerRules(name)
            compare(trialTexts(), trialOf(en, en.changed))
            tryRules(name)
            for (const [language, words] of [["de", de], ["en", en]]) {
                choose(language)
                compare(trialTexts(name.replace("_", "-") + "-" + language), trialOf(words, words[name]))
            }
        }
    }

    function test_RulesCV4_gone() {
        const send = () => { type("rulesBits", "100"); press("rulesRun"); verify(orbit.tryPending()) }
        // Nothing of the trial before is there, not even by undoing.
        const anew = () => {
            const reads = orbit.rulesReads()
            orbit.rules("hold")
            press("menuRules")
            compare([orbit.rulesReads(), orbit.rulesPending()], [reads + 1, true], "a read of its own")
            answerRules("G")
            compare(orbit.triesLate("Z"), 1, "cancelled once")
            settle()
            compare([trialTexts(), item("rulesBits").text], [trialOf(trialWords.en), ""])
            item("rulesBits").forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Z, Qt.ControlModifier)
            compare(item("rulesBits").text, "")
        }
        enterRules("G")
        send()
        go("Server")
        anew()
        send()
        signOut(503)
        compare(trialTexts("sign-out"), trialOf(trialWords.en, trialWords.en.running))
        signOut(200)
        signIn()
        anew()
        compare(orbit.tries(), ["100", "100"])
    }

    function test_RulesCV5_refused_data() { return [{tag: "403"}, {tag: "503"}, {tag: "unusable"}, {tag: "moved"}] }
    function test_RulesCV5_refused(row) {
        const denied = row.tag === "403", moved = row.tag === "moved"
        enterRules("G")
        type("rulesBits", "100")
        press("rulesRun")
        holdRules()
        const reads = orbit.rulesReads()
        verify(orbit.tryAnswer(row.tag))
        settle()
        // Only these two end the read that is out, and its answer comes too late.
        const late = orbit.rulesLate("G")
        settle()
        for (const language of ["de", "en"]) {
            const words = trialWords[language]
            choose(language)
            compare(rulesTexts(), denied ? [words[403]] : moved ? [timeWords[language].loading] : exampleOf(ruleWords[language]))
            compare(hidden("rulesTrial") ? [] : trialTexts(row.tag + "-" + language), denied ? [] : moved ? [words.changed] : trialOf(words, words[row.tag]))
        }
        compare([hidden("rulesBits"), item("menuRules").activeFocus], [denied || moved, denied || moved])
        tryVerify(orbit.rulesPending, 3000)
        compare([orbit.rulesReads(), late], denied || moved ? [reads + 1, 1] : [reads, 0])
        answerRules("G")
        compare([rulesTexts(), trialTexts()], [exampleOf(ruleWords.en), trialOf(trialWords.en, denied ? [] : moved ? trialWords.en.changed : trialWords.en[row.tag])])
        compare([item("rulesBits").text, orbit.tries()], ["100", ["100"]])
    }

    // #1826: one rule switched on or off and tried. Rows SV1-SV4 are the brief's table.
    readonly property var switchWords: ({
        en: {on: "Try switching on", off: "Try switching off", title: "Unsaved change", run: "Try change", discard: "Discard edits", running: "Running trial…",
             intro: "The server checks whether you may make this change and tries it with one test cheer. The test begins with the initial time and zero points. It does not look at the current event, milestones or other events. Nothing is saved or sent to Twitch or your chat.",
             refused: ["You may use this credit yourself, but not put it into a rule.", "1. Alpha, Action 2"]},
        de: {on: "Einschalten testen", off: "Ausschalten testen", title: "Ungespeicherte Änderung", run: "Änderung testen", discard: "Eingaben verwerfen", running: "Test läuft…",
             intro: "Der Server prüft, ob Sie diese Änderung machen dürfen, und probiert sie mit einem Test-Cheer aus. Der Test beginnt mit der Anfangszeit und null Punkten. Er berücksichtigt weder das laufende Event noch Meilensteine oder andere Ereignisse. Nichts wird gespeichert oder an Twitch oder Ihren Chat gesendet.",
             refused: ["Sie dürfen diese Gutschrift selbst verwenden, aber nicht in eine Regel aufnehmen.", "1. Alpha, Aktion 2"]}})
    // The form of the saved rules with the switch in it, and the form of a rule switched "on" or "off".
    function switchOf(language, to, amounts = amountWords[language].edit) {
        const words = trialWords[language]
        return [...words.intro.slice(0, 3), switchWords[language][to], amounts, ...orderWords[language].tools, rankWords[language].tool, triggerWords[language].tool, conditionWords[language].tool, "Bits", words.run]
    }
    function draftOf(language, title, to, ...said) {
        const words = switchWords[language]
        return [words.title, title, ruleWords[language][to], words.intro, words.discard, "Bits", words.run].concat(...said)
    }

    function test_RulesSV1_look_data() {
        return [{tag: "940-en-light", width: 940, height: 600, look: "en-light"}, {tag: "1300-de-dark", width: 1300, height: 800, look: "de-dark"}]
    }
    function test_RulesSV1_look(row) {
        const language = row.look.slice(0, 2), dark = row.look.endsWith("dark"), other = language === "en" ? "de" : "en"
        const outcome = said => outcomeOf(trialWords[said], trialWords[said].K).slice(5).concat(saveWords[said].save), {on, off} = ruleWords[language]
        begin("K0", "capped", {language, darkTheme: dark})
        win.width = row.width
        win.height = row.height
        const change = shown("rulesSwitch"), words = saveWords[language]
        compare([change.text, orbit.nameOf(change), orbit.roleOf(change)], [switchWords[language].on, switchWords[language].on, Accessible.Button])
        press("rulesSwitch")
        const flick = view(), field = shown("rulesBits"), run = shown("rulesRun"), discard = shown("rulesDiscard")
        verify(field.activeFocus && orbit.inView(field) && hidden("rulesSwitch"))
        press("rule2")
        compare(trialTexts(), draftOf(language, "1. Alpha", "on"), "still the first rule")
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        compare([trialTexts("draft-running-" + language), orbit.draftPending(), discard.enabled, run.enabled],
                [draftOf(language, "1. Alpha", "on", switchWords[language].running), true, false, false])
        verify(orbit.draftAnswer("K on"))
        settle()
        const expected = draftOf(language, "1. Alpha", "on", outcome(language))
        compare(trialTexts("draft-" + row.tag), expected)
        verify(orbit.inView(labels(item("rulesTrial"))[7]), "the result is in view")
        compare(rulesTexts().slice(0, 8), ["1. Alpha", off, "2. Beta", on, "3. Gamma", on, "4. Delta", off])
        const save = shown("rulesSave")
        compare([discard, field, run, save].map(part => orbit.nameOf(part)), [switchWords[language].discard, "Bits", switchWords[language].run, words.save])
        compare([discard, field, run, save].map(part => orbit.roleOf(part)), [Accessible.Button, Accessible.EditableText, Accessible.Button, Accessible.Button])
        choose(other, dark)
        compare(trialTexts(), draftOf(other, "1. Alpha", "on", outcome(other)))
        choose(language, dark)
        let drawn = []
        for (let y = 0; !y || y < flick.contentHeight - 40; y += flick.height - 40) {
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            compare([orbit.survey(win.contentItem).problems, trialTexts(["draft", row.tag, y].join("-"))], ["", expected])
            drawn = drawn.concat(orbit.survey(item("rulesTrial")).drawn)
        }
        compare(expected.filter(text => !drawn.includes(text)), [], "every text was drawn")
        verify(flick.contentWidth <= flick.width + 0.5, "nothing sideways")
        compare(stops(), rulesStops.concat("rule1", "rule2", "rule3", "rule4", "rulesDiscard", trialStops, "rulesSave"))
        const ink = dark ? "#52bfe0" : "#0b6685", plain = orbit.framePixels(discard, ink)
        save.forceActiveFocus(Qt.TabFocusReason)
        for (const part of [run, field, discard]) {
            keyClick(Qt.Key_Backtab)
            verify(part.activeFocus, "the way back")
        }
        settle()
        verify(orbit.framePixels(discard, ink) > plain, "focus mark")
        compare(orbit.drafts(), ["100 1. Alpha on"])

        // #1827 (WV1): saved with the other rule selected, by keyboard and by mouse.
        orbit.rules("hold")
        save.forceActiveFocus(Qt.TabFocusReason)
        settle()
        verify(orbit.inView(save))
        dark ? mouseClick(save) : keyClick(Qt.Key_Space)
        settle()
        const saving = [words.edits, ...expected.slice(1, 7), words.saving, ...expected.slice(7, -1)]
        compare([trialTexts("save-pending-" + row.tag), discard.enabled, run.enabled, field.activeFocus], [saving, false, false, true])
        keyClick(Qt.Key_5)
        compare([field.text, orbit.ruleSaves(), orbit.survey(win.contentItem).problems], ["100", ["1. Alpha on from 0"], ""])
        verify(orbit.ruleSaveAnswer("saved 6b"))
        settle()
        compare([trialTexts(), rulesTexts(), orbit.rulesPending()], [[words.saved], [timeWords[language].loading], true])
        verify(item("menuRules").activeFocus, "the focus goes on")
        answerRules("K saved")
        outcomeInView()
        compare(rulesTexts().slice(0, 4), ["1. Alpha", on, "2. Beta", on])
        compare(trialTexts("save-done-" + row.tag), [...switchOf(language, "off"), words.saved])
        compare([field.text, hidden("rulesSave"), orbit.survey(win.contentItem).problems], ["100", true, ""])
        go("Server")
        for (const hints of hintRows()) {
            choose(hints.tag, dark)
            checkHints(hints)
        }
    }

    // #1827: the save of the change that was tried. Rows WV1-WV3 and WV7 are the brief's table.
    readonly property var saveWords: ({
        en: {save: "Save", edits: "Your edits", saving: "Saving…", saved: "Changes saved.",
             unsure: "Save unconfirmed. Check the server values before trying again.",
             conflict: "Save refused. Check the current rules and try your change again before saving.",
             stale: "Discard this change before editing the new settings.", refused: ["You do not have the right to this credit.", "1. Subscription or cheer, Action 1"]},
        de: {save: "Speichern", edits: "Ihre Eingaben", saving: "Wird gespeichert…", saved: "Änderungen gespeichert.",
             unsure: "Speichern nicht bestätigt. Prüfen Sie vor einem neuen Versuch die Serverwerte.",
             conflict: "Speichern abgelehnt. Prüfen Sie die aktuellen Regeln und testen Sie Ihre Änderung vor dem Speichern erneut.",
             stale: "Verwerfen Sie diese Änderung, bevor Sie die neuen Einstellungen bearbeiten.", refused: ["Ihnen fehlt das Recht für diese Gutschrift.", "1. Subscription or cheer, Aktion 1"]}})
    // Tries the switched rule of G and saves it; later reads of the rules are held.
    function saveG(nth) {
        press("rulesRun")
        verify(orbit.draftAnswer("G off"))
        settle()
        orbit.rules("hold")
        press("rulesSave")
        compare(orbit.ruleSaves(), Array(nth).fill("1. Subscription or cheer off from 0"))
    }
    // The last line of the Trial, also when the list has come back and moved it down.
    function outcomeInView() { verify(orbit.inView(labels(item("rulesTrial")).pop()), "the outcome is in view") }
    // In both languages the draft of G with this said below it, `edits` as its title.
    function checkDraft(picture, edits, said) {
        for (const language of ["de", "en"]) {
            choose(language)
            const words = saveWords[language], lines = draftOf(language, "1. Subscription or cheer", "off", [].concat(...said.map(id => words[id])))
            compare(trialTexts(picture + "-" + language), edits ? [words.edits, ...lines.slice(1)] : lines)
            compare([item("rulesBits").text, hidden("rulesSave"), orbit.survey(win.contentItem).problems], ["100", true, ""])
        }
    }

    function test_RulesWV2_refused() {
        begin("G", "G")
        press("rulesSwitch")
        type("rulesBits", "100")
        saveG(1)
        verify(orbit.ruleSaveAnswer("author_use rules.definitions[0].actions[0].delta"))
        answerRules("G")
        verify(orbit.inView(labels(item("rulesTrial"))[7]), "the warning is in view")
        checkDraft("save-refused", false, ["refused"])
        press("rulesDiscard")
        compare([trialTexts(), rulesTexts().slice(0, 2)], [switchOf("en", "off"), ["1. Subscription or cheer", "On"]])
    }

    // The refusal comes when the rules are too old to be shown, and is said once they are back.
    function test_RulesWV2_late() {
        begin("G", "G")
        press("rulesSwitch")
        type("rulesBits", "100")
        saveG(1)
        tryVerify(() => rulesTexts().includes(timeWords.en[503]), 5000)
        verify(orbit.ruleSaveAnswer("author_use rules.definitions[0].actions[0].delta"))
        settle()
        compare([hidden("rulesTrial"), orbit.rulesPending()], [true, true])
        answerRules("G")
        compare([win.width, win.height, trialTexts("save-late")], [940, 600, draftOf("en", "1. Subscription or cheer", "off", saveWords.en.refused)])
        outcomeInView()
    }

    function test_RulesWV3_unsure() {
        begin("G", "G")
        press("rulesSwitch")
        type("rulesBits", "100")
        saveG(1)
        const alone = (answer, id) => {
            verify(orbit.ruleSaveAnswer(answer))
            for (const language of ["de", "en"]) {
                choose(language)
                compare([trialTexts(), rulesTexts()], [[saveWords[language][id]], [timeWords[language].loading]])
            }
        }
        alone("503 unavailable", "unsure")
        answerRules("G")
        outcomeInView()
        checkDraft("save-unsure", true, ["unsure"])
        compare(orbit.ruleSaves().length, 1, "nothing is sent again by itself")
        saveG(2)
        alone("409 conflict", "conflict")
        answerRules("Pair")
        outcomeInView()
        checkDraft("save-conflict", false, ["conflict", "stale"])
        compare([shown("rulesRun").enabled, shown("rulesDiscard").enabled, orbit.ruleSaves().length], [false, true, 2])
    }

    // Without the page Time the file is still the place for times, but not for rules.
    function test_RulesWV7_server_data() { return hintRows() }
    function test_RulesWV7_server(row) {
        enter({capabilities: withRules.filter(id => id !== "api.setup-time.v1"), setup: 2, timer: "ready", language: row.tag})
        go("Server")
        const said = texts(item("guidedSetup")), at = text => said.indexOf(text)
        compare([said[at(row.lock) + 1], said[at(row.timer) + 2], said[at(row.excludes) - 1]], [row.plain[0], row.old, row.plain[1]])
        checkSources(row, said, 2)
        compare(row.gone.concat(row.file, row.source, row.trial).filter(text => said.includes(text)), [])
        compare(orbit.rulesReads(), 0)
        view().contentY = view().contentHeight - view().height
        settle()
        compare(orbit.survey(win.contentItem).problems, "")
        verify(orbit.capture("server-hints-" + row.tag), "picture")
    }

    function test_RulesSV2_refused() {
        begin("K", "G")
        const flick = view(), field = shown("rulesBits")
        flick.contentY = flick.contentHeight - flick.height
        settle()
        mouseClick(shown("rulesSwitch"))
        settle()
        compare(trialTexts("draft"), draftOf("en", "1. Alpha", "off"))
        type("rulesBits", "01")
        press("rulesRun")
        compare([field.text, field.activeFocus, orbit.describe(field), orbit.drafts()], ["01", true, trialWords.en.bad, []])
        type("rulesBits", "100")
        press("rulesRun")
        verify(orbit.draftAnswer("author_grant rules.definitions[0].actions[1].delta"))
        settle()
        verify(orbit.inView(labels(item("rulesTrial"))[8]), "the warning is in view")
        for (const language of ["de", "en"]) {
            choose(language)
            compare(trialTexts("draft-refused-" + language), draftOf(language, "1. Alpha", "off", switchWords[language].refused))
        }
        compare(orbit.survey(win.contentItem).problems, "")
        press("rulesDiscard")
        compare([trialTexts(), field.text, item("rulesSwitch").activeFocus], [switchOf("en", "off"), "100", true])
        compare([rulesTexts().slice(0, 2), orbit.drafts(), orbit.tries()], [["1. Alpha", "On"], ["100 1. Alpha off"], []])
    }

    // Without a word that the event has not started no rule can be switched.
    function test_RulesSV3_start() {
        // The picture shows the controls of the card.
        const look = picture => {
            const last = shown("rulesRun")
            view().contentY = Math.max(0, last.mapToItem(view().contentItem, 0, last.height).y + 24 - view().height)
            settle()
            verify([last, item("rulesBits")].concat(hidden("rulesSwitch") ? [] : item("rulesSwitch")).every(part => orbit.inView(part)), "in view")
            return trialTexts(picture)
        }
        const plain = trialOf(trialWords.en), open = switchOf("en", "off"), minute = ["1. Subscription or cheer", trialWords.en.selected, trialWords.en.minute]
        enterRules("G")
        verify(orbit.timePending())
        compare(look("draft-unknown"), plain)
        orbit.time("G")
        settle()
        shown("rulesSwitch")
        compare(look("draft-open"), open)
        orbit.time("G locked")
        tryVerify(() => hidden("rulesSwitch"), 3000)
        compare(look("draft-started"), plain)
        tryRules("Z")
        compare(trialTexts(), outcomeOf(trialWords.en, ["100", "1", "+0:01:00", "1:01:00", "0", "No", ...minute]))
        cleanup()
        enterRules("G", {capabilities: withRules.filter(id => id !== "api.setup-time.v1"), setup: 2})
        compare(trialTexts(), open, "what prevents the Start is not a Start")
        now.setup = 1
        tryVerify(orbit.setupPending, 3000)
        settle()
        compare(trialTexts(), plain)
    }

    function test_RulesSV4_gone() {
        const send = () => { press("rulesSwitch"); type("rulesBits", "100"); press("rulesRun"); verify(orbit.draftPending()) }
        // Nothing of the change before is there, not even by undoing.
        const anew = () => {
            orbit.rules("hold")
            press("menuRules")
            answerRules("G")
            compare(orbit.draftsLate("G off"), 1, "cancelled once")
            settle()
            compare([trialTexts(), item("rulesBits").text], [switchOf("en", "off"), ""])
            item("rulesBits").forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Z, Qt.ControlModifier)
            compare(item("rulesBits").text, "")
        }
        begin("G", "G")
        send()
        go("Server")
        anew()
        send()
        signOut(503)
        compare(trialTexts("draft-sign-out"), draftOf("en", "1. Subscription or cheer", "off", switchWords.en.running))
        signOut(200)
        signIn()
        anew()
        compare(orbit.drafts(), Array(2).fill("100 1. Subscription or cheer off"))
    }

    // #1833, R1826-11. The event starts elsewhere while the change is being tried.
    function test_RulesSV5_started() {
        begin("G", "G")
        compare(rulesTexts()[0], "1. Subscription or cheer")
        press("rulesSwitch")
        type("rulesBits", "100")
        press("rulesRun")
        const discard = shown("rulesDiscard"), locked = draftOf("en", "1. Subscription or cheer", "off", timeWords.en.locked)
        compare([orbit.drafts(), orbit.draftPending(), discard.enabled], [["100 1. Subscription or cheer off"], true, false])
        orbit.time("hold")
        tryVerify(orbit.timePending, 3000)
        verify(orbit.timeAnswer("G locked"))
        const enabled = [discard.enabled]
        settle()
        compare([trialTexts("draft-locked"), orbit.draftPending()], [locked, false])
        const reads = orbit.rulesReads()
        tryVerify(() => orbit.rulesReads() > reads, 3000)
        settle()
        enabled.push(discard.enabled)
        compare(enabled, [true, true], "at once and after an equal read")
        compare(orbit.draftsLate("G off"), 1, "cancelled once")
        settle()
        compare(trialTexts(), locked, "no late result")
        press("rulesDiscard")
        compare([trialTexts(), item("rulesBits").text], [trialOf(trialWords.en), "100"])
    }

    // #1837: the amounts of one rule, or its first action. Rows AV1 and AV2 are V1 and V2 of the brief.
    readonly property var amountWords: ({
        en: {edit: "Edit amounts", first: "Add first action", units: ["Time", "Points"], one: ["Action 1 · Points"], two: ["Edit amounts or change the list once. Triggers and conditions stay unchanged.", "Action 1 · Time (H:MM:SS)", "Change to points", "Remove action", "Move up", "Move down",
                   "Action 2 · Points", "Change to time", "Remove action", "Move up", "Move down", "Add time at end", "Add points at end"],
             negative: "Points cannot be negative.", read: ["-0.40 ms", "1.20e+03 millionths of a point"], after: "Points: +0.000001",
             points: ["100", "1", "0:00:00", "1:00:00", "+0.000001", "No", "1. Alpha", "Selected", "Points: Requested +0.000001, Applied +0.000001"],
             both: ["100", "1", "+0:00:00.001", "1:00:00.001", "+0.000001", "No", "1. Alpha", "Selected", "Time: Requested +0:00:00.001, Applied +0:00:00.001, Time limited by the cap: No",
                    "Points: Requested +0.000001, Applied +0.000001", "2. Beta", "Off"],
             zero: ["100", "1", "+0:00:00.001", "1:00:00.001", "0", "No", "1. Alpha", "Selected", "Time: Requested +0:00:00.001, Applied +0:00:00.001, Time limited by the cap: No",
                    "Points: Requested 0, Applied 0", "Action 2: This action adds nothing in this trial.", "2. Beta", "Off"]},
        de: {edit: "Beträge bearbeiten", first: "Erste Aktion hinzufügen", units: ["Zeit", "Punkte"], one: ["Aktion 1 · Punkte"], two: ["Bearbeiten Sie Beträge oder ändern Sie die Liste einmal. Auslöser und Bedingungen bleiben unverändert.", "Aktion 1 · Zeit (H:MM:SS)", "In Punkte ändern", "Aktion entfernen", "Nach oben", "Nach unten",
                   "Aktion 2 · Punkte", "In Zeit ändern", "Aktion entfernen", "Nach oben", "Nach unten", "Zeit am Ende hinzufügen", "Punkte am Ende hinzufügen"],
             negative: "Punkte dürfen nicht negativ sein.", read: ["-0.40 ms", "1.20e+03 Millionstel eines Punkts"], after: "Punkte: +0,000001",
             points: ["100", "1", "0:00:00", "1:00:00", "+0,000001", "Nein", "1. Alpha", "Ausgewählt", "Punkte: Angefordert +0,000001, Angewendet +0,000001"],
             zero: ["100", "1", "+0:00:00,001", "1:00:00,001", "0", "Nein", "1. Alpha", "Ausgewählt", "Zeit: Angefordert +0:00:00,001, Angewendet +0:00:00,001, Zeit durch Höchstzeit begrenzt: Nein",
                    "Punkte: Angefordert 0, Angewendet 0", "Aktion 2: Diese Aktion schreibt in diesem Test nichts gut.", "2. Beta", "Aus"]}})
    // The draft of Alpha with these inputs before its buttons, then what is said of it.
    function amountsOf(language, inputs, ...said) {
        const all = draftOf(language, "1. Alpha", "on", ...said)
        return [...all.slice(0, 4), ...inputs, ...all.slice(4)]
    }
    function figuresOf(language, said) { return outcomeOf(trialWords[language], amountWords[language][said]).slice(5) }
    function amounts() { return [item("rulesAmount1").text, item("rulesAmount2").text] }

    function test_RulesAV1_first_data() { return test_RulesSV1_look_data() }
    function test_RulesAV1_first(row) {
        const language = row.look.slice(0, 2), dark = row.look.endsWith("dark"), words = amountWords[language], use = name => dark ? click(name) : press(name)
        begin("Empty", "G", {language, darkTheme: dark})
        win.width = row.width
        win.height = row.height
        const open = shown("rulesAmounts")
        compare([trialTexts(), orbit.nameOf(open), orbit.roleOf(open)], [switchOf(language, "off", words.first), words.first, Accessible.Button])
        use("rulesAmounts")
        compare([trialTexts("amounts-choice-" + row.tag), hidden("rulesSwitch", "rulesAmounts"), item("rulesFirstTime").activeFocus, shown("rulesRun").enabled],
                [amountsOf(language, words.units), true, true, false])
        use("rulesFirstPoints")
        type("rulesAmount1", "-0.000001")
        type("rulesBits", "100")
        use("rulesRun")
        const field = item("rulesAmount1")
        compare([trialTexts("amounts-negative-" + row.tag), field.text, field.activeFocus, orbit.describe(field), orbit.drafts()],
                [amountsOf(language, [...words.units, ...words.one, words.negative]), "-0.000001", true, words.negative, []])
        verify(orbit.inView(field) && orbit.survey(win.contentItem).problems === "")
        type("rulesAmount1", "0.000001")
        use("rulesRun")
        verify(orbit.draftAnswer("First 67 points 1 3600000"))
        settle()
        const save = shown("rulesSave"), formOf = said => amountsOf(said, [...amountWords[said].units, ...amountWords[said].one], figuresOf(said, "points"), saveWords[said].save)
        for (const said of [language === "en" ? "de" : "en", language]) {
            choose(said, dark)
            compare([trialTexts(), field.text, save.enabled], [formOf(said), "0.000001", true])
        }
        let drawn = []
        for (let y = 0, flick = view(); !y || y < flick.contentHeight - 40; y += flick.height - 40) {
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            compare([orbit.survey(win.contentItem).problems, trialTexts(["amounts", row.tag, y].join("-"))], ["", formOf(language)])
            drawn = drawn.concat(orbit.survey(item("rulesTrial")).drawn)
        }
        compare(formOf(language).filter(text => !drawn.includes(text)), [], "every text was drawn")
        const order = ["rulesFirstTime", "rulesFirstPoints", "rulesAmount1", "rulesDiscard", "rulesBits", "rulesRun", "rulesSave"], ink = dark ? "#52bfe0" : "#0b6685"
        compare(stops(), rulesStops.concat("rule1", order))
        compare(order.slice(0, 3).map(name => orbit.nameOf(item(name))), [...words.units, ...words.one])
        const plain = orbit.framePixels(field, ink)
        save.forceActiveFocus(Qt.TabFocusReason)
        for (const name of order.slice(2, -1).reverse()) {
            keyClick(Qt.Key_Backtab)
            verify(item(name).activeFocus, "the way back")
        }
        settle()
        verify(orbit.framePixels(field, ink) > plain, "focus mark")
        for (const name of ["rulesFirstPoints", "rulesFirstTime"]) {
            keyClick(Qt.Key_Backtab)
            settle()
            verify(item(name).activeFocus && orbit.capture(["amounts-back", row.tag, name.toLowerCase()].join("-")), "the way back")
        }
        orbit.rules("hold")
        use("rulesSave")
        compare([orbit.drafts(), orbit.ruleSaves()], [["100 1. Alpha on"], ["1. Alpha on from 0"]])
        verify(orbit.ruleSaveAnswer("saved 67"))
        answerRules("First 67 points 1")
        compare(rulesTexts(), [...alphaOf(ruleWords[language]).slice(0, -1), words.after])
        compare(trialTexts("amounts-saved-" + row.tag), [...switchOf(language, "off"), saveWords[language].saved])
    }

    function test_RulesAV2_both() {
        begin("Pair", "G")
        press("rulesAmounts")
        for (const language of ["de", "en"]) {
            choose(language)
            compare([trialTexts("amounts-pair-" + language), amounts()], [amountsOf(language, amountWords[language].two), amountWords[language].read])
        }
        type("rulesAmount1", "0:00:00.001")
        type("rulesAmount2", "0.000001")
        type("rulesBits", "100")
        const attempt = (answer, said) => {
            press("rulesRun")
            verify(orbit.draftAnswer(answer))
            settle()
            compare(trialTexts("amounts-" + said), amountsOf("en", amountWords.en.two, figuresOf("en", said), "Save"))
        }
        attempt("Pair 7062 1 3600001 1", "both")
        type("rulesAmount2", "-0")
        attempt("Pair 7063 1 3600001 0", "zero")
        choose("de")
        compare(trialTexts("amounts-zero-de"), amountsOf("de", amountWords.de.two, figuresOf("de", "zero"), "Speichern"))
        press("rulesSave")
        verify(orbit.ruleSaveAnswer("author_grant rules.definitions[0].actions[1].delta"))
        settle()
        const warning = labels(item("rulesTrial")).slice(-2)
        compare([warning.map(line => line.text), warning.map(line => orbit.look(line))], [switchWords.de.refused, ["", ""]])
        verify(orbit.capture("amounts-refused-seen"))
        for (const language of ["de", "en"]) {
            choose(language)
            compare([trialTexts("amounts-refused-" + language), amounts(), item("rulesBits").text, hidden("rulesSave"), orbit.survey(win.contentItem).problems],
                    [amountsOf(language, amountWords[language].two, switchWords[language].refused), ["0:00:00.001", "-0"], "100", true, ""])
        }
        press("rulesDiscard")
        compare([trialTexts(), rulesTexts(), orbit.ruleSaves()], [switchOf("en", "off"), pairOf(ruleWords.en, 1), ["1. Alpha on from 0"]])
    }

    // #1883: a change that is accepted at the last revision there is could not be saved.
    function test_RulesAV5_last() {
        begin("G", "G")
        press("rulesSwitch")
        type("rulesBits", "100")
        tryOrder("G off last")
        compare([hidden("rulesSave"), item("rulesSave").enabled, orbit.ruleSaves(), item("rulesBits").text], [true, false, [], "100"])
        for (const language of ["de", "en"]) {
            choose(language)
            compare(trialTexts("draft-last-" + language), draftOf(language, "1. Subscription or cheer", "off", trialWords[language].unusable))
        }
    }

    // #1838: one rule inserted, copied, renamed, removed or moved. Rows OV1-OV3 are the brief's table.
    readonly property var orderWords: ({
        en: {tools: ["Insert rule", "Duplicate", "Name and description", "Remove rule", "Move up", "Move down"], fields: ["Name", "Description"], missing: "Enter a name.",
             hint: "Off. Matches every cheer. No actions yet.", action: ", Action 2", ms: ["100", "1", "+0:00:00.017", "1:00:00.017", "0", "No", "1. Beta", "Selected", "Time: Requested +0:00:00.017, Applied +0:00:00.017, Time limited by the cap: No"],
             minute: ["100", "1", "+0:01:00", "1:01:00", "0", "No", "1. 猫", "Selected", "Time: Requested +0:01:00, Applied +0:01:00, Time limited by the cap: No"], ties: ["Group won by: 1. Beta", "Equal priority", "1. Beta\n2. Alpha"]},
        de: {tools: ["Regel einfügen", "Duplizieren", "Name und Beschreibung", "Regel entfernen", "Nach oben", "Nach unten"], fields: ["Name", "Beschreibung"], missing: "Geben Sie einen Namen ein.",
             hint: "Aus. Gilt für jeden Cheer. Noch keine Aktionen.", action: ", Aktion 2", ms: ["100", "1", "+0:00:00,017", "1:00:00,017", "0", "Nein", "1. Beta", "Ausgewählt", "Zeit: Angefordert +0:00:00,017, Angewendet +0:00:00,017, Zeit durch Höchstzeit begrenzt: Nein"],
             minute: ["100", "1", "+0:01:00", "1:01:00", "0", "Nein", "1. 猫", "Ausgewählt", "Zeit: Angefordert +0:01:00, Angewendet +0:01:00, Zeit durch Höchstzeit begrenzt: Nein"], ties: ["Gewinner der Gruppe: 1. Beta", "Gleiche Priorität", "1. Beta\n2. Alpha"]}})
    readonly property var orderTools: ["rulesInsert", "rulesDuplicate", "rulesTexts", "rulesRemove", "rulesUp", "rulesDown"]
    readonly property string ownText: " <b>&</b>\ne\u0301 "
    // The draft that `tool` begins: what is changed of which rule, then the name and the description if they can be edited.
    function orderOf(language, tool, title, to, values, ...said) {
        const words = orderWords[language], [heading, name, state, ...below] = draftOf(language, title, to, ...said)
        const fields = values ? [].concat(...words.fields.map((label, i) => [label].concat(values[i] || []))) : []
        return [heading, words.tools[orderTools.indexOf(tool)], name, state].concat(tool === "rulesInsert" ? words.hint : [], below[0], fields, below.slice(1))
    }
    function saidOf(language, said) { return outcomeOf(trialWords[language], said).slice(5) }
    // Tries the draft and gives the answer.
    function tryOrder(answer) {
        press("rulesRun")
        verify(orbit.draftAnswer(answer), "one draft is out")
        settle()
    }

    function test_RulesOV1_texts_data() { return [{tag: "en-light"}, {tag: "de-dark"}] }
    function test_RulesOV1_texts(row) {
        const language = row.tag.slice(0, 2), dark = row.tag.endsWith("dark"), other = dark ? "en" : "de", words = orderWords[language], about = "One minute per qualifying event"
        begin("G", "G", {language, darkTheme: dark})
        compare(trialTexts(), switchOf(language, "off"))
        compare(orderTools.map(name => orbit.nameOf(shown(name))), words.tools)
        compare(orderTools.map(name => item(name).enabled), [true, true, true, true, false, false])
        dark ? click("rulesTexts") : press("rulesTexts")
        const name = shown("rulesName"), description = shown("rulesDescription")
        verify(name.activeFocus && orbit.inView(name))
        compare(trialTexts("order-texts-" + row.tag), orderOf(language, "rulesTexts", "1. Subscription or cheer", "on", ["Subscription or cheer", about]))
        compare([name, description].map(field => orbit.nameOf(field)).concat([name, description].map(field => orbit.roleOf(field))), [...words.fields, Accessible.EditableText, Accessible.EditableText])
        type("rulesName", "")
        type("rulesBits", "100")
        press("rulesRun")
        compare([name.activeFocus, orbit.describe(name), orbit.drafts()], [true, words.missing, []])
        verify(texts(item("rulesTrial")).includes(words.missing) && orbit.inView(name))
        // The whole text is drawn as it is in the field that has the focus.
        const drawnIn = field => {
            compare([field.activeFocus, orbit.look(field)], [true, ""])
            verify(orbit.capture(["order-focus", row.tag, field.objectName.toLowerCase()].join("-")))
        }
        type("rulesName", "猫")
        drawnIn(name)
        keyClick(Qt.Key_Return)
        compare([name.text, description.activeFocus, description.text], ["猫", true, about])
        keyClick(Qt.Key_Backtab)
        verify(name.activeFocus)
        keyClick(Qt.Key_Enter)
        verify(description.activeFocus && name.text === "猫")
        type("rulesDescription", "a")
        keyClick(Qt.Key_Return)
        compare(description.text, "a\n")
        type("rulesDescription", ownText)
        drawnIn(description)
        for (const next of ["rulesDiscard", "rulesBits", "rulesRun"]) {
            keyClick(Qt.Key_Tab)
            verify(item(next).activeFocus, next)
        }
        tryOrder("Texts 8a")
        const formOf = (said, value) => orderOf(said, "rulesTexts", "1. 猫", "on", ["猫", value], saidOf(said, orderWords[said].minute), saveWords[said].save)
        for (const said of [other, language]) {
            choose(said, dark)
            compare([trialTexts("order-tried-" + row.tag + "-" + said), name.text, description.text], [formOf(said, ownText), "猫", ownText])
            compare(orbit.survey(win.contentItem).problems, "")
        }
        type("rulesDescription", "")
        compare([hidden("rulesSave"), trialTexts()], [true, orderOf(language, "rulesTexts", "1. 猫", "on", ["猫", ""])])
        tryOrder("Texts 8b")
        compare(trialTexts(), formOf(language, ""))
        orbit.rules("hold")
        press("rulesSave")
        compare([orbit.drafts(), orbit.ruleSaves()], [Array(2).fill("100 1. 猫 on"), ["1. 猫 on from 0"]])
        verify(orbit.ruleSaveAnswer("saved 8b"))
        answerRules("Cat")
        compare(trialTexts(), [...switchOf(language, "off"), saveWords[language].saved])
        compare([rulesTexts()[0], rulesTexts().includes(about), hidden("rulesName")], ["1. 猫", false, true])
    }

    function test_RulesOV2_list() {
        begin("T", "G")
        const saved = rulesTexts()
        press("rulesRemove")
        verify(item("rulesBits").activeFocus)
        type("rulesBits", "100")
        const tryBoth = (picture, answer, expected) => {
            tryOrder(answer)
            for (const language of ["de", "en"]) {
                choose(language)
                const words = orderWords[language]
                compare(trialTexts("order-" + picture + "-" + language), expected(language, saidOf(language, words.ms), words))
                compare(orbit.survey(win.contentItem).problems, "")
            }
            compare(rulesTexts(), saved, "the saved rules")
        }
        tryBoth("remove", "Alone 8c", (language, said) => orderOf(language, "rulesRemove", "1. Alpha", "on", null, said, saveWords[language].save))
        press("rulesDiscard")
        verify(item("rulesRemove").activeFocus)
        compare(trialTexts(), switchOf("en", "off"))
        verify(!item("rulesUp").enabled)
        press("rulesDown")
        tryBoth("move", "Beta first 86", (language, said, words) => orderOf(language, "rulesDown", "1. Alpha → 2", "on", null, said, "2. Alpha", words.ties, saveWords[language].save))
        compare([orbit.drafts().length, orbit.ruleSaves()], [2, []])
    }

    function test_RulesOV3_added() {
        enterRules("E0")
        orbit.time("G")
        settle()
        verify(shown("rulesInsert").enabled && hidden("rulesSwitch", "rulesAmounts", ...orderTools.slice(1)))
        press("rulesInsert")
        verify(item("rulesName").activeFocus)
        for (const language of ["de", "en"]) {
            choose(language)
            compare(trialTexts("order-insert-" + language), orderOf(language, "rulesInsert", "1. ", "off", ["", ""]))
        }
        press("rulesDiscard")
        verify(item("rulesInsert").activeFocus && hidden("rulesName"))
        cleanup()
        begin("Pair", "G")
        press("rulesDuplicate")
        type("rulesBits", "100")
        tryOrder("author_use rules.definitions[1].actions[1].delta")
        for (const language of ["de", "en"]) {
            choose(language)
            const words = saveWords[language]
            compare(trialTexts("order-copy-" + language), orderOf(language, "rulesDuplicate", "2. Alpha", "off", ["Alpha", "<b>A</b>\ne\u0301"], words.refused[0], "2. Alpha" + orderWords[language].action))
            verify(orbit.inView(labels(item("rulesTrial")).pop()), "the warning is in view")
            compare([win.width, win.height, item("rulesBits").text, hidden("rulesSave"), orbit.survey(win.contentItem).problems], [940, 600, "100", true, ""])
        }
    }

    // #1839: the priority, the group and the exclusions of one rule. Rows GV1 and GV2 are the brief's table.
    readonly property var rankWords: ({
        en: {tool: "Priority, group, exclusions", first: "Group 1 · 1. Alpha", fresh: "New group", hint: "A rule can only exclude rules that rank lower, and never itself.",
             bad: "The number is not valid or too large. Enter a whole number such as 10, 0 or -5, without a plus sign or leading zeros.",
             won: "Group won by: 2. Beta", excluded: ["Excluded by: 1. Alpha", "Equal priority", "1. Alpha\n2. Beta"], rank: ["The excluded rule must rank lower.", "1. Alpha", "Excludes: 2. Beta"]},
        de: {tool: "Priorität, Gruppe, Ausschlüsse", first: "Gruppe 1 · 1. Alpha", fresh: "Neue Gruppe", hint: "Eine Regel kann nur nachrangige Regeln ausschließen und nie sich selbst.",
             bad: "Die Zahl ist ungültig oder zu groß. Geben Sie eine ganze Zahl wie 10, 0 oder -5 ein, ohne Pluszeichen oder führende Nullen.",
             won: "Gewinner der Gruppe: 2. Beta", excluded: ["Ausgeschlossen durch: 1. Alpha", "Gleiche Priorität", "1. Alpha\n2. Beta"], rank: ["Die ausgeschlossene Regel muss nachrangig sein.", "1. Alpha", "Schließt aus: 2. Beta"]}})
    readonly property var rankStops: ["rulesPriority", "rulesGroup0", "rulesGroup1", "rulesGroup2"]
    // The draft of a rule: its priority, its group and `other`, which it can exclude, then what is said of it.
    function rankOf(language, title, to, other, problem, ...said) {
        const words = rankWords[language], names = ruleWords[language], [heading, name, state, intro, ...below] = draftOf(language, title, to, ...said)
        return [heading, words.tool, name, state, intro, names.priority].concat(problem ? words.bad : [], names.group, names.order, names.none, words.first, words.fresh,
                                                                                names.excludes, words.hint, other, below)
    }
    function chosenOf(names) { return names.filter(name => orbit.checkedOf(shown(name))) }

    function test_RulesGV1_edit_data() { return [{tag: "en-light"}, {tag: "de-dark"}] }
    function test_RulesGV1_edit(row) {
        const language = row.tag.slice(0, 2), dark = row.tag.endsWith("dark"), other = dark ? "en" : "de", words = rankWords[language], use = name => dark ? click(name) : press(name)
        begin("T", "G", {language, darkTheme: dark})
        compare(trialTexts("rank-open-" + row.tag), switchOf(language, "off"))
        const open = shown("rulesSelection"), order = [...rankStops, "rulesExclude2", "rulesDiscard", ...trialStops, "rulesSave"]
        compare([orbit.nameOf(open), orbit.roleOf(open)], [words.tool, Accessible.Button])
        use("rulesSelection")
        const field = shown("rulesPriority"), choices = rankStops.slice(1), other2 = shown("rulesExclude2"), names = ruleWords[language]
        compare([field.activeFocus, orbit.inView(field), field.text, hidden("rulesSelection", "rulesExclude1")], [true, true, "0", true])
        compare(trialTexts("rank-draft-" + row.tag), rankOf(language, "1. Alpha", "on", "2. Beta"))
        compare([field, ...choices.map(item), other2].map(part => orbit.nameOf(part)), [names.priority, names.none, words.first, words.fresh, "2. Beta"])
        compare([field, ...choices.map(item), other2].map(part => orbit.roleOf(part)), [Accessible.EditableText, ...Array(3).fill(Accessible.RadioButton), Accessible.CheckBox])
        compare(chosenOf([...choices, "rulesExclude2"]), ["rulesGroup1"])
        type("rulesPriority", "")
        type("rulesBits", "100")
        use("rulesRun")
        compare([trialTexts("rank-wrong-" + row.tag), field.text, field.activeFocus, orbit.describe(field), orbit.drafts()], [rankOf(language, "1. Alpha", "on", "2. Beta", true), "", true, words.bad, []])
        verify(orbit.inView(field) && orbit.survey(win.contentItem).problems === "")
        type("rulesPriority", "-1")
        keyClick(Qt.Key_Return)
        verify(orbit.draftAnswer("Duel b3 62 exclusive_group"))
        settle()
        const formOf = (said, outcome) => rankOf(said, "1. Alpha", "on", "2. Beta", false, saidOf(said, outcome), saveWords[said].save)
        for (const said of [other, language]) {
            const {ms} = orderWords[said]
            choose(said, dark)
            compare([trialTexts("rank-lower-" + row.tag + "-" + said), field.text], [formOf(said, [...ms.slice(0, 6), "1. Alpha", rankWords[said].won, "2. Beta", ...ms.slice(7)]), "-1"])
            compare(orbit.survey(win.contentItem).problems, "")
        }
        for (const name of ["rulesGroup0", "rulesGroup2", "rulesGroup1"]) {
            use(name)
            compare([chosenOf(choices), item(name).activeFocus, orbit.inView(item(name)), hidden("rulesSave")], [[name], true, true, true])
        }
        type("rulesPriority", "0")
        use("rulesExclude2")
        verify(orbit.checkedOf(other2) && other2.activeFocus)
        compare(trialTexts(), rankOf(language, "1. Alpha", "on", "2. Beta"))
        use("rulesRun")
        verify(orbit.draftAnswer("Duel b4 61 excluded tie"))
        settle()
        const {minute} = orderWords[language], expected = formOf(language, [...minute.slice(0, 6), "1. Alpha", ...minute.slice(7), "2. Beta", ...words.excluded])
        let drawn = []
        for (let y = 0, flick = view(); !y || y < flick.contentHeight - 40; y += flick.height - 40) {
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            compare([orbit.survey(win.contentItem).problems, trialTexts(["rank", row.tag, y].join("-")), flick.contentWidth <= flick.width + 0.5], ["", expected, true])
            drawn = drawn.concat(orbit.survey(item("rulesTrial")).drawn)
        }
        compare(expected.filter(text => !drawn.includes(text)), [], "every text was drawn")
        compare(stops(), rulesStops.concat("rule1", "rule2", order))
        const ink = dark ? "#52bfe0" : "#0b6685", marked = [field, item("rulesGroup0"), other2], plain = marked.map(part => orbit.framePixels(part, ink))
        shown("rulesSave").forceActiveFocus(Qt.TabFocusReason)
        for (const name of order.slice(0, -1).reverse()) {
            keyClick(Qt.Key_Backtab)
            settle()
            verify(item(name).activeFocus && orbit.inView(item(name)), "the way back: " + name)
            const at = marked.indexOf(item(name))
            verify(at < 0 || orbit.framePixels(item(name), ink) > plain[at], "focus mark: " + name)
        }
        orbit.rules("hold")
        use("rulesSave")
        verify(orbit.ruleSaveAnswer("saved b4"))
        answerRules("T saved")
        compare(rulesTexts("rank-saved-" + row.tag), rulesOf(names, ["Alpha", "Beta"], 1, [minuteAbout, names.on, names.priority, "0", names.group, "1", names.order, names.excludes, "2. Beta",
                                                                                         ...names.when, names.actions, names.minute]))
        compare(trialTexts(), [...switchOf(language, "off"), saveWords[language].saved])
        compare([orbit.drafts(), orbit.ruleSaves()], [Array(2).fill("100 1. Alpha on"), ["1. Alpha on from 0"]])
    }

    // The rule that excludes the changed one is named, and the entry stays until it is discarded.
    function test_RulesGV2_rank() {
        begin("Pair", "G")
        press("rule2")
        press("rulesSelection")
        verify(hidden("rulesExclude2") && !orbit.checkedOf(shown("rulesExclude1")))
        type("rulesPriority", "21")
        type("rulesBits", "100")
        press("rulesRun")
        verify(orbit.draftAnswer("rank 0 1"))
        settle()
        for (const language of ["de", "en"]) {
            choose(language)
            compare(trialTexts("rank-refused-" + language), rankOf(language, "2. Beta", "off", "1. Alpha", false, rankWords[language].rank))
            compare([item("rulesPriority").text, item("rulesBits").text, hidden("rulesSave"), orbit.survey(win.contentItem).problems], ["21", "100", true, ""])
            const warning = labels(item("rulesTrial")).slice(-3)
            verify(warning.every(line => orbit.look(line) === ""), "the whole warning is drawn")
        }
        press("rulesDiscard")
        compare([shown("rulesSelection").activeFocus, trialTexts()], [true, switchOf("en", "on", amountWords.en.first)])
        compare([orbit.drafts(), orbit.ruleSaves()], [["100 2. Beta off"], []])
    }

    // #501: another format alone leaves the page where the owner has scrolled it, away from a refusal. Another
    // language and the same refusal after a new try go to it.
    function test_RulesGV3_format() {
        begin("Pair", "G")
        press("rule2")
        press("rulesSelection")
        type("rulesPriority", "21")
        type("rulesBits", "100")
        const flick = view(), refused = rankOf("en", "2. Beta", "off", "1. Alpha", false, rankWords.en.rank)
        const seen = () => labels(item("rulesTrial")).slice(-3).every(line => orbit.look(line) === "")
        const top = () => {
            flick.contentY = 0
            settle()
            verify(!seen(), "out of sight")
        }
        for (const format of ["de_DE", "en_US"]) {
            press("rulesRun")
            top()
            verify(orbit.draftAnswer("rank 0 1"))
            tryVerify(seen, 5000, "the page goes to the refusal")
            top()
            let settled = false
            orbit.languageModel().formatChoice = format
            Qt.callLater(() => settled = true) // after what the change has put off
            tryVerify(() => settled)
            settle()
            compare([flick.contentY, trialTexts()], [0, refused])
        }
        choose("de")
        verify(seen(), "the page goes to the translated refusal")
        compare(orbit.drafts(), Array(2).fill("100 2. Beta off"))
    }

    // How much is drawn of a mark before the text of an entry. A fill of the whole entry or another colour is none.
    function markOf(name) {
        const entry = shown(name), left = labels(entry)[0].mapToItem(entry, 0, 0).x
        const probe = Qt.createQmlObject(`import QtQuick; Item { x: 4; y: 4; width: ${left - 5}; height: ${entry.height - 8} }`, entry)
        const ink = probe.width * probe.height - orbit.pixels(probe, orbit.surface(probe))
        probe.destroy()
        return ink
    }
    // The entries with clearly more of a mark than the others.
    function markedOf(names) {
        const ink = names.map(markOf), least = Math.min(...ink)
        return names.filter((name, i) => ink[i] > least + 20)
    }

    // R1839-1. The group chosen can be seen while no entry can be used: on a draft of other settings (G16) and during a trial.
    function test_RulesGV3_mark() {
        const choices = rankStops.slice(1)
        const check = (picture, chosen) => {
            for (const look of ["de-dark", "en-light"]) {
                choose(look.slice(0, 2), look.endsWith("dark"))
                const flick = view()
                flick.contentY = item(choices[0]).mapToItem(flick.contentItem, 0, 0).y - 200
                settle()
                verify(choices.every(name => !item(name).enabled && orbit.inView(item(name))), "in view, for no use")
                trialTexts(["rank", picture, look].join("-"))
                compare([markedOf(choices), chosenOf(choices)], [[chosen], [chosen]], look)
            }
        }
        begin("T", "G")
        press("rulesSelection")
        press("rulesGroup0")
        holdRules()
        answerRules("Pair")
        verify(trialTexts().includes(saveWords.en.stale))
        compare(rulesTexts(), pairOf(ruleWords.en, 1), "the saved rule has a group")
        check("frozen", "rulesGroup0")
        press("rulesDiscard")
        press("rulesSelection")
        press("rulesGroup2")
        type("rulesBits", "100")
        press("rulesRun")
        check("waiting", "rulesGroup2")
        verify(orbit.draftPending())
    }

    // R1839-2. After Return in the priority the keys go to something in view, which shows it, and change nothing.
    function test_RulesGV4_keys_data() { return test_RulesGV1_edit_data() }
    function test_RulesGV4_keys(row) {
        const language = row.tag.slice(0, 2), dark = row.tag.endsWith("dark"), ink = dark ? "#52bfe0" : "#0b6685"
        begin("T", "G", {language, darkTheme: dark})
        press("rulesSelection")
        type("rulesBits", "100")
        type("rulesPriority", "-1")
        const field = shown("rulesPriority"), seen = () => orbit.inView(win.activeFocusItem)
        const enterKey = () => { keyClick(Qt.Key_Return); settle(); verify(orbit.draftPending()) }
        const answer = () => { verify(orbit.draftAnswer("Duel b3 62 exclusive_group")); settle() }
        const resultSeen = () => orbit.inView(labels(item("rulesTrial")).find(line => line.text === trialWords[language].result))
        enterKey()
        const waiting = seen()
        answer()
        compare([win.width, win.height], [940, 600])
        const at = win.activeFocusItem, said = trialTexts("rank-answer-" + row.tag), marked = orbit.framePixels(at, ink)
        compare([seen(), resultSeen(), waiting], [true, true, true], "in view after the answer, with the start of the result, and before it")
        keyClick(Qt.Key_7)
        settle()
        compare([trialTexts(), field.text, item("rulesBits").text, hidden("rulesSave")], [said, "-1", "100", false], "a digit changes nothing")
        keyClick(Qt.Key_Tab)
        settle()
        verify(win.activeFocusItem !== at && orbit.inView(at) && marked > orbit.framePixels(at, ink), "focus mark")

        // Who has gone elsewhere meanwhile stays there.
        field.forceActiveFocus(Qt.TabFocusReason)
        enterKey()
        tabTo("signOut")
        answer()
        compare([item("signOut").activeFocus, resultSeen(), trialTexts(), orbit.drafts().length], [true, true, said, 2])
    }

    // R1839-6. Who has gone back to the priority during the trial still sees it when the answer comes, and changes nothing else.
    function test_RulesGV5_back_data() { return test_RulesGV1_edit_data() }
    function test_RulesGV5_back(row) {
        const language = row.tag.slice(0, 2), formOf = (...said) => rankOf(language, "1. Alpha", "on", "2. Beta", false, ...said)
        begin("T", "G", {language, darkTheme: row.tag.endsWith("dark")})
        press("rulesSelection")
        type("rulesBits", "100")
        type("rulesPriority", "-1")
        keyClick(Qt.Key_Return)
        settle()
        keyClick(Qt.Key_Backtab)
        settle()
        const field = shown("rulesPriority")
        compare([orbit.draftPending(), field.activeFocus, orbit.inView(field)], [true, true, true], "back in the priority during the trial")
        verify(orbit.draftAnswer("503 unavailable"))
        settle()
        compare([win.width, win.height, trialTexts("rank-back-" + row.tag)], [940, 600, formOf(trialWords[language][503])])
        compare([field.activeFocus, orbit.inView(field)], [true, true], "still there and in view after the answer")
        keyClick(Qt.Key_7)
        settle()
        compare([field.text, orbit.inView(field), trialTexts(), item("rulesBits").text], ["-17", true, formOf(), "100"])
        compare([chosenOf([...rankStops.slice(1), "rulesExclude2"]), hidden("rulesSave"), orbit.drafts()], [["rulesGroup1"], true, ["100 1. Alpha on"]])
    }

    // #1891: the list of the actions of one rule changed. Rows AV3 and AV4 are the brief's table.
    readonly property var listWords: ({
        en: {hint: "Edit amounts or change the list once. Triggers and conditions stay unchanged.", action: "Action ", time: "Time (H:MM:SS)", points: "Points",
             tools: [["Change to points", "Remove action", "Move up", "Move down"], ["Change to time", "Remove action", "Move up", "Move down"]], appends: ["Add time at end", "Add points at end"],
             blank: "Enter H:MM:SS or H:MM:SS.mmm.", after: "Time: -0.40 ms\nPoints: 1.20e+03 millionths of a point\nTime: +0:00:00.017",
             added: ["100", "1", "+0:00:00.017", "1:00:00.017", "+0.0012", "No", "1. Alpha", "Selected", "Time: Requested 0:00:00, Applied 0:00:00, Time limited by the cap: No",
                     "Action 1: This action adds nothing in this trial.", "Points: Requested +0.0012, Applied +0.0012",
                     "Time: Requested +0:00:00.017, Applied +0:00:00.017, Time limited by the cap: No", "2. Beta", "Off"],
             moved: ["100", "1", "0:00:00", "1:00:00", "+0.0012", "No", "1. Alpha", "Selected", "Points: Requested +0.0012, Applied +0.0012",
                     "Time: Requested 0:00:00, Applied 0:00:00, Time limited by the cap: No", "Action 2: This action adds nothing in this trial.", "2. Beta", "Off"]},
        de: {hint: "Bearbeiten Sie Beträge oder ändern Sie die Liste einmal. Auslöser und Bedingungen bleiben unverändert.", action: "Aktion ", time: "Zeit (H:MM:SS)", points: "Punkte",
             tools: [["In Punkte ändern", "Aktion entfernen", "Nach oben", "Nach unten"], ["In Zeit ändern", "Aktion entfernen", "Nach oben", "Nach unten"]], appends: ["Zeit am Ende hinzufügen", "Punkte am Ende hinzufügen"],
             blank: "H:MM:SS oder H:MM:SS.mmm eingeben.", after: "Zeit: -0.40 ms\nPunkte: 1.20e+03 Millionstel eines Punkts\nZeit: +0:00:00,017",
             added: ["100", "1", "+0:00:00,017", "1:00:00,017", "+0,0012", "Nein", "1. Alpha", "Ausgewählt", "Zeit: Angefordert 0:00:00, Angewendet 0:00:00, Zeit durch Höchstzeit begrenzt: Nein",
                     "Aktion 1: Diese Aktion schreibt in diesem Test nichts gut.", "Punkte: Angefordert +0,0012, Angewendet +0,0012",
                     "Zeit: Angefordert +0:00:00,017, Angewendet +0:00:00,017, Zeit durch Höchstzeit begrenzt: Nein", "2. Beta", "Aus"]}})
    // The draft of Alpha once its list has changed: how, the units now with what is wrong, then what is said of it.
    function listOf(language, how, units, ...said) {
        const words = listWords[language]
        return amountsOf(language, [words.hint, how, ...units.map((unit, i) => words[unit] ? words.action + (i + 1) + " · " + words[unit] : unit)], ...said)
    }
    // What the last button gave the focus to can be seen.
    function reached(name) {
        verify(shown(name).activeFocus && orbit.inView(item(name)), "in view with the focus: " + name)
        return item(name)
    }

    function test_RulesAV3_list_data() { return test_RulesGV1_edit_data() }
    function test_RulesAV3_list(row) {
        const language = row.tag.slice(0, 2), dark = row.tag.endsWith("dark"), other = dark ? "en" : "de", words = listWords[language], use = name => dark ? click(name) : press(name)
        const tools = [1, 2].map(i => ["Unit", "Remove", "Up", "Down"].map(name => "rulesAction" + name + i)), appends = ["rulesAppendTime", "rulesAppendPoints"], every = [...tools[0], ...tools[1], ...appends]
        begin("Pair", "G", {language, darkTheme: dark})
        use("rulesAmounts")
        compare(every.map(name => shown(name).enabled), [true, true, false, true, true, true, true, false, true, true])
        reached("rulesAmount1")
        compare(every.map(name => orbit.nameOf(item(name))), [...words.tools[0].map(tool => words.action + "1 · " + tool), ...words.tools[1].map(tool => words.action + "2 · " + tool), ...words.appends])
        compare(every.map(name => orbit.roleOf(item(name))), Array(10).fill(Accessible.Button))
        compare([trialTexts("list-open-" + row.tag), orbit.survey(win.contentItem).problems], [amountsOf(language, amountWords[language].two), ""])
        const usable = every.filter(name => item(name).enabled), order = ["rulesAmount1", ...usable.slice(0, 3), "rulesAmount2", ...usable.slice(3), "rulesDiscard", ...trialStops]
        compare(stops(), rulesStops.concat("rule1", "rule2", order))
        const ink = dark ? "#52bfe0" : "#0b6685", plain = usable.map(name => orbit.framePixels(item(name), ink))
        shown("rulesRun").forceActiveFocus(Qt.TabFocusReason)
        for (const name of order.slice(0, -1).reverse()) {
            keyClick(Qt.Key_Backtab)
            settle()
            reached(name)
            verify(!usable.includes(name) || orbit.framePixels(item(name), ink) > plain[usable.indexOf(name)], "focus mark: " + name)
        }

        // Another unit goes on in the blank amount, a removal in the Bits. The number is the old one.
        use("rulesActionUnit1")
        compare([reached("rulesAmount1").text, item("rulesAmount1").readOnly, item("rulesAmount2").readOnly, hidden(...every)], ["", false, true, true])
        compare(trialTexts("list-unit-" + row.tag), listOf(language, words.action + "1 · " + words.tools[0][0], ["points", "points"]))
        use("rulesDiscard")
        reached("rulesAmounts")
        use("rulesAmounts")
        use("rulesActionRemove1")
        reached("rulesBits")
        compare(trialTexts("list-removed-" + row.tag), listOf(language, words.action + "1 · " + words.tools[0][1], ["points"]))
        use("rulesDiscard")
        use("rulesAmounts")

        use("rulesAppendTime")
        const how = said => listWords[said].appends[0], units = ["time", "points", "time"]
        compare([reached("rulesAmount3").text, trialTexts("list-added-" + row.tag)], ["", listOf(language, how(language), units)])
        type("rulesBits", "100")
        use("rulesRun")
        const field = reached("rulesAmount3")
        compare([field.text, orbit.describe(field), orbit.drafts()], ["", words.blank, []])
        compare([trialTexts("list-blank-" + row.tag), orbit.survey(win.contentItem).problems], [listOf(language, how(language), [...units, words.blank]), ""])
        type("rulesAmount3", "0:00:00.017")
        if (dark) {
            use("rulesRun")
        } else {
            keyClick(Qt.Key_Return)
            settle()
            verify(reached("rulesBits").readOnly)
        }
        verify(orbit.draftAnswer("c1"))
        settle()
        if (!dark)
            reached("rulesRun")
        const formOf = said => listOf(said, how(said), units, saidOf(said, listWords[said].added), saveWords[said].save)
        for (const said of [other, language]) {
            choose(said, dark)
            compare([trialTexts(), field.text, shown("rulesSave").enabled], [formOf(said), "0:00:00.017", true])
        }
        let drawn = []
        for (let y = 0, flick = view(); !y || y < flick.contentHeight - 40; y += flick.height - 40) {
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            compare([orbit.survey(win.contentItem).problems, trialTexts(["list", row.tag, y].join("-")), flick.contentWidth <= flick.width + 0.5], ["", formOf(language), true])
            drawn = drawn.concat(orbit.survey(item("rulesTrial")).drawn)
        }
        compare(formOf(language).filter(text => !drawn.includes(text)), [], "every text was drawn")
        orbit.rules("hold")
        use("rulesSave")
        verify(orbit.ruleSaveAnswer("saved c1"))
        answerRules("c1")
        compare(rulesTexts("list-saved-" + row.tag), [...pairOf(ruleWords[language], 1).slice(0, -1), words.after])
        compare(trialTexts(), [...switchOf(language, "off"), saveWords[language].saved])
        compare([orbit.drafts(), orbit.ruleSaves()], [["100 1. Alpha on"], ["1. Alpha on from 0"]])
    }

    // A refused save keeps the moved list, and the warning names the place in it.
    function test_RulesAV4_refused() {
        begin("Pair", "G")
        press("rulesAmounts")
        press("rulesActionUp2")
        reached("rulesBits")
        type("rulesBits", "100")
        tryOrder("c8")
        const units = ["points", "time"]
        compare(trialTexts("list-moved-en-light"), listOf("en", "Action 2 · Move up", units, saidOf("en", listWords.en.moved), "Save"))
        orbit.rules("hold")
        press("rulesSave")
        verify(orbit.ruleSaveAnswer("author_grant rules.definitions[0].actions[1].delta"))
        answerRules("Pair")
        for (const [language, how] of [["de", "Aktion 2 · Nach oben"], ["en", "Action 2 · Move up"]]) {
            choose(language)
            compare(trialTexts("list-refused-" + language + "-light"), listOf(language, how, units, switchWords[language].refused))
            compare([amounts(), item("rulesBits").text, hidden("rulesSave"), orbit.survey(win.contentItem).problems], [[...amountWords[language].read].reverse(), "100", true, ""])
            verify(labels(item("rulesTrial")).slice(-2).every(line => orbit.look(line) === ""), "the whole warning is drawn")
        }
        press("rulesDiscard")
        reached("rulesAmounts")
        compare([trialTexts(), orbit.drafts(), orbit.ruleSaves()], [switchOf("en", "off"), ["100 1. Alpha on"], ["1. Alpha on from 0"]])
    }

    // #1901: one change of the triggers of one rule. Rows TV1 and TV2 are the brief's table.
    readonly property var triggerWords: ({
        en: {tool: "Edit triggers", hint: "Change one trigger at a time. Removing a trigger removes its conditions too. Keep at least one trigger.",
             tier: ["Trigger 1 · Subscription", "Subscription tier equal to “1000”", "Change to · Gift bundle", "Cheer · Not possible because of the condition · Subscription tier",
                    "Payment received · Not possible because of the condition · Subscription tier", "Remove trigger", "Move up", "Move down"],
             bits: ["Bits at least 100", "Subscription · Not possible because of the condition · Bits", "Gift bundle · Not possible because of the condition · Bits",
                    "Payment received · Not possible because of the condition · Bits", "Remove trigger", "Move up", "Move down"],
             appends: ["Add at end · Subscription", "Add at end · Gift bundle", "Add at end · Cheer", "Add at end · Payment received"],
             change: ["Trigger 1 · Subscription · Change to · Gift bundle", "Trigger 1 · Gift bundle", "Subscription tier equal to “1000”", "Trigger 2 · Cheer", "Bits at least 100"],
             up: ["Trigger 2 · Cheer · Move up → 1", "Trigger 1 · Cheer", "Bits at least 100", "Trigger 2 · Subscription", "Subscription tier equal to “1000”"],
             append: ["Add at end · Cheer", "Trigger 1 · Subscription", "Subscription tier equal to “1000”", "Trigger 2 · Cheer", "Bits at least 100", "Trigger 3 · Cheer"],
             schedule: ["Trigger 1 · Schedule", "This server does not receive this event yet. The trigger has no effect.", "Remove trigger", "Move up", "Move down", "Trigger 2 · Cheer"],
             remove: ["Trigger 1 · Schedule · Remove trigger", "Trigger 1 · Cheer", "Bits at least 100"],
             refused: ["You may use this credit yourself, but not put it into a rule.", "1. Alpha, Action 1"],
             pair: ["100", "1", "0:00:00", "1:00:00", "+0.0012", "No", "1. Alpha", "Selected", "Time: Requested 0:00:00, Applied 0:00:00, Time limited by the cap: No",
                    "Points: Requested +0.0012, Applied +0.0012", "2. Beta", "Off"]},
        de: {tool: "Auslöser bearbeiten", hint: "Ändern Sie jeweils einen Auslöser. Beim Entfernen entfallen auch seine Bedingungen. Mindestens ein Auslöser muss bleiben.",
             tier: ["Auslöser 1 · Abonnement", "Abostufe gleich „1000“", "Ändern in · Geschenkpaket", "Cheer · Nicht möglich wegen der Bedingung · Abostufe",
                    "Zahlung eingegangen · Nicht möglich wegen der Bedingung · Abostufe", "Auslöser entfernen", "Nach oben", "Nach unten"],
             bits: ["Bits mindestens 100", "Abonnement · Nicht möglich wegen der Bedingung · Bits", "Geschenkpaket · Nicht möglich wegen der Bedingung · Bits",
                    "Zahlung eingegangen · Nicht möglich wegen der Bedingung · Bits", "Auslöser entfernen", "Nach oben", "Nach unten"],
             appends: ["Am Ende hinzufügen · Abonnement", "Am Ende hinzufügen · Geschenkpaket", "Am Ende hinzufügen · Cheer", "Am Ende hinzufügen · Zahlung eingegangen"],
             change: ["Auslöser 1 · Abonnement · Ändern in · Geschenkpaket", "Auslöser 1 · Geschenkpaket", "Abostufe gleich „1000“", "Auslöser 2 · Cheer", "Bits mindestens 100"],
             up: ["Auslöser 2 · Cheer · Nach oben → 1", "Auslöser 1 · Cheer", "Bits mindestens 100", "Auslöser 2 · Abonnement", "Abostufe gleich „1000“"],
             append: ["Am Ende hinzufügen · Cheer", "Auslöser 1 · Abonnement", "Abostufe gleich „1000“", "Auslöser 2 · Cheer", "Bits mindestens 100", "Auslöser 3 · Cheer"],
             schedule: ["Auslöser 1 · Zeitplan", "Dieser Server empfängt dieses Ereignis noch nicht. Der Auslöser hat keine Wirkung.", "Auslöser entfernen", "Nach oben", "Nach unten", "Auslöser 2 · Cheer"],
             remove: ["Auslöser 1 · Zeitplan · Auslöser entfernen", "Auslöser 1 · Cheer", "Bits mindestens 100"],
             refused: ["Sie dürfen diese Gutschrift selbst verwenden, aber nicht in eine Regel aufnehmen.", "1. Alpha, Aktion 1"],
             pair: ["100", "1", "0:00:00", "1:00:00", "+0,0012", "Nein", "1. Alpha", "Ausgewählt", "Zeit: Angefordert 0:00:00, Angewendet 0:00:00, Zeit durch Höchstzeit begrenzt: Nein",
                    "Punkte: Angefordert +0,0012, Angewendet +0,0012", "2. Beta", "Aus"]}})
    // The draft of the triggers of Alpha with these lines, then what is said of it.
    function triggersOf(language, lines, ...said) {
        const [heading, name, state, intro, ...below] = draftOf(language, "1. Alpha", "on", ...said), words = triggerWords[language]
        return [heading, words.tool, name, state, intro, words.hint, ...lines, ...below]
    }
    // Opens the triggers with `use`, which goes to `name`. The hint is there with it.
    function openTriggers(use, name) {
        use("rulesTriggers")
        reached(name)
        compare(orbit.look(labels(item("rulesTrial")).find(line => line.text === triggerWords[orbit.languageModel().language].hint)), "", "the whole hint is drawn")
    }

    function test_RulesTV1_edit_data() { return test_RulesGV1_edit_data() }
    function test_RulesTV1_edit(row) {
        const language = row.tag.slice(0, 2), dark = row.tag.endsWith("dark"), other = dark ? "en" : "de", words = triggerWords[language], use = name => dark ? click(name) : press(name)
        const tools = ["Remove", "Up", "Down"], kinds = ["subscription", "gift_bundle", "cheer", "payment_received"], first = "rulesTriggerChange1gift_bundle"
        const every = [first, ...tools.map(tool => "rulesTrigger" + tool + 1), ...tools.map(tool => "rulesTrigger" + tool + 2), ...kinds.map(kind => "rulesTriggerAppend" + kind)]
        begin("Pair", "G", {language, darkTheme: dark})
        const open = shown("rulesTriggers"), one = words.tier[0] + " · ", two = words.append[3] + " · "
        compare([orbit.nameOf(open), orbit.roleOf(open), trialTexts()], [words.tool, Accessible.Button, switchOf(language, "off")])
        openTriggers(use, first)
        compare(every.map(name => shown(name).enabled), [true, true, false, true, true, true, false, true, true, true, true])
        compare(every.map(name => orbit.nameOf(item(name))), [one + words.tier[2], ...words.tier.slice(5).map(tool => one + tool), ...words.bits.slice(4).map(tool => two + tool), ...words.appends])
        compare(every.map(name => orbit.roleOf(item(name))), Array(11).fill(Accessible.Button))
        compare(kinds.map(kind => "rulesTriggerChange2" + kind).concat("rulesTriggerChange1cheer", "rulesTriggerChange1payment_received").filter(name => !hidden(name)), [], "no button that would do nothing")
        compare([trialTexts("trigger-open-" + row.tag), orbit.survey(win.contentItem).problems, shown("rulesRun").enabled],
                [triggersOf(language, [...words.tier, two.slice(0, -3), ...words.bits, ...words.appends]), "", false])
        const usable = every.filter(name => item(name).enabled), order = [...usable, "rulesDiscard", "rulesBits"]
        compare(stops(), rulesStops.concat("rule1", "rule2", order))
        const ink = dark ? "#52bfe0" : "#0b6685", plain = usable.map(name => orbit.framePixels(item(name), ink))
        shown("rulesBits").forceActiveFocus(Qt.TabFocusReason)
        for (const name of order.slice(0, -1).reverse()) {
            keyClick(Qt.Key_Backtab)
            settle()
            reached(name)
            verify(!usable.includes(name) || orbit.framePixels(item(name), ink) > plain[usable.indexOf(name)], "focus mark: " + name)
        }

        // One change gives way to what was done, goes on in the Bits, and is gone with the draft.
        for (const [name, how] of [[first, "change"], ["rulesTriggerUp2", "up"]]) {
            use(name)
            reached("rulesBits")
            compare([trialTexts("trigger-" + how + "-" + row.tag), hidden(...every), orbit.survey(win.contentItem).problems], [triggersOf(language, words[how]), true, ""])
            use("rulesDiscard")
            reached("rulesTriggers")
            openTriggers(use, first)
        }
        use("rulesTriggerAppendcheer")
        reached("rulesBits")
        compare(trialTexts("trigger-append-" + row.tag), triggersOf(language, words.append))
        type("rulesBits", "100")
        use("rulesRun")
        compare([orbit.draftPending(), item("rulesBits").readOnly, item("rulesDiscard").enabled, item("rulesRun").enabled], [true, true, false, false])
        verify(orbit.draftAnswer("d1"))
        settle()
        const formOf = said => triggersOf(said, triggerWords[said].append, saidOf(said, triggerWords[said].pair), saveWords[said].save)
        for (const said of [other, language]) {
            choose(said, dark)
            compare([trialTexts("trigger-tried-" + row.tag + "-" + said), item("rulesBits").text, shown("rulesSave").enabled], [formOf(said), "100", true])
        }
        let drawn = []
        for (let y = 0, flick = view(); !y || y < flick.contentHeight - 40; y += flick.height - 40) {
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            compare([orbit.survey(win.contentItem).problems, trialTexts(["trigger", row.tag, y].join("-")), flick.contentWidth <= flick.width + 0.5], ["", formOf(language), true])
            drawn = drawn.concat(orbit.survey(item("rulesTrial")).drawn)
        }
        compare(formOf(language).filter(text => !drawn.includes(text)), [], "every text was drawn")
        orbit.rules("hold")
        use("rulesSave")
        verify(orbit.ruleSaveAnswer("saved d1") && orbit.rulesPending())
        answerRules("d1")
        const names = ruleWords[language]
        compare(rulesTexts("trigger-saved-" + row.tag), pairOf(Object.assign({}, names, {when: [...names.when, names.when[4], "Cheer"]}), 1))
        compare(trialTexts(), [...switchOf(language, "off"), saveWords[language].saved])
        compare([orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [[], ["100 1. Alpha on"], ["1. Alpha on from 0"]])
    }

    // An event that this server does not receive can only go. A refused save keeps the change.
    function test_RulesTV2_unavailable() {
        begin("Schedule", "G")
        openTriggers(press, "rulesTriggerRemove1")
        for (const language of ["de", "en"]) {
            const words = triggerWords[language]
            choose(language)
            compare([trialTexts("trigger-schedule-" + language), orbit.survey(win.contentItem).problems], [triggersOf(language, [...words.schedule, ...words.bits, ...words.appends]), ""])
        }
        verify(hidden("rulesTriggerChange1subscription", "rulesTriggerChange1gift_bundle", "rulesTriggerChange1cheer", "rulesTriggerChange1payment_received"))
        press("rulesTriggerRemove1")
        reached("rulesBits")
        type("rulesBits", "100")
        compare(trialTexts(), triggersOf("en", triggerWords.en.remove))
        tryOrder("df")
        compare(trialTexts("trigger-hit-en"), triggersOf("en", triggerWords.en.remove, saidOf("en", ["100", "1", "+0:01:00", "1:01:00", "0", "No", "1. Alpha", "Selected", trialWords.en.minute]), "Save"))
        orbit.rules("hold")
        press("rulesSave")
        verify(orbit.ruleSaveAnswer("author_grant rules.definitions[0].actions[0].delta") && orbit.rulesPending())
        answerRules("Schedule")
        for (const language of ["de", "en"]) {
            choose(language)
            compare(trialTexts("trigger-refused-" + language), triggersOf(language, triggerWords[language].remove, triggerWords[language].refused))
            compare([item("rulesBits").text, hidden("rulesSave"), orbit.survey(win.contentItem).problems], ["100", true, ""])
            verify(labels(item("rulesTrial")).slice(-2).every(line => orbit.look(line) === ""), "the whole warning is drawn")
        }
        press("rulesDiscard")
        reached("rulesTriggers")
        compare([trialTexts(), orbit.drafts(), orbit.ruleSaves()], [switchOf("en", "off"), ["100 1. Alpha on"], ["1. Alpha on from 0"]])

        cleanup()
        begin("One cheer", "G")
        openTriggers(press, "rulesTriggerAppendsubscription")
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        compare(["rulesTriggerRemove1", "rulesTriggerUp1", "rulesTriggerDown1", "rulesRun"].map(name => shown(name).enabled), Array(4).fill(false))
        compare([trialTexts("trigger-last-en"), orbit.tries(), orbit.drafts()], [triggersOf("en", ["Trigger 1 · Cheer", ...triggerWords.en.bits, ...triggerWords.en.appends]), [], []])
    }

    // R1901-1. What has the focus after opening is in view also below a condition taller than the window.
    function test_RulesTV3_tall() {
        begin("Thirty", "G")
        compare([win.width, win.height], [940, 600])
        for (const [language, all] of [["en", "All"], ["de", "Alle"]]) {
            const words = triggerWords[language], change = words.tier[2].split(" · ")[0]
            choose(language)
            press("rulesTriggers")
            verify(shown("rulesTriggerRemove1").activeFocus, "the first command has the focus")
            verify(orbit.inView(item("rulesTriggerRemove1")), "and is wholly in view")
            const condition = ["1 " + all].concat(Array.from({length: 30}, (_, i) => "1." + (i + 1) + " " + words.bits[0]))
            const changes = words.appends.slice(1).map(text => change + " · " + text.split(" · ")[1])
            compare(trialTexts("trigger-tall-" + language), triggersOf(language, [words.remove[1], ...condition, ...words.bits.slice(1),
                    words.up[3], ...changes, ...words.bits.slice(4), ...words.appends]))
            compare([orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [[], [], []])
            press("rulesDiscard")
        }
    }

    // R1901-5. Where the first command and the hint just fit together, there is less room below.
    function test_RulesTV4_hint() {
        begin("Thirty", "G")
        press("rulesTriggers")
        const first = item("rulesTriggerRemove1"), hint = labels(item("rulesTrial")).find(line => line.text === triggerWords.en.hint), span = upper(first) + first.height - upper(hint)
        openTriggers(name => { press("rulesDiscard"); win.height += span + 8 - view().height; settle(); press(name) }, first.objectName)
        compare([view().height - span, orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [8, [], [], []])
    }

    // #1911: one condition of one rule added or changed. Rows FV1 and FV2 are the brief's table.
    readonly property var conditionWords: ({
        en: {tool: "Edit conditions", hint: "Change one condition at a time. When you add a second condition to the first, both must be met.", common: ["Required for every event", "None"],
             trigger: "Trigger ", add: "Add condition", change: "Change condition", all: "All", fields: ["Field", "Bits", "Paused", "Display name", "Person", "Arrival time", "Original amount"], value: "Value",
             remove: "Remove condition", readonly: "You cannot edit this condition here yet.", count: "Enter 0 to 18446744073709551615 using digits only, without leading zeros.",
             payment: "Payment received", status: "1.1 Payment status equal to Confirmed", named: "1.2 Display name equal to “", empty: "Empty text",
             nameHint: "Capital letters and spaces count. With a tip, anyone can enter any name. An event without a name never meets this condition.",
             person: "1 Equal to (Provider “twitch”, Source account “42”, Person ID “7”)", ids: ["Source account", "Person ID"], provider: "Provider: Twitch",
             personHint: "Enter the numeric IDs of your Twitch channel and of the person. This program does not show them. Anonymous gifts and Bits never meet this condition.",
             refused: ["Invalid value.", "1. Alpha, Trigger 1, Condition 1, Person ID"], arrived: "Arrival time at least", tipped: "Original amount at least ",
             arrival: ["Enter YYYY-MM-DD and HH:MM, optionally with :SS or :SS.mmm.", "Date", "Time", "Enter a valid date from 1970 to 9999 and a local time.", "31 March 2024, 03:30 (UTC+2)"],
             tip: ["Use up to 256 digits, a decimal point and no thousands separators. A tip in another currency can meet this condition only if the rates available for that tip cover both currencies.",
                   "Amount", "Currency", "Enter a number such as 12.50 without thousands separators."],
             orders: ["Comparison", "equal to", "not equal to", "less than", "at most", "greater than", "at least"], least: "Bits at least ", most: "Bits at most 500",
             hit: ["100", "1", "+0:01:00", "1:01:00", "0", "No", "1. Alpha", "Selected", "Time: Requested +0:01:00, Applied +0:01:00, Time limited by the cap: No"]},
        de: {tool: "Bedingungen bearbeiten", hint: "Ändern Sie jeweils eine Bedingung. Wenn Sie zu einer einzelnen Bedingung eine zweite hinzufügen, müssen beide erfüllt sein.",
             common: ["Für jedes Ereignis erforderlich", "Keine"], trigger: "Auslöser ", add: "Bedingung hinzufügen", change: "Bedingung ändern", all: "Alle", fields: ["Feld", "Bits", "Pausiert", "Anzeigename", "Person", "Eingangszeit", "Ursprungsbetrag"], value: "Wert",
             remove: "Bedingung entfernen", readonly: "Diese Bedingung können Sie hier noch nicht bearbeiten.", count: "Geben Sie 0 bis 18446744073709551615 ein. Verwenden Sie nur Ziffern ohne führende Nullen.",
             payment: "Zahlung eingegangen", status: "1.1 Zahlungsstatus gleich Bestätigt", named: "1.2 Anzeigename gleich „", empty: "Leerer Text",
             nameHint: "Groß- und Kleinschreibung und Leerzeichen zählen. Bei einem Tip kann jeder einen beliebigen Namen angeben. Ein Ereignis ohne Namen erfüllt diese Bedingung nie.",
             person: "1 Gleich (Anbieter „twitch“, Quellkonto „42“, Personenkennung „7“)", ids: ["Quellkonto", "Personenkennung"], provider: "Anbieter: Twitch",
             personHint: "Geben Sie die numerischen IDs Ihres Twitch-Kanals und der Person ein. Dieses Programm zeigt sie nicht an. Anonyme Geschenkabos und Bits erfüllen diese Bedingung nie.",
             refused: ["Ungültiger Wert.", "1. Alpha, Auslöser 1, Bedingung 1, Personenkennung"], arrived: "Eingangszeit mindestens", tipped: "Ursprungsbetrag mindestens ",
             arrival: ["JJJJ-MM-TT und HH:MM eingeben, wahlweise mit :SS oder :SS.mmm.", "Datum", "Zeit", "Geben Sie ein gültiges Datum von 1970 bis 9999 und die Ortszeit ein.", "31. März 2024, 03:30 (UTC+2)"],
             tip: ["Verwenden Sie bis zu 256 Ziffern, ein Dezimalkomma und keine Tausendertrennzeichen. Ein Tip in einer anderen Währung kann diese Bedingung nur erfüllen, wenn die für diesen Tip verfügbaren Kurse beide Währungen abdecken.",
                   "Betrag", "Währung", "Geben Sie eine Zahl wie 12,50 ohne Tausendertrennzeichen ein."],
             orders: ["Vergleich", "gleich", "ungleich", "kleiner als", "höchstens", "größer als", "mindestens"], least: "Bits mindestens ", most: "Bits höchstens 500",
             hit: ["100", "1", "+0:01:00", "1:01:00", "0", "Nein", "1. Alpha", "Ausgewählt", "Zeit: Angefordert +0:01:00, Angewendet +0:01:00, Zeit durch Höchstzeit begrenzt: Nein"]}})
    // The draft of the conditions of Alpha: what is done, these lines about the triggers, the form, then what is said of it.
    function conditionsOf(language, how, lines, form, ...said) {
        const [heading, name, state, intro, ...below] = draftOf(language, "1. Alpha", "on", ...said), words = conditionWords[language]
        return [heading, words.tool, name, state, intro, words.hint, words.trigger + "1 · Cheer · " + how, ...words.common, words.trigger + "1 · Cheer", ...lines, ...form, ...below]
    }
    // The accessible names of these, without the place of the condition in the first trigger that they are for.
    function namedOf(language, path, names) {
        const place = conditionWords[language].trigger + "1 · Cheer · " + path + " · "
        return names.map(name => {
            verify(orbit.nameOf(shown(name)).startsWith(place), "its place: " + name)
            return orbit.nameOf(item(name)).slice(place.length)
        })
    }
    // Scrolls to the line of the trial with this text, which is then drawn as a whole.
    function drawn(text) {
        const line = labels(item("rulesTrial")).find(one => one.text === text), flick = view()
        verify(!!line, "the line is there")
        flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, line.mapToItem(flick.contentItem, 0, 0).y - 24))
        settle()
        compare(orbit.look(line), "")
    }

    function test_RulesFV1_range_data() { return test_RulesGV1_edit_data() }
    function test_RulesFV1_range(row) {
        const language = row.tag.slice(0, 2), dark = row.tag.endsWith("dark"), other = dark ? "en" : "de", words = conditionWords[language], use = name => dark ? click(name) : press(name)
        const fields = [0, 1, 2, 3, 4].map(i => "rulesConditionField" + i), orders = [0, 1, 2, 3, 4, 5].map(i => "rulesConditionComparison" + i), entries = [...fields, ...orders, "rulesConditionValue"]
        begin("One cheer", "G", {language, darkTheme: dark})
        const open = shown("rulesConditions")
        compare([orbit.nameOf(open), orbit.roleOf(open), trialTexts()], [words.tool, Accessible.Button, switchOf(language, "off")])
        use("rulesConditions")
        reached("rulesConditionAdd0")
        compare(orbit.look(labels(item("rulesTrial")).find(line => line.text === words.hint)), "", "the whole hint is drawn")
        compare([orbit.nameOf(item("rulesConditionAdd0")), orbit.survey(win.contentItem).problems, shown("rulesRun").enabled], [words.common[0] + " · " + words.add, "", false])
        compare(namedOf(language, "1", ["rulesConditionChange1-1", "rulesConditionAdd1-1"]), [words.change, words.add])
        use("rulesConditionAdd1-1")
        reached(fields[0])
        const how = said => "1.2 · " + conditionWords[said].add
        compare(trialTexts("condition-blank-" + row.tag), conditionsOf(language, how(language), ["1 " + words.least + 100], words.fields.slice(0, 6)))
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        compare([orbit.drafts(), orbit.tries(), item("rulesRun").enabled], [[], [], false])

        use(fields[0])
        use(orders[3])
        type("rulesConditionValue", "500")
        const lines = said => ["1 " + conditionWords[said].all, "1.1 " + conditionWords[said].least + 100, "1.2 " + conditionWords[said].most]
        const formOf = (said, ...outcome) => conditionsOf(said, how(said), lines(said), [...conditionWords[said].fields.slice(0, 6), ...conditionWords[said].orders, conditionWords[said].value], ...outcome)
        compare([trialTexts("condition-full-" + row.tag), orbit.survey(win.contentItem).problems], [formOf(language), ""])
        compare(namedOf(language, "1.2", entries), [...words.fields.slice(1, 6).map(name => words.fields[0] + " · " + name), ...words.orders.slice(1).map(name => words.orders[0] + " · " + name), words.value])
        compare([entries.map(name => orbit.roleOf(item(name))), chosenOf(entries.slice(0, -1))], [[...Array(11).fill(Accessible.RadioButton), Accessible.EditableText], [fields[0], orders[3]]])
        const order = [...entries, "rulesDiscard", ...trialStops], ink = dark ? "#52bfe0" : "#0b6685"
        compare(stops(), rulesStops.concat("rule1", order))
        const plain = entries.map(name => orbit.framePixels(item(name), ink))
        shown("rulesRun").forceActiveFocus(Qt.TabFocusReason)
        for (const name of order.slice(0, -1).reverse()) {
            keyClick(Qt.Key_Backtab)
            settle()
            reached(name)
            compare([orbit.survey(win.contentItem).problems, view().contentWidth <= view().width + 0.5], ["", true])
            verify(!entries.includes(name) || orbit.framePixels(item(name), ink) > plain[entries.indexOf(name)], "focus mark: " + name)
        }
        if (dark) {
            click("rulesRun")
        } else {
            type("rulesConditionValue", "500")
            keyClick(Qt.Key_Return)
            settle()
            reached("rulesBits")
        }
        compare([orbit.draftPending(), item("rulesBits").readOnly, ...["rulesDiscard", "rulesRun", ...fields, ...orders].map(name => item(name).enabled), item("rulesConditionValue").readOnly], [true, true, ...Array(13).fill(false), true])
        compare([chosenOf(entries.slice(0, -1)), trialTexts("condition-running-" + row.tag)], [[fields[0], orders[3]], formOf(language, switchWords[language].running)])
        verify(orbit.draftAnswer("e2"))
        settle()
        for (const said of [other, language]) {
            choose(said, dark)
            compare([trialTexts("condition-tried-" + row.tag + "-" + said), item("rulesConditionValue").text, shown("rulesSave").enabled],
                    [formOf(said, outcomeOf(trialWords[said], conditionWords[said].hit).slice(5), saveWords[said].save), "500", true])
        }
        orbit.rules("hold")
        use("rulesSave")
        compare([orbit.ruleSaves(), item("rulesDiscard").enabled, item("rulesConditionValue").readOnly], [["1. Alpha on from 0"], false, true])
        verify(orbit.ruleSaveAnswer("saved e2") && orbit.rulesPending())
        answerRules("e2")
        const names = ruleWords[language]
        compare(rulesTexts("condition-saved-" + row.tag), rulesOf(names, ["Alpha"], 1, plainOf(names, "One minute per qualifying event", [names.when[0], "Cheer", names.when[2], ...lines(language)])))
        compare(trialTexts(), [...switchOf(language, "off"), saveWords[language].saved])
        compare([orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [[], ["100 1. Alpha on"], ["1. Alpha on from 0"]])
    }

    // The last of thirty conditions is reached, changed and given back by keyboard.
    function test_RulesFV2_last() {
        begin("Thirty", "G")
        compare([win.width, win.height], [940, 600])
        for (const language of ["en", "de"]) {
            const words = conditionWords[language], all = last => ["1 " + words.all, ...Array.from({length: 30}, (_, i) => "1." + (i + 1) + " " + words.least + (i < 29 ? 100 : last))]
            const thirty = () => trialTexts().filter(text => /^1(\.\d+)? /.test(text))
            choose(language)
            press("rulesConditions")
            reached("rulesConditionAdd0")
            compare(thirty(), all(100))
            tabTo("rulesConditionChange1-1.30")
            settle()
            reached("rulesConditionChange1-1.30")
            compare(namedOf(language, "1.30", ["rulesConditionChange1-1.30"]), [words.change])
            keyClick(Qt.Key_Space)
            settle()
            compare(reached("rulesConditionValue").text, "100")
            type("rulesConditionValue", "101")
            compare([thirty(), orbit.survey(win.contentItem).problems], [all(101), ""])
            verify(orbit.capture("trial-condition-thirty-" + language), "picture")
            press("rulesDiscard")
            reached("rulesConditions")
            press("rulesConditions")
            compare(thirty(), all(100))
            press("rulesDiscard")
        }
        compare([orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [[], [], []])
    }

    // #1912: the only condition of the cheer removed by keyboard. A refused save keeps the removal.
    function test_RulesFV3_remove() {
        const tools = ["Change", "Add", "Remove"].map(name => "rulesCondition" + name + "1-1"), old = said => "1 " + conditionWords[said].least + 100
        // What goes stands under what is done, with its old place. None is left.
        const formOf = (said, ...outcome) => {
            const words = conditionWords[said], all = conditionsOf(said, "1 · " + words.remove, [words.common[1]], [], ...outcome)
            all.splice(7, 0, old(said))
            return all
        }
        const move = (key, name) => { keyClick(key); settle(); return reached(name) }
        begin("One cheer", "G")
        press("rulesConditions")
        reached("rulesConditionAdd0")
        tools.forEach(name => move(Qt.Key_Tab, name))
        for (const look of ["en-light", "de-dark"]) {
            const language = look.slice(0, 2), dark = look.endsWith("dark"), words = conditionWords[language], ink = dark ? "#52bfe0" : "#0b6685"
            choose(language, dark)
            const tool = reached(tools[2]), marked = orbit.framePixels(tool, ink)
            compare([tool.text, orbit.nameOf(tool), orbit.roleOf(tool)], [words.remove, words.trigger + "1 · Cheer · 1 · " + words.remove, Accessible.Button])
            compare([orbit.look(labels(tool)[0]), orbit.survey(win.contentItem).problems, view().contentWidth <= view().width + 0.5], ["", "", true])
            verify(trialTexts("condition-remove-" + look).includes(old(language)))
            move(Qt.Key_Backtab, tools[1])
            verify(marked > orbit.framePixels(tool, ink), "focus mark")
            move(Qt.Key_Tab, tools[2])
        }
        choose("en")
        move(Qt.Key_Space, "rulesBits")
        compare([trialTexts("condition-removed"), hidden(...tools), orbit.survey(win.contentItem).problems], [formOf("en"), true, ""])
        type("rulesBits", "100")
        move(Qt.Key_Return, "rulesBits")
        compare([orbit.draftPending(), item("rulesBits").readOnly, item("rulesDiscard").enabled, item("rulesRun").enabled], [true, true, false, false])
        verify(orbit.draftAnswer("f6"))
        settle()
        compare(trialTexts("condition-removed-tried"), formOf("en", saidOf("en", conditionWords.en.hit), saveWords.en.save))
        orbit.rules("hold")
        press("rulesSave")
        compare([orbit.ruleSaves(), item("rulesDiscard").enabled, item("rulesBits").readOnly], [["1. Alpha on from 0"], false, true])
        verify(orbit.ruleSaveAnswer("author_grant rules.definitions[0].actions[0].delta") && orbit.rulesPending())
        answerRules("One cheer")
        for (const look of ["de-dark", "en-light"]) {
            const language = look.slice(0, 2)
            choose(language, look.endsWith("dark"))
            compare(trialTexts("condition-removed-refused-" + look), formOf(language, triggerWords[language].refused))
            compare([item("rulesBits").text, hidden("rulesSave"), orbit.survey(win.contentItem).problems], ["100", true, ""])
            verify(labels(item("rulesTrial")).slice(-2).every(line => orbit.look(line) === ""), "the whole warning is drawn")
        }
        press("rulesDiscard")
        reached("rulesConditions")
        press("rulesConditions")
        verify(trialTexts().includes(old("en")) && !hidden(tools[2]), "the condition is back")
        press("rulesDiscard")
        reached("rulesConditions")
        compare([trialTexts(), orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [switchOf("en", "off"), [], ["100 1. Alpha on"], ["1. Alpha on from 0"]])
    }

    // R1911-4. A press that arrives once the draft is of other settings does nothing.
    function test_RulesFV4_late() {
        begin("One cheer", "G")
        press("rulesConditions")
        const tool = reached("rulesConditionAdd0")
        verify(tool.enabled)
        holdRules()
        answerRules("Pair")
        const focused = win.activeFocusItem, said = trialTexts()
        verify(!tool.enabled && said.includes(saveWords.en.stale) && hidden("rulesConditionField0"), "frozen without a form")
        failOnWarning(/.?/)
        tool.clicked()
        settle()
        compare([win.activeFocusItem === focused, trialTexts(), hidden("rulesConditionField0")], [true, said, true])
        compare([orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [[], [], []])
    }

    // #1955: a name beside a condition that can only be read, the same by keyboard and by mouse.
    function test_RulesFV5_name_data() { return test_RulesGV1_edit_data() }
    function test_RulesFV5_name(row) {
        const language = row.tag.slice(0, 2), dark = row.tag.endsWith("dark"), other = dark ? "en" : "de", words = conditionWords[language], use = name => dark ? click(name) : press(name)
        const own = ownText + "x".repeat(96), text = "rulesConditionText0"
        const formOf = (said, ...outcome) => {
            const now = conditionWords[said], second = now.trigger + "2 · " + now.payment
            const all = conditionsOf(said, "", ["1 " + now.least + 100, second, "1 " + now.all, now.status, now.named + own + (said === "en" ? "”" : "“")],
                    [now.fields[0], now.fields[3], ...now.fields.slice(5), ...now.orders.slice(0, 3), now.nameHint, now.value, now.empty], ...outcome)
            all[6] = second + " · 1.2 · " + now.add
            return all
        }
        begin("Tips", "G", {language, darkTheme: dark})
        use("rulesConditions")
        reached("rulesConditionAdd0")
        drawn(words.readonly)
        use("rulesConditionChange1-1")
        type("rulesConditionValue", "01")
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        drawn(words.count)
        compare([orbit.drafts(), item("rulesRun").enabled], [[], false])
        use("rulesDiscard")
        reached("rulesConditions")

        use("rulesConditions")
        use("rulesConditionAdd2-1")
        reached("rulesConditionField0")
        use("rulesConditionField0")
        use("rulesConditionComparison0")
        type(text, own)
        type("rulesBits", "100")
        compare([trialTexts("condition-name-" + row.tag), item(text).text, orbit.survey(win.contentItem).problems], [formOf(language), own, ""])
        drawn(words.nameHint)
        drawn(words.named + own + (dark ? "“" : "”"))
        const area = shown(text), at = words.trigger + "2 · " + words.payment + " · 1.2 · " + words.value
        compare([area, item("rulesConditionEmpty0")].map(one => [orbit.nameOf(one), orbit.roleOf(one)]), [[at, Accessible.EditableText], [at + " · " + words.empty, Accessible.RadioButton]])
        shown("rulesBits").forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Return)
        settle()
        compare([orbit.draftPending(), area.readOnly, ...["rulesConditionField0", "rulesConditionEmpty0", "rulesDiscard"].map(name => item(name).enabled)], [true, true, false, false, false])
        verify(orbit.draftAnswer("a5"))
        settle()
        for (const said of [other, language]) {
            choose(said, dark)
            compare([trialTexts("condition-name-tried-" + row.tag + "-" + said), area.text, orbit.survey(win.contentItem).problems],
                    [formOf(said, saidOf(said, conditionWords[said].hit), saveWords[said].save), own, ""])
        }
        use("rulesDiscard")
        reached("rulesConditions")
        compare([orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [[], ["100 1. Alpha on"], []])

        // R1955-1: an edit of a saved name keeps every other character, and a paste its own.
        begin("Exact name", "G", {language, darkTheme: dark})
        use("rulesConditions")
        use("rulesConditionChange1-1")
        const name = reached(text), opened = name.text, held = () => orbit.rulesSetup().draft.conditions.form.texts[0].text
        compare(held(), "A\r\nB\u00a0c")
        name.cursorPosition = name.length
        keyClick("d")
        settle()
        compare(held(), "A\r\nB\u00a0cd")
        orbit.setClipboard("\r\ne\u00a0f")
        keyClick(Qt.Key_V, Qt.ControlModifier)
        settle()
        compare([held(), opened, name.text], ["A\r\nB\u00a0cd\r\ne\u00a0f", "A\r\nB\u00a0c", "A\r\nB\u00a0cd\r\ne\u00a0f"])
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        compare(orbit.sentText(), "A\r\nB\u00a0cd\r\ne\u00a0f")
    }

    // A person in place of the Bits by keyboard. A refused save keeps what was entered.
    function test_RulesFV6_person() {
        const ids = ["rulesConditionText0", "rulesConditionText1"], move = (key, name) => { keyClick(key); settle(); return reached(name) }
        const formOf = (said, ...outcome) => {
            const now = conditionWords[said]
            return conditionsOf(said, "1 · " + now.change, [now.person], [...now.fields.slice(0, 6), ...now.orders.slice(0, 3), now.personHint, now.provider, ...now.ids], ...outcome)
        }
        begin("One cheer", "G")
        press("rulesConditions")
        reached("rulesConditionAdd0")
        press("rulesConditionChange1-1")
        reached("rulesConditionValue")
        press("rulesConditionField3")
        press("rulesConditionComparison0")
        type(ids[0], "42")
        orbit.setByTool(shown(ids[1]), "7")
        const form = orbit.rulesSetup().draft.conditions.form
        compare([form.texts[1].text, form.done], ["7", true])
        settle()
        for (const look of ["de-dark", "en-light"]) {
            const language = look.slice(0, 2), ink = look.endsWith("dark") ? "#52bfe0" : "#0b6685"
            choose(language, look.endsWith("dark"))
            compare([trialTexts("condition-person-" + look), ...ids.map(name => item(name).text), orbit.survey(win.contentItem).problems, view().contentWidth <= view().width + 0.5], [formOf(language), "42", "7", "", true])
            compare([namedOf(language, "1", ids), ids.map(name => orbit.roleOf(item(name)))], [conditionWords[language].ids, Array(2).fill(Accessible.EditableText)])
            drawn(conditionWords[language].personHint)
            shown("rulesConditionComparison1").forceActiveFocus(Qt.TabFocusReason)
            const plain = orbit.framePixels(item(ids[0]), ink)
            verify(orbit.framePixels(move(Qt.Key_Tab, ids[0]), ink) > plain, "focus mark")
            move(Qt.Key_Tab, ids[1])
            move(Qt.Key_Tab, "rulesDiscard")
            move(Qt.Key_Backtab, ids[1])
            move(Qt.Key_Backtab, ids[0])
            move(Qt.Key_Backtab, "rulesConditionComparison1")
        }
        type("rulesBits", "100")
        move(Qt.Key_Return, "rulesBits")
        compare([orbit.draftPending(), ...ids.map(name => item(name).readOnly), item("rulesDiscard").enabled], [true, true, true, false])
        verify(orbit.draftAnswer("a6"))
        settle()
        compare([trialTexts("condition-person-tried"), ...ids.map(name => item(name).text)], [formOf("en", trialWords.en.missing_fact, saveWords.en.save), "42", "7"])
        orbit.rules("hold")
        press("rulesSave")
        compare([orbit.ruleSaves(), ...ids.map(name => item(name).readOnly), item("rulesDiscard").enabled], [["1. Alpha on from 0"], true, true, false])
        verify(orbit.ruleSaveAnswer("invalid_value rules.definitions[0].triggers[0].condition[0].actor.actor_id") && orbit.rulesPending())
        answerRules("One cheer")
        for (const look of ["de-dark", "en-light"]) {
            const language = look.slice(0, 2)
            choose(language, look.endsWith("dark"))
            compare([trialTexts("condition-person-refused-" + look), orbit.survey(win.contentItem).problems], [formOf(language, conditionWords[language].refused), ""])
            compare([...ids, "rulesBits"].map(name => item(name).text).concat(hidden("rulesSave")), ["42", "7", "100", true])
        }
        press("rulesDiscard")
        reached("rulesConditions")
        press("rulesConditions")
        verify(trialTexts().includes("1 " + conditionWords.en.least + 100), "the condition is back")
        press("rulesDiscard")
        compare([trialTexts(), orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [switchOf("en", "off"), [], ["100 1. Alpha on"], ["1. Alpha on from 0"]])
    }

    // #1956: the arrival or the amount of a tip as line `at` of the form, with both inputs after their hint and what they say.
    readonly property var pairInputs: ["rulesConditionText0", "rulesConditionText1"]
    function inputsOf(language, names, ...entries) {
        const words = conditionWords[language]
        return [words.fields[0], ...names.map(i => words.fields[i]), ...words.orders, ...entries]
    }
    // Both inputs of the form by keyboard, forwards and backwards, each with its name, its role and its focus mark.
    function checkPair(language, dark, place, names) {
        const [first, second] = pairInputs, ink = dark ? "#52bfe0" : "#0b6685", order = ["rulesConditionComparison5", first, second, "rulesDiscard"]
        const move = (key, name) => { keyClick(key); settle(); return reached(name) }
        compare(pairInputs.map(name => [orbit.nameOf(shown(name)), orbit.roleOf(item(name))]), names.map(name => [place + name, Accessible.EditableText]))
        compare([orbit.survey(win.contentItem).problems, view().contentWidth <= view().width + 0.5], ["", true])
        shown(order[0]).forceActiveFocus(Qt.TabFocusReason)
        const plain = pairInputs.map(name => orbit.framePixels(item(name), ink))
        order.slice(1).forEach(name => move(Qt.Key_Tab, name))
        for (const i of [1, 0])
            verify(orbit.framePixels(move(Qt.Key_Backtab, pairInputs[i]), ink) > plain[i], "focus mark")
        move(Qt.Key_Backtab, order[0])
    }

    // An arrival in place of the Bits by keyboard. The clock change moves it, but not what was typed.
    function test_RulesFV7_arrival() {
        const at = said => conditionWords[said].change, bits = said => "1 " + conditionWords[said].least + 100, [date, clock] = pairInputs
        const formOf = (said, line, below, ...outcome) => {
            const now = conditionWords[said], [hint, day, time] = now.arrival
            return conditionsOf(said, "1 · " + at(said), [line], inputsOf(said, [1, 2, 3, 4, 5], hint, day, time, ...below), ...outcome)
        }
        const right = said => "1 " + conditionWords[said].arrived + " 2024-03-31 01:30:00.000 UTC"
        begin("One cheer", "G")
        orbit.timeZone(true)
        press("rulesConditions")
        press("rulesConditionChange1-1")
        reached("rulesConditionValue")
        compare(trialTexts(), conditionsOf("en", "1 · " + at("en"), [bits("en")], inputsOf("en", [1, 2, 3, 4, 5], conditionWords.en.value)))
        press("rulesConditionField4")
        press("rulesConditionComparison5")
        type(date, "2024-03-31")
        type(clock, "24:00")
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        for (const language of ["de", "en"]) {
            choose(language, language === "de")
            compare(trialTexts("condition-arrival-wrong-" + language), formOf(language, bits(language), [conditionWords[language].arrival[3]]))
            drawn(conditionWords[language].arrival[3])
        }
        compare([orbit.drafts(), item("rulesRun").enabled], [[], false])
        type(clock, "02:30")
        for (const language of ["de", "en"]) {
            const [hint, day, time, , moment] = conditionWords[language].arrival
            choose(language, language === "de")
            compare([trialTexts("condition-arrival-" + language), item(date).text, item(clock).text], [formOf(language, right(language), [moment]), "2024-03-31", "02:30"])
            checkPair(language, language === "de", conditionWords[language].trigger + "1 · Cheer · 1 · ", [day, time])
            drawn(hint)
            drawn(moment)
        }
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        reached("rulesBits")
        compare([orbit.draftPending(), item(date).readOnly, item(clock).readOnly, item("rulesDiscard").enabled], [true, true, true, false])
        verify(orbit.draftAnswer("a6"))
        settle()
        compare([trialTexts("condition-arrival-tried"), item(clock).text], [formOf("en", right("en"), [conditionWords.en.arrival[4]], trialWords.en.missing_fact, saveWords.en.save), "02:30"])
        press("rulesDiscard")
        reached("rulesConditions")
        press("rulesConditions")
        verify(trialTexts().includes(bits("en")), "the condition is back")
        press("rulesDiscard")
        compare([trialTexts(), orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [switchOf("en", "off"), [], ["100 1. Alpha on"], []])
    }

    // An amount beside a condition that can only be read, in German. A refused save keeps what was entered.
    function test_RulesFV8_amount() {
        const [amount, currency] = pairInputs, place = said => conditionWords[said].trigger + "2 · " + conditionWords[said].payment
        // With this amount as the page lists it, or none, what is wrong with it, and then what is said.
        const formOf = (said, sum, why, ...outcome) => {
            const now = conditionWords[said], [hint, ...names] = now.tip
            const all = conditionsOf(said, "", ["1 " + now.least + 100, place(said), ...(sum ? ["1 " + now.all, now.status, "1.2 " + now.tipped + sum] : ["1 " + now.status.slice(4)])],
                                     inputsOf(said, [3, 5, 6], hint, names[0], ...why, names[1]), ...outcome)
            all[6] = place(said) + " · 1.2 · " + now.add
            return all
        }
        begin("Tips", "G", {language: "de", darkTheme: true})
        press("rulesConditions")
        press("rulesConditionAdd2-1")
        reached("rulesConditionField0")
        compare(trialTexts().filter(text => conditionWords.de.fields.includes(text)), [0, 3, 5, 6, 1].map(i => conditionWords.de.fields[i]))
        press("rulesConditionField2")
        press("rulesConditionComparison5")
        compare(item(currency).text, "EUR")
        type(amount, "1.000")
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        compare([trialTexts("condition-tip-wrong"), orbit.drafts(), item("rulesRun").enabled], [formOf("de", "", [conditionWords.de.tip[3]]), [], false])
        drawn(conditionWords.de.tip[3])
        orbit.setByTool(shown(amount), "12,50")
        settle()
        for (const [language, text] of [["en", "12.50"], ["de", "12,50"]]) {
            choose(language, language === "de")
            compare([trialTexts("condition-tip-" + language), item(amount).text, item(currency).text], [formOf(language, "12.50 EUR", []), text, "EUR"])
            checkPair(language, language === "de", place(language) + " · 1.2 · ", conditionWords[language].tip.slice(1, 3))
            drawn(conditionWords[language].tip[0])
        }
        press("rulesRun")
        compare([orbit.draftPending(), item(amount).readOnly, item(currency).readOnly], [true, true, true])
        verify(orbit.draftAnswer("a5"))
        settle()
        choose("en")
        compare([trialTexts("condition-tip-tried"), item(amount).text, shown("rulesSave").enabled], [formOf("en", "12.50 EUR", [], saidOf("en", conditionWords.en.hit), saveWords.en.save), "12.50", true])
        orbit.rules("hold")
        press("rulesSave")
        compare([item(amount).readOnly, item("rulesDiscard").enabled], [true, false])
        verify(orbit.ruleSaveAnswer("invalid_value rules.definitions[0].triggers[1].condition[2].money.currency") && orbit.rulesPending())
        answerRules("Tips")
        for (const [language, text] of [["en", "12.50"], ["de", "12,50"]]) {
            const words = conditionWords[language], where = "1. Alpha, " + words.trigger + "2, " + words.refused[1].split(", ")[2].replace("1", "1.2") + ", " + words.tip[2]
            choose(language, language === "de")
            compare([trialTexts("condition-tip-refused-" + language), orbit.survey(win.contentItem).problems], [formOf(language, "12.50 EUR", [], [words.refused[0], where]), ""])
            compare([amount, currency, "rulesBits"].map(name => item(name).text).concat(hidden("rulesSave")), [text, "EUR", "100", true])
        }
        press("rulesDiscard")
        reached("rulesConditions")
        compare([orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [[], ["100 1. Alpha on"], ["1. Alpha on from 0"]])
    }

    // #1764: a condition or a group arranged. Rows FV9 and FV10 are the brief's table.
    readonly property var arrangeWords: ({
        en: {tool: "Arrange conditions", meaning: "All requires every condition. At least one needs just one. Not reverses the result of the whole condition or group below it. An unknown result stays unknown.",
             all: "Group under All", not: "Put under Not", out: "Remove Not", up: "Move up", into: "Move to the end of 1.1 At least one",
             named: ["1 Not", "1.1 Display name equal to “x”"], twice: ["1 Not", "1.1 Not", "1.1.1 Display name equal to “x”"],
             tier: ["Trigger 1 · Subscription", "1 Subscription tier equal to “1000”", "Trigger 2 · Cheer", "1 Bits at least 100"],
             nested: ["1 All", "1.1 At least one", "1.1.1 Not", "1.1.1.1 Not equal to (Provider “p”, Source account “a”, Person ID “u”)", "1.1.2 Provider equal to Empty text"], paused: " Paused equal to No",
             paid: ["Trigger 1 · Gift bundle", "1 Gifts at most 18446744073709551615", "Trigger 2 · Payment received", "1 Original amount less than -0.40 EUR"],
             refused: ["Invalid value.", "1. Alpha, Required for every event, Condition 1.1.3"]},
        de: {tool: "Bedingungen anordnen", meaning: "Bei „Alle“ muss jede Bedingung erfüllt sein. Bei „Mindestens eine“ genügt eine. „Nicht“ kehrt das Ergebnis der ganzen Bedingung oder Gruppe darunter um. Ein unbekanntes Ergebnis bleibt unbekannt.",
             all: "Unter „Alle“ gruppieren", not: "Unter „Nicht“ stellen", out: "„Nicht“ entfernen", up: "Nach oben", into: "Verschieben ans Ende von 1.1 Mindestens eine",
             named: ["1 Nicht", "1.1 Anzeigename gleich „x“"], twice: ["1 Nicht", "1.1 Nicht", "1.1.1 Anzeigename gleich „x“"],
             tier: ["Auslöser 1 · Abonnement", "1 Abostufe gleich „1000“", "Auslöser 2 · Cheer", "1 Bits mindestens 100"],
             nested: ["1 Alle", "1.1 Mindestens eine", "1.1.1 Nicht", "1.1.1.1 Ungleich (Anbieter „p“, Quellkonto „a“, Personenkennung „u“)", "1.1.2 Anbieter gleich Leerer Text"], paused: " Pausiert gleich Nein",
             paid: ["Auslöser 1 · Geschenkpaket", "1 Geschenke höchstens 18446744073709551615", "Auslöser 2 · Zahlung eingegangen", "1 Ursprungsbetrag kleiner als -0.40 EUR"],
             refused: ["Ungültiger Wert.", "1. Alpha, Für jedes Ereignis erforderlich, Bedingung 1.1.3"]}})
    // The draft while the common condition is arranged: what is done, with the old line and what can be done, then all lines.
    function arrangedOf(language, how, lines, ...said) {
        const [heading, name, state, intro, ...below] = draftOf(language, "1. Alpha", "on", ...said), words = conditionWords[language], place = words.common[0]
        return [heading, words.tool, name, state, intro, words.hint, arrangeWords[language].meaning, ...(how.length ? [place + " · " + how[0], ...how.slice(1)] : []), place, ...lines, ...below]
    }
    // The names of the buttons for all these lines, and of those for what can be done with one of them.
    function sourcesOf(language, lines, triggers) {
        return lines.map(line => conditionWords[language].common[0] + " · " + line).concat(triggers[0] + " · " + triggers[1], triggers[2] + " · " + triggers[3])
    }
    function waysOf(language, path, ways) { return ways.map(way => conditionWords[language].common[0] + " · " + path + " · " + arrangeWords[language][way]) }
    // These buttons, of which the first has the focus, in both languages and looks by Tab and back, with the whole trial.
    function checkTools(names, picture, said, called) {
        const move = key => { keyClick(key); settle() }
        for (const look of ["en-light", "de-dark"]) {
            const language = look.slice(0, 2), ink = look.endsWith("dark") ? "#52bfe0" : "#0b6685"
            choose(language, look.endsWith("dark"))
            compare([trialTexts("arrange-" + picture + "-" + look), orbit.survey(win.contentItem).problems, view().contentWidth <= view().width + 0.5], [said(language), "", true])
            names.forEach((name, i) => {
                const tool = reached(name), marked = orbit.framePixels(tool, ink)
                compare([orbit.nameOf(tool), orbit.roleOf(tool), orbit.look(labels(tool)[0])], [called(language)[i], Accessible.Button, ""])
                move(Qt.Key_Tab)
                verify(marked > orbit.framePixels(tool, ink), "focus mark: " + name)
            })
            reached("rulesDiscard")
            names.slice().reverse().forEach(name => { move(Qt.Key_Backtab); reached(name) })
        }
        compare(stops(), rulesStops.concat("rule1", names, "rulesDiscard", "rulesBits"))
        verify(!item("rulesRun").enabled)
    }

    // A second Not around the first by keyboard. A refused save keeps it.
    function test_RulesFV9_not() {
        const sources = ["0-1", "0-1.1", "1-1", "2-1"].map(line => "rulesArrange" + line), ways = ["wrap_all", "wrap_not", "remove_not"].map(way => "rulesArrange-" + way)
        const linesOf = (said, common) => [...arrangeWords[said][common], ...arrangeWords[said].tier]
        const formOf = (said, ...outcome) => arrangedOf(said, ["1 · " + arrangeWords[said].not + " → 1.1", arrangeWords[said].named[0]], linesOf(said, "twice"), ...outcome)
        begin("missing_fact", "G")
        compare([win.width, win.height], [940, 600])
        press("rulesConditions")
        shown("rulesArrange")
        tabTo("rulesArrange")
        compare([orbit.nameOf(item("rulesArrange")), orbit.roleOf(item("rulesArrange"))], [arrangeWords.en.tool, Accessible.Button])
        keyClick(Qt.Key_Space)
        settle()
        checkTools(sources, "not-sources", said => arrangedOf(said, [], linesOf(said, "named")), said => sourcesOf(said, arrangeWords[said].named, arrangeWords[said].tier))
        press(sources[0])
        checkTools(ways, "not-ways", said => arrangedOf(said, ["1 · " + arrangeWords[said].tool, arrangeWords[said].named[0], ...["all", "not", "out"].map(way => arrangeWords[said][way])], linesOf(said, "named")),
                   said => waysOf(said, "1", ["all", "not", "out"]))
        choose("en")
        press(ways[1])
        reached("rulesBits")
        compare([trialTexts("arrange-not-done"), hidden("rulesArrange", ...sources, ...ways), orbit.survey(win.contentItem).problems], [formOf("en"), true, ""])
        type("rulesBits", "100")
        keyClick(Qt.Key_Return)
        settle()
        compare([orbit.draftPending(), item("rulesBits").readOnly, item("rulesDiscard").enabled, item("rulesRun").enabled], [true, true, false, false])
        verify(orbit.draftAnswer("a6"))
        settle()
        compare(trialTexts("arrange-not-tried"), formOf("en", trialWords.en.missing_fact, saveWords.en.save))
        orbit.rules("hold")
        press("rulesSave")
        compare([orbit.ruleSaves(), item("rulesDiscard").enabled, item("rulesBits").readOnly], [["1. Alpha on from 0"], false, true])
        verify(orbit.ruleSaveAnswer("author_grant rules.definitions[0].actions[0].delta") && orbit.rulesPending())
        answerRules("missing_fact")
        for (const look of ["de-dark", "en-light"]) {
            const language = look.slice(0, 2)
            choose(language, look.endsWith("dark"))
            compare([trialTexts("arrange-not-refused-" + look), orbit.survey(win.contentItem).problems], [formOf(language, triggerWords[language].refused), ""])
            compare([item("rulesBits").text, hidden("rulesSave")], ["100", true])
            drawn(arrangeWords[language].meaning)
        }
        press("rulesDiscard")
        reached("rulesConditions")
        press("rulesConditions")
        compare(trialTexts().filter(text => /^1(\.1)* (Not|Display)/.test(text)), arrangeWords.en.named)
        press("rulesDiscard")
        compare([trialTexts(), orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [switchOf("en", "off"), [], ["100 1. Alpha on"], ["1. Alpha on from 0"]])
    }

    // A condition moved into the group beside it by mouse, in German. A refusal names it at its new place.
    function test_RulesFV10_move() {
        const sources = ["0-1", "0-1.1", "0-1.1.1", "0-1.1.1.1", "0-1.1.2", "0-1.2", "1-1", "2-1"].map(line => "rulesArrange" + line), ways = ["wrap_all", "wrap_not", "move_up", "into/2"].map(way => "rulesArrange-" + way)
        const linesOf = (said, path) => [...arrangeWords[said].nested, path + arrangeWords[said].paused]
        const formOf = (said, path, how, ...outcome) => arrangedOf(said, how, [...linesOf(said, path), ...arrangeWords[said].paid], ...outcome)
        const moved = (said, ...outcome) => formOf(said, "1.1.3", ["1.2 · " + arrangeWords[said].into + " → 1.1.3", "1.2" + arrangeWords[said].paused], ...outcome)
        begin("Nested", "G", {language: "de", darkTheme: true})
        click("rulesConditions")
        shown("rulesArrange")
        click("rulesArrange")
        checkTools(sources, "move-sources", said => formOf(said, "1.2", []), said => sourcesOf(said, linesOf(said, "1.2"), arrangeWords[said].paid))
        click(sources[5])
        checkTools(ways, "move-ways", said => formOf(said, "1.2", ["1.2 · " + arrangeWords[said].tool, "1.2" + arrangeWords[said].paused, ...["all", "not", "up", "into"].map(way => arrangeWords[said][way])]),
                   said => waysOf(said, "1.2", ["all", "not", "up", "into"]))
        click(ways[3])
        reached("rulesBits")
        type("rulesBits", "100")
        compare([trialTexts("arrange-move-done"), hidden("rulesArrange", ...sources, ...ways), orbit.survey(win.contentItem).problems], [moved("de"), true, ""])
        click("rulesRun")
        compare([orbit.draftPending(), item("rulesBits").readOnly, item("rulesDiscard").enabled, item("rulesRun").enabled], [true, true, false, false])
        verify(orbit.draftAnswer("invalid_value rules.definitions[0].common_condition[1].any[2]"))
        settle()
        for (const look of ["en-light", "de-dark"]) {
            const language = look.slice(0, 2)
            choose(language, look.endsWith("dark"))
            compare([trialTexts("arrange-move-refused-" + look), orbit.survey(win.contentItem).problems], [moved(language, arrangeWords[language].refused), ""])
            compare([item("rulesBits").text, hidden("rulesSave")], ["100", true])
            drawn(arrangeWords[language].meaning)
        }
        click("rulesDiscard")
        reached("rulesConditions")
        click("rulesConditions")
        compare(trialTexts().filter(text => /^1(\.\d+)* /.test(text)).slice(0, 6), linesOf("de", "1.2"))
        click("rulesDiscard")
        compare([orbit.tries(), orbit.drafts(), orbit.ruleSaves()], [[], ["100 1. Alpha on"], []])
    }
}
