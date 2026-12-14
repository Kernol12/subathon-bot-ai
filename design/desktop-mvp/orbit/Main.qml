import QtQuick
import QtQuick.Window

// Standalone presentation. All controls select illustrated states only.
Window {
    id: app
    readonly property bool sheet: Qt.application.arguments.includes("sheet")
    property int scene: 10
    property bool german: false
    property bool night: true
    readonly property var names: german
        ? ["Verbinden", "Verbindungsaufbau", "Verbindungsfehler", "Einrichtungscode",
           "Ungültiger Code", "Lokales Konto", "Wiederherstellung", "Anmeldung",
           "Versionskonflikt", "Bereit", "Läuft", "Pausiert", "Server nicht erreichbar"]
        : ["Connect", "Connecting", "Connection failed", "Setup code",
           "Invalid code", "Local account", "Recovery codes", "Owner login",
           "Version mismatch", "Ready", "Running", "Paused", "Server unavailable"]
    function move(by) { scene = (scene + by + names.length) % names.length }

    // A direct visit to Connecting remains still for inspection.
    Timer {
        id: connected
        interval: 1500
        onTriggered: if (app.scene === 1) app.scene = 3
    }
    onSceneChanged: connected.stop()

    width: sheet ? 2200 : 1100
    height: sheet ? 1300 : 716
    minimumWidth: 770
    minimumHeight: 502
    visible: true
    title: "Orbit  /  Subathon  ·  " + names[scene]
    color: "#181a20"

    Item {
        id: board
        width: app.sheet ? 2200 : 1100
        height: app.sheet ? 1300 : 716
        anchors.centerIn: parent
        scale: Math.min(app.width / width, app.height / height)
        focus: true
        Keys.onLeftPressed: app.move(-1)
        Keys.onRightPressed: app.move(1)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Home) app.scene = 0
            if (event.key === Qt.Key_End) app.scene = 12
            if (event.key === Qt.Key_L) app.german = !app.german
            if (event.key === Qt.Key_T) app.night = !app.night
        }

        Repeater {
            model: app.sheet ? 4 : 1
            delegate: Rectangle {
                id: ui
                required property int index
                x: (index % 2) * width
                y: Math.floor(index / 2) * height
                width: 1100
                height: 650
                clip: true
                readonly property int page: app.sheet ? [10, 5, 7, 11][index] : app.scene
                readonly property bool dark: app.sheet ? (index === 0 || index === 2) === app.night : app.night
                readonly property bool de: app.sheet ? index === 1 || index === 3 : app.german
                function tr(en, german) { return de ? german : en }
                readonly property bool main: page >= 9
                readonly property bool lost: page === 12
                readonly property bool setup: page >= 3 && page <= 6
                readonly property bool error: page === 2 || page === 4 || page === 8
                readonly property int step: page <= 4 ? 1 : page - 3
                readonly property string status: lost ? tr("Unknown", "Unbekannt")
                    : page === 9 ? tr("Ready", "Bereit") : page === 10 ? tr("Running", "Läuft") : tr("Paused", "Pausiert")
                readonly property string time: lost ? "--:--:--" : page === 9 ? "06:00:00" : "04:28:16"
                readonly property string server: lost ? tr("Server unavailable", "Server nicht erreichbar")
                    : tr("Server connected", "Server verbunden")
                readonly property string linkState: lost ? tr("Unknown", "Unbekannt") : tr("Connected", "Verbunden")
                readonly property string milestone: tr("Next milestone", "Nächster Meilenstein")
                readonly property string goal: lost ? "—" : tr("Acoustic set", "Akustikset")
                readonly property string score: lost ? "— / —" : "740 / 1" + (de ? "." : ",") + "000"
                readonly property string context: setup ? tr("Owner setup", "Ersteinrichtung")
                    : page === 7 ? tr("Owner access", "Inhaberzugang") : "Server"
                readonly property string heading: [
                    tr("Connect to server", "Mit Server verbinden"),
                    tr("Connecting…", "Verbinde…"),
                    tr("Connection failed", "Verbindung fehlgeschlagen"),
                    tr("Enter setup code", "Code eingeben"),
                    tr("Check setup code", "Code überprüfen"),
                    tr("Create owner account", "Inhaberkonto erstellen"),
                    tr("Save recovery codes", "Codes sichern"),
                    tr("Owner login", "Als Inhaber anmelden"),
                    tr("Version mismatch", "Versionskonflikt")
                ][page] ?? ""
                readonly property string details: [
                    tr("Enter the address of your subathon server.", "Gib die Adresse deines Subathon-Servers ein."),
                    tr("Waiting for the server to respond.", "Warte auf eine Antwort des Servers."),
                    tr("The server did not respond. Check the address and try again.", "Der Server antwortet nicht. Prüfe die Adresse und versuche es erneut."),
                    tr("Use the single-use code from the server console. It expires after 15 minutes.", "Gib den Einmalcode aus der Serverkonsole ein. Er ist 15 Minuten gültig."),
                    tr("The code is incorrect or expired. Check it or generate a new one in the server console.", "Der Code ist falsch oder abgelaufen. Prüfe ihn oder erzeuge in der Serverkonsole einen neuen."),
                    tr("Choose a local username and password for this server.", "Wähle einen lokalen Benutzernamen und ein Passwort für diesen Server."),
                    tr("Keep these recovery codes somewhere safe. Each code works only once.", "Bewahre diese Wiederherstellungscodes sicher auf. Jeder Code gilt nur einmal."),
                    tr("Use your local account or sign in with a linked Twitch account.", "Melde dich lokal oder mit einem verknüpften Twitch-Konto an."),
                    tr("This app and server use incompatible versions. Update the app or server to a compatible release.", "App und Server sind nicht kompatibel. Aktualisiere die App oder den Server auf eine passende Version.")
                ][page] ?? ""
                readonly property string action: [
                    tr("Connect", "Verbinden"), tr("Connecting…", "Verbinde…"), tr("Try again", "Erneut versuchen"),
                    tr("Continue", "Weiter"), tr("Try again", "Erneut versuchen"), tr("Create account", "Konto erstellen"),
                    tr("I saved the codes", "Codes gesichert"), tr("Sign in", "Anmelden"), tr("Back to connection", "Zurück zur Verbindung")
                ][page] ?? ""

                color: dark ? "#130f29" : "#f2efff"
                readonly property string sans: "sans-serif"
                readonly property string mono: "monospace"
                readonly property color panel: dark ? "#251e42" : "#fffcff"
                readonly property color ink: dark ? "#fcf8ff" : "#261d48"
                readonly property color muted: dark ? "#c4badf" : "#615780"
                readonly property color line: dark ? "#514568" : "#d5c8f5"
                readonly property color input: dark ? "#19152d" : "#f8f5ff"
                readonly property color good: dark ? "#74ead1" : "#007062"
                readonly property color alert: dark ? "#ff9db7" : "#ae1955"
                readonly property color accent: dark ? "#c7acff" : "#673ad1"
                readonly property color buttonInk: dark ? "#25174a" : "white"
                readonly property color rose: dark ? "#ffa0c6" : "#b8357e"

                component Label: Text {
                    color: ui.ink
                    font.family: ui.sans
                    font.pixelSize: 16
                    verticalAlignment: Text.AlignVCenter
                }

                component Press: Item {
                    id: key
                    property string label
                    property bool primary: false
                    property int transport: -1
                    signal chosen()
                    width: parent.width
                    height: 48
                    opacity: enabled ? 1 : 0.57
                    scale: mouse.pressed && enabled ? 0.98 : 1

                    Rectangle {
                        anchors.fill: parent
                        radius: 25
                        color: key.primary ? ui.accent : ui.panel
                        border.width: key.primary ? 0 : 1
                        border.color: ui.line
                        Rectangle {
                            anchors.fill: parent
                            radius: parent.radius
                            color: ui.dark || key.primary ? "white" : "black"
                            opacity: mouse.containsMouse && key.enabled ? 0.09 : 0
                        }
                        Row {
                            anchors.centerIn: parent
                            spacing: 10
                            Item {
                                width: 14; height: 16
                                anchors.verticalCenter: parent.verticalCenter
                                visible: key.transport >= 0
                                Canvas {
                                    anchors.fill: parent
                                    visible: key.transport !== 1
                                    property color fill: caption.color
                                    onFillChanged: requestPaint()
                                    onPaint: {
                                        const c = getContext("2d")
                                        c.clearRect(0, 0, width, height)
                                        c.fillStyle = fill
                                        c.beginPath()
                                        c.moveTo(2, 1); c.lineTo(14, 8); c.lineTo(2, 15); c.closePath()
                                        c.fill()
                                    }
                                }
                                Row {
                                    visible: key.transport === 1
                                    anchors.centerIn: parent
                                    spacing: 4
                                    Rectangle { width: 4; height: 14; radius: 1; color: caption.color }
                                    Rectangle { width: 4; height: 14; radius: 1; color: caption.color }
                                }
                            }
                            Label {
                                id: caption
                                font.pixelSize: 16
                                font.bold: true
                                text: key.label
                                color: key.primary ? ui.buttonInk : ui.ink
                            }
                        }
                    }
                    MouseArea {
                        id: mouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: key.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: key.chosen()
                    }
                }

                component Transport: Item {
                    id: keys
                    width: 500; height: 49
                    Repeater {
                        model: 3
                        Press {
                            required property int index
                            x: index * (width + 12)
                            width: (keys.width - 24) / 3
                            height: keys.height
                            transport: index
                            label: [ui.tr("Start", "Starten"), ui.tr("Pause", "Pause"), ui.tr("Resume", "Fortsetzen")][index]
                            enabled: ui.page === 9 + index
                            primary: enabled
                            onChosen: app.scene = index === 1 ? 11 : 10
                        }
                    }
                }

                component Links: Column {
                    id: links
                    spacing: 17
                    Repeater {
                        model: ["Twitch", "StreamElements"]
                        Item {
                            required property string modelData
                            width: links.width
                            height: 24
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: parent.modelData
                                font.pixelSize: 16
                                font.weight: Font.Medium
                            }
                            Row {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 8
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 8; height: 8
                                    radius: 4
                                    color: ui.lost ? ui.muted : ui.good
                                }
                                Label { text: ui.linkState; font.pixelSize: 14; color: ui.lost ? ui.muted : ui.good }
                            }
                        }
                    }
                }

                component Field: Column {
                    id: field
                    property string label
                    property string sample: ""
                    property bool invalid: false
                    width: parent.width
                    spacing: 7
                    Label { text: field.label; font.pixelSize: 14; font.weight: Font.DemiBold }
                    Rectangle {
                        height: 47
                        width: field.width
                        radius: 17
                        color: ui.input
                        border.width: 1
                        border.color: field.invalid ? ui.alert : ui.line
                        Label {
                            x: 15
                            anchors.verticalCenter: parent.verticalCenter
                            font.pixelSize: 16
                            font.family: field.sample ? ui.mono : ui.sans
                            text: field.sample
                        }
                    }
                }

                // Static field illustrations never accept or store input.
                component Form: Column {
                    spacing: 14
                    Kicker {
                        text: ui.context + (ui.setup ? "    /    " + ui.step + "  ·  3" : "")
                        color: ui.accent
                    }
                    Label {
                        text: ui.heading; width: parent.width
                        font.pixelSize: 32; font.bold: true
                        wrapMode: Text.WordWrap
                    }
                    Label {
                        width: parent.width
                        text: ui.details
                        wrapMode: Text.WordWrap
                        color: ui.error ? ui.alert : ui.muted
                        font.pixelSize: 16
                        lineHeight: 1.15
                    }
                    Field {
                        visible: ui.page < 3
                        label: ui.tr("Server address", "Serveradresse")
                        sample: "DEMO-SERVER"
                        invalid: ui.page === 2
                    }
                    Field {
                        visible: ui.page === 3 || ui.page === 4
                        label: ui.tr("Setup code", "Einrichtungscode")
                        sample: "DEMO-0000-0000"
                        invalid: ui.page === 4
                    }
                    Field {
                        visible: ui.page === 5 || ui.page === 7
                        label: ui.tr("Username", "Benutzername")
                    }
                    Field {
                        visible: ui.page === 5 || ui.page === 7
                        label: ui.tr("Password", "Passwort")
                    }
                    Rectangle {
                        visible: ui.page === 6
                        width: parent.width
                        height: 114
                        color: ui.input
                        border.color: ui.line
                        radius: 17
                        Grid {
                            anchors.centerIn: parent
                            columns: 2
                            columnSpacing: 36
                            rowSpacing: 9
                            Repeater {
                                model: 6
                                Label {
                                    required property int index
                                    text: "DEMO-000" + (index + 1)
                                    font.family: ui.mono
                                    font.pixelSize: 17
                                }
                            }
                        }
                    }
                    Press {
                        visible: ui.page === 6
                        label: saved ? ui.tr("Preview only · no file saved", "Vorschau · keine Datei gespeichert")
                                     : ui.tr("Download codes", "Codes herunterladen")
                        onVisibleChanged: saved = false
                        onChosen: saved = true
                        property bool saved: false
                    }
                    Press {
                        primary: true
                        enabled: ui.page !== 1
                        label: ui.action
                        onChosen: {
                            app.scene = [1, 3, 1, 5, 3, 6, 7, 9, 0][ui.page]
                            if (app.scene === 1) connected.restart()
                        }
                    }
                    Press {
                        visible: ui.page === 7
                        label: ui.tr("Sign in with Twitch", "Mit Twitch anmelden")
                        onChosen: app.scene = 9
                    }
                }

                component Kicker: Label {
                    font.pixelSize: 13
                    font.letterSpacing: 1.6
                    font.capitalization: Font.AllUppercase
                    font.bold: true
                    color: ui.muted
                }

                Canvas {
                    anchors.fill: parent
                    property bool night: ui.dark
                    property bool dashboard: ui.main
                    onNightChanged: requestPaint()
                    onDashboardChanged: requestPaint()
                    onPaint: {
                        const c = getContext("2d")
                        c.reset()
                        const x = dashboard ? 324 : 550, y = dashboard ? 301 : 335
                        const violet = night ? "#bd9aff" : "#8864e4"
                        const peach = night ? "#ffa0c6" : "#de5596"
                        const mint = night ? "#83ece5" : "#168fa2"
                        function disc(x,y,r,tint) {
                            c.beginPath(); c.arc(x,y,r,0,Math.PI*2)
                            c.fillStyle = tint; c.fill()
                        }
                        function mist(x,y,r,tint,opacity) {
                            const g = c.createRadialGradient(x,y,0,x,y,r)
                            g.addColorStop(0,tint); g.addColorStop(1,"transparent")
                            c.globalAlpha = opacity; disc(x,y,r,g); c.globalAlpha = 1
                        }
                        mist(x,y,495,violet,night ? 0.29 : 0.25)
                        mist(1050,578,345,peach,night ? 0.18 : 0.13)
                        mist(944,-30,339,mint,0.12)
                        for (let i=0; i<150; ++i) {
                            const sx = (i*263+i*i*7)%1100, sy = (i*83+i*i*5)%647
                            if (Math.hypot(sx-x,sy-y)<213) continue
                            c.globalAlpha = (i%6+1)/9
                            disc(sx,sy,1+i%3*0.30, i%2 ? peach : violet)
                        }
                        c.globalAlpha = 1
                        function sparkle(x,y,size) {
                            c.fillStyle = night ? "#f9edff" : "#8457e3"
                            c.beginPath(); c.moveTo(x,y-size)
                            for (let i=1; i<=4; ++i) {
                                const a = i*Math.PI/2
                                c.quadraticCurveTo(x,y,x+size*Math.sin(a),y-size*Math.cos(a))
                            }
                            c.fill()
                        }
                        function ring(r,alpha) {
                            c.globalAlpha = alpha
                            c.beginPath(); c.arc(x,y,r,0,Math.PI*2)
                            c.strokeStyle = violet; c.lineWidth = 1.2; c.stroke()
                            c.globalAlpha = 1
                        }
                        function planet(px,py,r,a,b) {
                            const g = c.createLinearGradient(px-r,py-r,px+r,py+r)
                            g.addColorStop(0,a); g.addColorStop(1,b)
                            mist(px,py,r*2.5,a,0.23)
                            disc(px,py,r,g)
                        }
                        if (dashboard) {
                            ring(222,0.27); ring(202,0.42)
                            disc(x,y,182,night ? "#211942" : "#faf7ff")
                            const rim = c.createLinearGradient(157,145,440,466)
                            rim.addColorStop(0,mint); rim.addColorStop(0.48,violet); rim.addColorStop(1,peach)
                            c.lineWidth = 5; c.strokeStyle = rim
                            c.beginPath(); c.arc(x,y,182,0,2*Math.PI); c.stroke()
                            for (let i=0; i<120; ++i) {
                                const a = i*Math.PI/60, r = i%5 ? 1.4 : 2.7
                                disc(x+193*Math.sin(a),y-193*Math.cos(a),r,rim)
                            }
                            planet(481,144,19,"#ffe0b6","#ef62bb")
                            planet(137,378,12,"#91ffea","#6872ea")
                            planet(478,432,8,"#f2adff","#8366ec")
                            sparkle(118,179,13); sparkle(538,375,10)
                        } else {
                            ring(359,0.31); ring(461,0.23); ring(488,0.22)
                            planet(152,194,48,"#ffddc0","#db59ae")
                            planet(876,484,32,"#8dfeff","#8268ed")
                            planet(935,82,13,"#ffdfa1","#f47991")
                            sparkle(235,390,17); sparkle(948,238,21); sparkle(92,489,9)
                        }
                    }
                }

                Row {
                    x: 51; y: 34; spacing: 13
                    Item {
                        width: 33; height: 33
                        Rectangle {
                            width: 27; height: 27; radius: 14; color: ui.accent
                            anchors.centerIn: parent
                        }
                        Rectangle {
                            width: 42; height: 12; radius: 6; color: "transparent"
                            border.color: ui.rose; border.width: 2
                            anchors.centerIn: parent; rotation: -32
                        }
                    }
                    Label { text: "Subathon"; font.bold: true; font.pixelSize: 25; font.letterSpacing: -0.7 }
                }

                Item {
                    visible: ui.main
                    anchors.fill: parent
                    Kicker {
                        x: 148; y: 217; width: 352; horizontalAlignment: Text.AlignHCenter
                        text: ui.tr("Time left", "Restzeit"); color: ui.accent; font.letterSpacing: 3
                    }
                    Label {
                        x: 148; y: 247; width: 352; height: 90; horizontalAlignment: Text.AlignHCenter
                        text: ui.time; font.bold: true; font.pixelSize: 70; font.letterSpacing: -2
                    }
                    Label {
                        x: 148; y: 356; width: 352; horizontalAlignment: Text.AlignHCenter
                        text: ui.status; color: ui.page === 10 ? ui.good : ui.rose
                        font.pixelSize: 18; font.weight: Font.DemiBold
                    }
                    Transport { x: 74; y: 550 }
                    Rectangle {
                        x: 627; y: 97; width: 417; height: 501; radius: 34
                        color: ui.panel; border.color: ui.line
                        Kicker { x: 36; y: 41; text: ui.milestone; color: ui.accent }
                        Label { x: 35; y: 81; text: ui.goal; font.bold: true; font.pixelSize: 32 }
                        Rectangle {
                            x: 36; y: 150; width: 345; height: 12; radius: 6
                            color: ui.dark ? "#483963" : "#ece4ff"
                            Rectangle {
                                visible: !ui.lost
                                width: parent.width * 0.74; height: 12; radius: 6
                                gradient: Gradient {
                                    orientation: Gradient.Horizontal
                                    GradientStop { position: 0; color: ui.accent }
                                    GradientStop { position: 1; color: ui.rose }
                                }
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.horizontalCenter: parent.right
                                    width: 18; height: 18; radius: 9; color: ui.panel
                                    border.width: 4; border.color: ui.rose
                                }
                            }
                        }
                        Label { x: 36; y: 183; text: ui.score; font.weight: Font.DemiBold }
                        Label {
                            anchors.right: parent.right; anchors.rightMargin: 36
                            y: 183; text: ui.lost ? "—" : (ui.de ? "74 %" : "74%"); color: ui.rose; font.bold: true
                        }
                        Rectangle { x: 36; y: 247; width: 345; height: 1; color: ui.line }
                        Kicker { x: 36; y: 285; text: ui.tr("Connections", "Verbindungen"); color: ui.accent }
                        Links { x: 36; y: 329; width: 345 }
                        Rectangle {
                            x: 34; y: 421; width: 349; height: 48; radius: 24
                            color: ui.input
                            Label {
                                anchors.centerIn: parent
                                color: ui.lost ? ui.alert : ui.good; font.weight: Font.DemiBold
                                text: ui.server
                            }
                        }
                    }
                }

                Rectangle {
                    visible: !ui.main
                    anchors.centerIn: parent
                    width: 514; height: contents.height + 72; radius: 35
                    color: ui.panel; border.color: ui.line
                    Form { id: contents; width: 428; anchors.centerIn: parent }
                }
            }
        }

        // The charcoal strip belongs to the preview, outside the app design.
        Rectangle {
            y: 650
            width: 1100
            height: 66
            visible: !app.sheet
            color: "#181a20"
            component Switcher: Rectangle {
                property string label
                signal chosen()
                width: 40
                height: 36
                radius: 6
                color: pointer.containsMouse ? "#424754" : "#2a2e38"
                Text {
                    anchors.centerIn: parent
                    text: parent.label
                    color: "white"
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                }
                MouseArea {
                    id: pointer
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: parent.chosen()
                }
            }
            Text {
                x: 28
                anchors.verticalCenter: parent.verticalCenter
                color: "#adb4c6"
                font.pixelSize: 13
                font.letterSpacing: 1.6
                font.bold: true
                text: app.german ? "VORSCHAU   /   ORBIT" : "PREVIEW   /   ORBIT"
            }
            Switcher { x: 294; y: 15; label: "←"; onChosen: app.move(-1) }
            Text {
                x: 350
                anchors.verticalCenter: parent.verticalCenter
                text: (app.scene + 1) + " / " + app.names.length + "     " + app.names[app.scene]
                font.pixelSize: 15
                color: "white"
            }
            Switcher { x: 625; y: 15; label: "→"; onChosen: app.move(1) }
            Switcher { x: 802; y: 15; width: 116; label: app.german ? "English" : "Deutsch"; onChosen: app.german = !app.german }
            Switcher {
                x: 930; y: 15; width: 142
                label: app.night ? (app.german ? "Hell" : "Light") : (app.german ? "Dunkel" : "Dark")
                onChosen: app.night = !app.night
            }
        }
    }

    // A contact sheet for comparing desktop layouts without the preview controls.
    Timer {
        running: app.sheet
        interval: 600
        onTriggered: board.grabToImage(result => {
            if (!result.saveToFile(Qt.resolvedUrl("preview.png"))) console.error("Could not save preview")
            Qt.quit()
        })
    }
}
