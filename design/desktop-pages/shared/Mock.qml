// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick

// Everything the three versions share: the colours, both languages, the invented data and
// the state being shown. Nothing here talks to a server.
QtObject {
    id: mock

    // --- Preferences -----------------------------------------------------------------------
    property bool german: false
    property int appearance: 2 // 0 System, 1 Light, 2 Dark
    readonly property bool dark: appearance === 2
        || appearance === 0 && Application.styleHints.colorScheme === Qt.Dark

    function t(en, de) { return german ? de : en }
    function tone(onDark, onLight) { return dark ? onDark : onLight }

    // --- Colours -------------------------------------------------------------------------------
    // Flat greys and one gradient from cyan to purple. The gradient marks progress and the main
    // thing on a page. Three more colours only report a state.
    readonly property color ground: tone("#1c1b1e", "#e9e9eb")
    readonly property color panel: tone("#232226", "#f7f7f8")
    readonly property color well: tone("#19181b", "#ffffff")
    readonly property color lift: tone("#323136", "#dcdee3")
    readonly property color track: tone("#55545b", "#b4b6bc")
    readonly property color line: tone("#39383d", "#cfd0d4")  // around a group
    readonly property color edge: tone("#7d7c85", "#7f818a")  // around something to press or fill in
    readonly property color ink: tone("#f1f0f3", "#1c1b1f")
    readonly property color soft: tone("#b7b5bd", "#50505a")
    readonly property color accent: tone("#52bfe0", "#0b6685")
    readonly property color cyan: tone("#22aad0", "#0c86aa")
    readonly property color purple: tone("#a94bb3", "#8c3a94")
    readonly property color cyanDim: tone("#123d47", "#cfeaf2")
    readonly property color purpleDim: tone("#3f2142", "#ecd6ee")
    readonly property color good: tone("#74d1a0", "#176543")
    readonly property color warn: tone("#e8ba6c", "#7a4d00")
    readonly property color bad: tone("#ff9f9f", "#ab2329")
    readonly property int corner: 6

    // --- What is shown -----------------------------------------------------------------------
    property string entry: ""       // before the pages: "server", "signin"
    property string page: "timer"
    property string view: ""        // the open part of a page, such as a form
    property bool server: true
    property bool observer: false   // the signed-in user may only watch
    property string timer: "running"    // ready, running, paused, finished
    property int mile: 2            // the chosen milestone
    property string target: "" // draft in the target form
    property string twitch: "connected" // connected, off, failed
    property string elements: "connected"
    property string timerLink: "hidden" // none, fresh, hidden, revoked
    property string progressLink: "hidden"
    property string ask: ""         // an open question, such as "timer:replace"
    property string cap: "12:00"
    property bool ratesOk: true
    property bool manualRate: false
    property int person: 1
    property int rule: 2

    readonly property bool canEdit: server && !observer

    readonly property var pages: [
        {id: "timer", name: t("Timer", "Timer")},
        {id: "milestones", name: t("Milestones", "Meilensteine")},
        {id: "connections", name: t("Connections", "Verbindungen")},
        {id: "links", name: t("Overlay links", "Overlay-Links")},
        {id: "settings", name: t("Settings", "Einstellungen")},
        {id: "rates", name: t("Exchange rates", "Wechselkurse")},
        {id: "users", name: t("Users", "Benutzer")}
    ]
    readonly property string pageName: pages.find(p => p.id === page).name

    function allowed(id) { return !observer || id === "timer" || id === "milestones" }

    // What is wrong on a page and worth a mark in the menu.
    function alert(id) {
        return server && id === "connections" && (twitch !== "connected" || elements !== "connected")
            || server && id === "rates" && !ratesOk
    }

    function go(id) {
        page = id
        view = ""
        ask = ""
    }

    // --- Numbers and dates ------------------------------------------------------------------
    function num(n) { return String(n).replace(/\B(?=(\d{3})+(?!\d))/g, german ? "." : ",") }
    function dec(text) { return german ? text.replace(".", ",") : text }
    function pct(n) { return german ? n + " %" : n + "%" }
    function day(en, de, time) { return t(en, de) + (time ? ", " + time : "") }

    // --- Timer ------------------------------------------------------------------------------
    readonly property string clock: ({ready: "06:00:00", running: "04:28:16", paused: "04:28:16", finished: "00:00:00"})[timer]
    readonly property string timerWord: !server ? t("Server not reachable", "Server nicht erreichbar")
        : ({ready: t("Ready", "Bereit"), running: t("Running", "Läuft"),
            paused: t("Paused", "Pausiert"), finished: t("Finished", "Beendet")})[timer]
    readonly property color timerTone: !server ? bad
        : ({ready: ink, running: good, paused: warn, finished: soft})[timer]
    readonly property string timerCaption: server ? t("Time left", "Restzeit") : t("Last known time", "Letzte bekannte Zeit")
    readonly property string timerMost: t("of at most 12:00 hours", "von höchstens 12:00 Stunden")
    readonly property real timerPart: ({ready: 0.5, running: 0.3726, paused: 0.3726, finished: 0})[timer] // of that maximum
    readonly property string timerNote: !server
        ? t("Last known state from 14:32.", "Letzter bekannter Stand von 14:32 Uhr.")
        : ({ready: t("The countdown starts with six hours.", "Der Countdown beginnt mit sechs Stunden."),
            running: t("Without new support it ends today at 19:04.", "Ohne neue Unterstützung endet er heute um 19:04 Uhr."),
            paused: t("Manual pause since 14:32. New support waits for your decision.",
                      "Manuelle Pause seit 14:32 Uhr. Neue Unterstützung wartet auf deine Entscheidung."),
            finished: t("The subathon ended at 19:06. New support is still recorded.",
                        "Der Subathon endete um 19:06 Uhr. Neue Unterstützung wird weiter aufgezeichnet.")})[timer]

    // --- Milestones ---------------------------------------------------------------------------
    readonly property int score: 1740
    readonly property int percent: 74
    readonly property string mileNote: t("%1 of %2 points, %3 to go", "%1 von %2 Punkten, noch %3").arg(num(score)).arg(num(2000)).arg(num(2000 - score))
    readonly property var miles: [
        {name: t("Cooking hour", "Kochstunde"), target: 500, state: "done", when: t("11 Mar, 18:20", "11.03., 18:20"),
         actions: [t("Show an announcement", "Ansage zeigen")]},
        {name: t("Karaoke evening", "Karaoke-Abend"), target: 1000, state: "done", when: t("12 Mar, 10:05", "12.03., 10:05"),
         actions: [t("Show an announcement", "Ansage zeigen"), t("Add 10 minutes", "10 Minuten hinzufügen")]},
        {name: t("Acoustic set", "Akustikset"), target: 2000, state: "next", when: "",
         actions: [t("Show an announcement", "Ansage zeigen"), t("Double time for 10 minutes", "Doppelte Zeit für 10 Minuten")]},
        {name: t("Retro game marathon", "Retrospiele-Marathon"), target: 3500, state: "later", when: "",
         actions: [t("Show an announcement", "Ansage zeigen"), t("Send a chat message", "Chatnachricht senden")]},
        {name: t("Costume day", "Kostümtag"), target: 5000, state: "later", when: "",
         actions: [t("Show an announcement", "Ansage zeigen"), t("Add 30 minutes", "30 Minuten hinzufügen")]}
    ]
    function mileWord(m) {
        return m.state === "done" ? t("Reached", "Erreicht") : m.state === "next" ? t("Next", "Als Nächstes") : t("Later", "Später")
    }
    readonly property int targetNumber: /^\d{1,3}([.,]?\d{3})*$|^\d+$/.test(target.trim()) ? Number(target.replace(/[.,\s]/g, "")) : -1
    readonly property int lowest: mile > 0 ? miles[mile - 1].target : 0
    readonly property int highest: mile < miles.length - 1 ? miles[mile + 1].target : 1e9
    readonly property string targetError: targetNumber < 0 ? t("Enter a whole number of points.", "Gib eine ganze Punktzahl ein.")
        : targetNumber <= lowest ? t("The target must be higher than %1 (%2).", "Das Ziel muss höher sein als %1 (%2).").arg(num(lowest)).arg(mile > 0 ? miles[mile - 1].name : t("start", "Beginn"))
        : targetNumber >= highest ? t("The target must be lower than %1 (%2).", "Das Ziel muss niedriger sein als %1 (%2).").arg(num(highest)).arg(miles[mile + 1].name)
        : ""
    readonly property bool reachesNow: !targetError && miles[mile].state !== "done" && targetNumber <= score
    function editTarget(index) {
        mile = index
        target = num(miles[index].target)
        view = "target"
    }

    // --- Connections ----------------------------------------------------------------------------
    readonly property var services: [
        {id: "twitch", name: "Twitch", state: server ? twitch : "unknown",
         gives: t("Subscriptions, gifts, Bits, chat and stream status", "Abos, Geschenkabos, Bits, Chat und Streamstatus"),
         limit: t("Twitch reports a resubscription only when the viewer shares it in chat.",
                  "Twitch meldet eine Abo-Verlängerung nur, wenn sie im Chat geteilt wird.")},
        {id: "elements", name: "StreamElements", state: server ? elements : "unknown",
         gives: t("Completed tips with amount and currency", "Abgeschlossene Trinkgelder mit Betrag und Währung"),
         limit: t("It is not verified whether refunds are reported.", "Es ist nicht geprüft, ob Rückzahlungen gemeldet werden.")}
    ]
    function serviceWord(state) {
        return state === "connected" ? t("Connected", "Verbunden") : state === "off" ? t("Not connected", "Nicht verbunden") : state === "unknown" ? t("Unknown", "Unbekannt") : t("Failed", "Fehlgeschlagen")
    }
    function serviceKind(state) { return state === "connected" ? "good" : state === "failed" ? "bad" : "idle" }
    function serviceNote(state) {
        return state === "connected" ? t("Last message 12 seconds ago", "Letzte Meldung vor 12 Sekunden")
            : state === "off" ? t("Nothing is received from this service.", "Von diesem Dienst kommt nichts an.")
            : state === "unknown" ? t("Not known until the server answers again.", "Nicht bekannt, bis der Server wieder antwortet.")
            : t("The service rejected the saved token at 14:20.", "Der Dienst hat das gespeicherte Token um 14:20 Uhr abgelehnt.")
    }

    // --- Overlay links ----------------------------------------------------------------------------
    readonly property var links: [
        {id: "timer", name: t("Timer link", "Timer-Link"), state: timerLink,
         shows: t("Shows the time left, nothing else.", "Zeigt die Restzeit, sonst nichts."),
         text: "https://overlay.example/timer/EXAMPLE-LINK-NOT-REAL"},
        {id: "progress", name: t("Progress link", "Fortschritts-Link"), state: progressLink,
         shows: t("Shows the bar towards the next milestone.", "Zeigt den Balken bis zum nächsten Meilenstein."),
         text: "https://overlay.example/progress/EXAMPLE-LINK-NOT-REAL"}
    ]
    function linkWord(state) {
        return ({none: t("No link yet", "Noch kein Link"), fresh: t("New, copy it now", "Neu, jetzt kopieren"),
                 hidden: t("Active", "Aktiv"), revoked: t("Revoked", "Widerrufen")})[state]
    }
    function linkKind(state) { return ({none: "idle", fresh: "warn", hidden: "good", revoked: "bad"})[state] }
    function setLink(id, state) {
        if (id === "timer") timerLink = state
        else progressLink = state
        ask = ""
    }

    // --- Settings: rules ----------------------------------------------------------------------------
    readonly property var rules: [
        {name: t("Subscription", "Abo"), on: true, trigger: t("New subscription on Twitch", "Neues Abo auf Twitch"),
         condition: t("Any tier", "Jede Stufe"), effect: t("+ 3 minutes, + 5 points", "+ 3 Minuten, + 5 Punkte"), group: ""},
        {name: t("25 gifts", "25 Geschenkabos"), on: true, trigger: t("Gift bundle on Twitch", "Geschenkpaket auf Twitch"),
         condition: t("At least 25 subscriptions", "Mindestens 25 Abos"), effect: t("+ 15 minutes", "+ 15 Minuten"), group: t("Gift bonus", "Geschenkbonus")},
        {name: t("50 gifts", "50 Geschenkabos"), on: true, trigger: t("Gift bundle on Twitch", "Geschenkpaket auf Twitch"),
         condition: t("At least 50 subscriptions", "Mindestens 50 Abos"), effect: t("+ 40 minutes, + 50 points", "+ 40 Minuten, + 50 Punkte"), group: t("Gift bonus", "Geschenkbonus")},
        {name: t("Tip", "Trinkgeld"), on: true, trigger: t("Completed tip on StreamElements", "Abgeschlossenes Trinkgeld auf StreamElements"),
         condition: t("At least 5.00 EUR", "Mindestens 5,00 EUR"), effect: t("+ 1 minute and 2 points per EUR", "+ 1 Minute und 2 Punkte pro EUR"), group: ""},
        {name: "Bits", on: false, trigger: t("Bits on Twitch", "Bits auf Twitch"),
         condition: t("At least 100 Bits", "Mindestens 100 Bits"), effect: t("+ 1 minute", "+ 1 Minute"), group: ""}
    ]
    readonly property bool capLowered: /^0?[0-3]:[0-5]\d$/.test(cap)
    readonly property bool capWrong: !/^\d{1,3}:[0-5]\d$/.test(cap)

    // --- Exchange rates -------------------------------------------------------------------------------
    readonly property var rates: [
        {code: "USD", name: t("US dollar", "US-Dollar"), rate: manualRate ? "1.2500" : "1.1000", back: manualRate ? "0.8000" : "0.9091", manual: manualRate},
        {code: "GBP", name: t("Pound sterling", "Pfund Sterling"), rate: "0.8000", back: "1.2500", manual: false},
        {code: "CHF", name: t("Swiss franc", "Schweizer Franken"), rate: "0.9500", back: "1.0526", manual: false},
        {code: "PLN", name: t("Polish zloty", "Polnischer Złoty"), rate: "4.2500", back: "0.2353", manual: false}
    ]
    readonly property string published: ratesOk ? day("12 Mar 2027", "12.03.2027") : day("11 Mar 2027", "11.03.2027")
    readonly property string fetched: day("12 Mar 2027", "12.03.2027", ratesOk ? "12:00" : "00:00")
    readonly property string nextFetch: ratesOk ? day("13 Mar 2027", "13.03.2027", "00:00") : day("12 Mar 2027", "12.03.2027", "15:21")

    // --- Users --------------------------------------------------------------------------------------------
    readonly property var people: [
        {name: "demo-owner", role: t("Owner", "Inhaber"), kind: "owner", seen: t("Active now", "Jetzt aktiv")},
        {name: "demo-admin", role: "Administrator", kind: "", seen: t("Active 5 minutes ago", "Vor 5 Minuten aktiv")},
        {name: "demo-moderator", role: "Moderator", kind: "", seen: t("Active 20 minutes ago", "Vor 20 Minuten aktiv")},
        {name: "demo-designer", role: "Designer", kind: "", seen: t("Active yesterday", "Gestern aktiv")},
        {name: "demo-observer", role: t("Observer", "Beobachter"), kind: "", seen: t("Active 2 days ago", "Vor 2 Tagen aktiv")}
    ]
    readonly property string me: observer ? "demo-observer" : "demo-owner"
    readonly property string myRole: observer ? t("Observer", "Beobachter") : t("Owner", "Inhaber")
    readonly property var roles: [
        {name: "Administrator", can: t("Manages everything the owner has delegated.", "Verwaltet alles, was der Inhaber freigegeben hat.")},
        {name: "Moderator", can: t("Controls the timer and decides on waiting support.", "Steuert den Timer und entscheidet über wartende Unterstützung.")},
        {name: "Designer", can: t("Works on overlay layouts.", "Bearbeitet Overlay-Layouts.")},
        {name: t("Observer", "Beobachter"), can: t("Sees the timer and the milestones.", "Sieht den Timer und die Meilensteine.")}
    ]
    readonly property var sessions: [
        {who: "demo-owner", where: t("Desktop, Linux", "Desktop, Linux"), since: day("12 Mar", "12.03.", "09:10"), until: day("11 Apr", "11.04.", "09:10"), own: true},
        {who: "demo-admin", where: t("Browser", "Browser"), since: day("12 Mar", "12.03.", "11:45"), until: day("13 Mar", "13.03.", "11:45"), own: false},
        {who: "demo-moderator", where: t("Desktop, Windows", "Desktop, Windows"), since: day("12 Mar", "12.03.", "13:30"), until: day("13 Mar", "13.03.", "13:30"), own: false}
    ]
    readonly property var changes: [
        {who: "demo-moderator", when: day("12 Mar", "12.03.", "14:30"), what: t("Timer resumed", "Timer fortgesetzt"), more: t("Paused → Running", "Pausiert → Läuft")},
        {who: "demo-admin", when: day("12 Mar", "12.03.", "13:58"), what: t("Target of “Costume day” changed", "Ziel von „Kostümtag“ geändert"), more: num(4500) + " → " + num(5000)},
        {who: "demo-owner", when: day("12 Mar", "12.03.", "13:12"), what: t("Timer link replaced", "Timer-Link ersetzt"), more: t("The old link stopped working", "Der alte Link funktioniert nicht mehr")},
        {who: "demo-owner", when: day("12 Mar", "12.03.", "11:40"), what: t("Role of demo-admin changed", "Rolle von demo-admin geändert"), more: "Moderator → Administrator"},
        {who: "demo-admin", when: day("12 Mar", "12.03.", "10:21"), what: t("Rule “Bits” switched off", "Regel „Bits“ ausgeschaltet"), more: t("On → Off", "Ein → Aus")},
        {who: "demo-owner", when: day("11 Mar", "11.03.", "21:07"), what: t("Maximum time left changed", "Maximale Restzeit geändert"), more: "10:00 → 12:00"}
    ]

    // --- The screens to look through -------------------------------------------------------------------------
    property int scene: 3
    readonly property var scenes: [
        {id: "connect-server", en: "Before the pages · connect to the server", de: "Vor den Seiten · mit dem Server verbinden", set: {entry: "server"}},
        {id: "sign-in", en: "Before the pages · sign in", de: "Vor den Seiten · anmelden", set: {entry: "signin"}},
        {id: "timer-ready", en: "Timer · ready", de: "Timer · bereit", set: {page: "timer", timer: "ready"}},
        {id: "timer-running", en: "Timer · running", de: "Timer · läuft", set: {page: "timer"}},
        {id: "timer-paused", en: "Timer · paused", de: "Timer · pausiert", set: {page: "timer", timer: "paused"}},
        {id: "timer-finished", en: "Timer · finished", de: "Timer · beendet", set: {page: "timer", timer: "finished"}},
        {id: "milestones", en: "Milestones · list", de: "Meilensteine · Liste", set: {page: "milestones"}},
        {id: "target", en: "Milestones · change a target", de: "Meilensteine · Ziel ändern", set: {page: "milestones", view: "target"}},
        {id: "target-error", en: "Milestones · form with an error", de: "Meilensteine · Formular mit Fehler", set: {page: "milestones", view: "target", target: 900}},
        {id: "target-reached", en: "Milestones · new target already reached", de: "Meilensteine · neues Ziel schon erreicht", set: {page: "milestones", view: "target", target: 1700}},
        {id: "complete", en: "Milestones · complete by hand", de: "Meilensteine · von Hand abschließen", set: {page: "milestones", view: "complete"}},
        {id: "connections", en: "Connections · all connected", de: "Verbindungen · alles verbunden", set: {page: "connections"}},
        {id: "connections-trouble", en: "Connections · not connected, failed", de: "Verbindungen · nicht verbunden, fehlgeschlagen", set: {page: "connections", twitch: "off", elements: "failed"}},
        {id: "connect", en: "Connections · connect a service", de: "Verbindungen · Dienst verbinden", set: {page: "connections", twitch: "off", view: "twitch"}},
        {id: "links-none", en: "Overlay links · none yet, revoked", de: "Overlay-Links · noch keiner, widerrufen", set: {page: "links", timerLink: "none", progressLink: "revoked"}},
        {id: "links-fresh", en: "Overlay links · new link, copy once", de: "Overlay-Links · neuer Link, einmal kopieren", set: {page: "links", timerLink: "fresh"}},
        {id: "links", en: "Overlay links · no longer shown", de: "Overlay-Links · nicht mehr sichtbar", set: {page: "links"}},
        {id: "links-replace", en: "Overlay links · replace?", de: "Overlay-Links · ersetzen?", set: {page: "links", ask: "timer:replace"}},
        {id: "settings", en: "Settings · overview", de: "Einstellungen · Übersicht", set: {page: "settings"}},
        {id: "settings-cap", en: "Settings · lower the maximum", de: "Einstellungen · Maximum senken", set: {page: "settings", view: "limits", cap: "03:00"}},
        {id: "settings-end", en: "Settings · at zero", de: "Einstellungen · bei null", set: {page: "settings", view: "end"}},
        {id: "settings-breaks", en: "Settings · interruptions", de: "Einstellungen · Unterbrechungen", set: {page: "settings", view: "breaks"}},
        {id: "settings-rules", en: "Settings · rules", de: "Einstellungen · Regeln", set: {page: "settings", view: "rules"}},
        {id: "rates", en: "Exchange rates · up to date", de: "Wechselkurse · aktuell", set: {page: "rates"}},
        {id: "rates-manual", en: "Exchange rates · manual rate", de: "Wechselkurse · eigener Kurs", set: {page: "rates", view: "manual"}},
        {id: "rates-failed", en: "Exchange rates · request failed", de: "Wechselkurse · Abruf fehlgeschlagen", set: {page: "rates", ratesOk: false}},
        {id: "users", en: "Users · people and roles", de: "Benutzer · Personen und Rollen", set: {page: "users"}},
        {id: "invite", en: "Users · invite", de: "Benutzer · einladen", set: {page: "users", view: "invite"}},
        {id: "invited", en: "Users · invitation link", de: "Benutzer · Einladungslink", set: {page: "users", view: "invited"}},
        {id: "sessions", en: "Users · signed-in sessions", de: "Benutzer · angemeldete Sitzungen", set: {page: "users", view: "sessions"}},
        {id: "changes", en: "Users · changes", de: "Benutzer · Änderungen", set: {page: "users", view: "changes"}},
        {id: "server-lost-timer", en: "Server not reachable · timer", de: "Server nicht erreichbar · Timer", set: {page: "timer", server: false}},
        {id: "server-lost", en: "Server not reachable · milestones", de: "Server nicht erreichbar · Meilensteine", set: {page: "milestones", server: false}},
        {id: "denied", en: "Page not allowed", de: "Seite nicht erlaubt", set: {page: "users", observer: true}}
    ]
    readonly property var normal: ({entry: "", page: "timer", view: "", server: true, observer: false, timer: "running", mile: 2, target: 2500,
        twitch: "connected", elements: "connected", timerLink: "hidden", progressLink: "hidden", ask: "", cap: "12:00",
        ratesOk: true, manualRate: false, person: 1, rule: 2})
    function show(index) {
        scene = (index + scenes.length) % scenes.length
        const next = Object.assign({}, normal, scenes[scene].set)
        for (const key in next) if (key !== "target")
            mock[key] = next[key]
        target = num(next.target)
    }
    function showId(id) { show(scenes.findIndex(s => s.id === id)) }
}
