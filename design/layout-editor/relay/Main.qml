// Standalone screen study. Only the view switches and timer selection are interactive.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window

Window {
    id: app
    visible: true
    title: tr2("Layout editor", "Layout-Editor") + "  /  Relay"
    readonly property bool capture: Qt.application.arguments.includes("render-stills")
    width: capture ? 1440 : Math.min(1440, Screen.width * 0.9, Screen.height * 1.4)
    height: width * 0.625
    color: base
    property int page: 0
    property bool german: false
    property bool dark: true
    readonly property bool selected: page === 1
    readonly property bool preview: page === 2
    function tr2(en, de) { return german ? de : en }
    Shortcut { sequence: "1"; onActivated: app.page = 0 }
    Shortcut { sequence: "2"; onActivated: app.page = 1 }
    Shortcut { sequence: "3"; onActivated: app.page = 2 }
    Shortcut { sequence: "Escape"; onActivated: app.page = 0 }
    Shortcut { sequence: "L"; onActivated: app.german = !app.german }
    Shortcut { sequence: "D"; onActivated: app.dark = !app.dark }

    // Optional local stills for the comparison index.
    Timer {
        id: still
        interval: 450
        running: app.capture
        onTriggered: sheet.grabToImage(function(frame) {
            const name = ["editor", "selection", "preview"][app.page] + ".png"
            if (!frame.saveToFile(Qt.resolvedUrl(name))) {
                console.error("Could not write " + name)
                Qt.exit(1)
                return
            }
            if (app.page === 2) {
                Qt.quit()
                return
            }
            app.page++
            app.german = app.selected
            app.dark = !app.selected
            still.restart()
        })
    }

    component Label: Text {
        color: app.ink
        font.family: "Noto Sans"
        font.pixelSize: 15
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
    }

    component Hit: MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
    }

    component Glyph: Canvas {
        required property string symbol
        property color tint: app.ink
        width: 20
        height: width
        onTintChanged: requestPaint()
        onSymbolChanged: requestPaint()
        onPaint: {
            const c = getContext("2d")
            c.reset()
            c.scale(width / 24, height / 24)
            c.strokeStyle = tint
            c.fillStyle = tint
            c.lineWidth = 1.8
            c.lineCap = "round"
            c.lineJoin = "round"
            function line(...p) {
                c.beginPath()
                c.moveTo(p[0], p[1])
                for (let i = 2; i < p.length; i += 2) c.lineTo(p[i], p[i+1])
                c.stroke()
            }
            function circle(x,y,r) {
                c.beginPath()
                c.arc(x,y,r,0,Math.PI*2)
                c.stroke()
            }
            switch (symbol) {
            case "clock": circle(12,12,9); line(12,6,12,12,16,14); break
            case "bar": c.strokeRect(2,8,20,8); c.fillRect(5,11,9,2); break
            case "text": line(5,7,5,4,19,4,19,7); line(12,4,12,20); line(9,20,15,20); break
            case "art": c.strokeRect(3,4,18,16); circle(8,9,1.5); line(3,18,9,13,12,16,17,10,21,15); break
            case "lock": c.strokeRect(5,10,14,11); c.beginPath(); c.arc(12,9,4.5,Math.PI,2*Math.PI); c.stroke(); break
            case "eye": c.beginPath(); c.moveTo(2,12); c.bezierCurveTo(7,2,17,2,22,12); c.bezierCurveTo(17,22,7,22,2,12); c.stroke(); circle(12,12,3); break
            case "add": line(5,12,19,12); line(12,5,12,19); break
            case "undo": line(8,4,3,9,8,14); c.beginPath(); c.moveTo(4,9); c.lineTo(15,9); c.bezierCurveTo(23,9,23,20,15,20); c.lineTo(12,20); c.stroke(); break
            case "frame": c.strokeRect(2,5,20,14); break
            case "left": line(4,3,4,21); c.fillRect(7,6,14,4); c.fillRect(7,14,9,4); break
            case "middle": line(12,2,12,22); c.fillRect(3,6,18,4); c.fillRect(6,14,12,4); break
            case "right": line(20,3,20,21); c.fillRect(3,6,14,4); c.fillRect(8,14,9,4); break
            case "pointer": line(4,3,20,13,13,14,10,21,4,3); break
            case "sun": circle(12,12,5); for(let i=0;i<8;++i){c.translate(12,12); c.rotate(Math.PI/4); c.translate(-12,-12); line(12,2,12,3.5)} break
            case "moon": c.beginPath(); c.moveTo(11,3); c.bezierCurveTo(-4,6,4,28,18,19); c.lineTo(21,15); c.bezierCurveTo(12,19,7,10,11,3); c.stroke(); break
            case "snap": line(3,3,3,13); c.beginPath(); c.arc(12,13,9,0,Math.PI); c.stroke(); line(21,13,21,3,15,3,15,13); c.beginPath(); c.arc(12,13,3,0,Math.PI); c.stroke(); line(9,13,9,3,3,3); line(3,8,9,8); line(15,8,21,8); break
            }
        }
    }

    readonly property color base: dark ? "#181a1d" : "#dedfe2"
    readonly property color panel: dark ? "#101113" : "#fafafa"
    readonly property color ink: dark ? "#f6f7f6" : "#121417"
    readonly property color dim: dark ? "#a4aab3" : "#505865"
    readonly property color rule: dark ? "#383b41" : "#c4c8ce"
    readonly property color key: dark ? "#d0ff3a" : "#2349e2"
    readonly property color reverse: dark ? "#0d1319" : "#ffffff"
    readonly property color handle: "#4bdeff"
    readonly property var box: [293, 309, 1334, 375]
    readonly property var layers: [tr2("Main timer","Haupttimer"),tr2("Progress","Fortschritt"),tr2("Text","Text"),tr2("Track","Rennstrecke")]

    component Code: Label {
        font.family: "Noto Sans Mono"
        font.pixelSize: 14
        font.weight: Font.DemiBold
        font.capitalization: Font.AllUppercase
        font.letterSpacing: .7
    }
    component Stamp: Label {
        font.pixelSize: 15
        font.weight: Font.Black
        font.capitalization: Font.AllUppercase
        font.letterSpacing: .8
    }
    component Keycap: Rectangle {
        required property string icon
        property bool lit: false
        width: 53; height: 53
        color: lit ? app.key : app.panel
        Glyph { anchors.centerIn: parent; width: 23; symbol: parent.icon; tint: parent.lit ? app.reverse : app.ink }
    }
    component Readout: Rectangle {
        required property string name
        required property string value
        width: 246; height: 75
        color: app.panel
        Code { x: 17; y: 10; color: app.dim; text: parent.name; font.pixelSize: 13 }
        Label { x: 17; y: 32; text: parent.value; font.weight: Font.Bold; font.pixelSize: 19 }
    }

    component Scene: Item {
        height: width * 9 / 16
        Item {
            width: 1920
            height: 1080
            scale: parent.width / width
            transformOrigin: Item.TopLeft
            // The painted backdrop represents a single locked image layer.
            Canvas {
                anchors.fill: parent
                onPaint: {
                    const c = getContext("2d")
                    c.reset()
                    function disk(x,y,r,col) {
                        c.fillStyle = col
                        c.beginPath()
                        c.arc(x,y,r,0,Math.PI*2)
                        c.fill()
                    }
                    function poly(col,...p) {
                        c.fillStyle = col
                        c.beginPath()
                        c.moveTo(p[0],p[1])
                        for (let i=2; i<p.length; i+=2) c.lineTo(p[i],p[i+1])
                        c.closePath()
                        c.fill()
                    }
                    c.fillStyle = "#101115"
                    c.fillRect(0,0,1920,1080)
                    const red = "#fc3922", amber = "#ff8432", lime = "#daff3c"
                    // Banked turns, lane markings and a pair of chequered flags.
                    function turn() {
                        c.save()
                        c.translate(-90,-160)
                        c.scale(1.34,1)
                        for(let i=0;i<16;i++){
                            c.strokeStyle = i<6 ? "#313237" : "#21232a"
                            c.lineWidth = i<6 ? 8 : 3
                            c.beginPath()
                            c.arc(0,0,750+i*26,0,Math.PI/2)
                            c.stroke()
                        }
                        disk(0,0,698,red)
                        disk(0,0,563,"#ff6025")
                        disk(0,0,522,amber)
                        disk(0,0,425,"#101115")
                        c.restore()
                        poly("#101115",0,398,618,300,479,454,0,657)
                        poly("#101115",0,660,359,522,0,748)
                        poly(red,0,545,138,492,0,642)
                        poly(amber,527,86,1083,31,762,86)
                        poly("#101115",348,137,905,125,506,178)
                        poly("#101115",0,0,215,0,0,347)
                        for(let i=0;i<5;i++) for(let j=0;j<3;j++){
                            if ((i+j)%2===0) {
                                const x = 80+i*50-j*16, y = 50+j*50
                                poly("#f8f8ed",x,y,x+50,y,x+34,y+50,x-16,y+50)
                            }
                        }
                    }
                    turn()
                    c.save()
                    c.translate(1920,1080)
                    c.rotate(Math.PI)
                    turn()
                    c.restore()
                    for(let j=0;j<2;j++) {
                        for(let i=0;i<13;i++) {
                            const x = 1395+i*34
                            poly(i<4 ? lime : "#535454",x,126,x+14,126,x+43,73,x+29,73)
                        }
                        c.translate(1920,1080)
                        c.rotate(Math.PI)
                    }
                    poly("#101115",226,523,460,301,1673,301,1564,712,275,784)
                    poly("#101115",474,642,1533,566,1405,858,378,858)
                }
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 194; font.italic: true; font.weight: Font.Black
                font.pixelSize: 58; font.letterSpacing: 7
                text: app.tr2("FINAL LAP","LETZTE RUNDE")
                color: "#daff3c"
            }
            Canvas {
                x: 527; y: 742; width: 866; height: 55
                onPaint: {
                    const c = getContext("2d")
                    c.reset()
                    c.transform(1,0,-.3,1,17,0)
                    for(let i=0;i<20;i++) {
                        c.fillStyle = i < 13 ? "#daff3c" : "#424448"
                        c.fillRect(i*43,0,32,55)
                    }
                }
            }
            Hit { onClicked: if (!app.preview) app.page = 0; cursorShape: Qt.ArrowCursor }
            Item {
                x: app.box[0]; y: app.box[1]; width: app.box[2]; height: app.box[3]
                Label {
                    anchors.centerIn: parent
                    text: "04:26:18"
                    font.weight: Font.Black; font.italic: true; font.pixelSize: 294
                    font.letterSpacing: -9; color: "#f8f8ed"
                }
                Hit { enabled: !app.preview; onClicked: app.page = 1 }
                Rectangle {
                    visible: app.selected
                    anchors.fill: parent
                    color: "transparent"
                    border.color: app.handle
                    border.width: 4
                    Repeater {
                        model: [0,1,2,3,5,6,7,8]
                        Rectangle {
                            required property int modelData
                            width: 21; height: 21
                            x: (modelData % 3) * parent.width / 2 - width / 2
                            y: Math.floor(modelData / 3) * parent.height / 2 - height / 2
                            color: "white"
                            border.width: 4
                            border.color: app.handle
                        }
                    }
                }
            }
        }
    }
    Item {
        id: sheet
        anchors.centerIn: parent
        width: 1440; height: 900
        scale: Math.min(app.width / width, app.height / height)
        Rectangle { anchors.fill: parent; color: app.base }

        Rectangle {
            width: parent.width; height: 68; color: app.panel
            Rectangle {
                width: 68; height: 68; color: app.key
                Glyph { anchors.centerIn: parent; symbol: "frame"; width: 32; tint: app.reverse }
            }
            Stamp { x: 95; height: 68; text: app.tr2("Overdrive","Vollgas"); font.pixelSize: 22; font.italic: true }
            Code { x: 264; height: 68; text: "// " + app.tr2("Draft","Entwurf"); color: app.dim }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                Repeater {
                    model: 2
                    Item {
                        required property int index
                        readonly property bool current: app.preview === Boolean(index)
                        height: 68; width: 152
                        Stamp {
                            anchors.centerIn: parent; color: parent.current ? app.key : app.dim
                            text: parent.index ? app.tr2("Preview","Vorschau") : app.tr2("Editor","Editor")
                        }
                        Rectangle { visible: parent.current; y: 64; width: 152; height: 4; color: app.key }
                        Hit { onClicked: app.page = parent.index ? 2 : 0 }
                    }
                }
            }
            Row {
                anchors.right: parent.right; height: 68
                Code {
                    width: 115; height: 68; text: app.tr2("EN / DE","DE / EN")
                    horizontalAlignment: Text.AlignHCenter
                    Hit { onClicked: app.german = !app.german }
                }
                Rectangle { width: 1; height: 68; color: app.rule }
                Keycap { width: 68; height: 68; icon: app.dark ? "sun" : "moon"; Hit { onClicked: app.dark = !app.dark } }
            }
        }
        Item {
            y: 68; visible: !app.preview; width: parent.width; height: 600
            Hit { cursorShape: Qt.ArrowCursor; onClicked: app.page = 0 }
            Column {
                x: 36; y: 66; spacing: 2
                Keycap { icon: "pointer"; lit: true }
                Keycap { icon: "clock" }
                Keycap { icon: "bar" }
                Keycap { icon: "text" }
                Keycap { icon: "art" }
                Item { height: 28; width: 1 }
                Keycap { icon: "undo" }
                Keycap { icon: "undo"; opacity: .5; transform: Scale { origin.x: 26.5; xScale: -1 } }
                Keycap { icon: "snap" }
            }
            Column {
                x: 1351; y: 66; spacing: 2
                Keycap { icon: "left" }
                Keycap { icon: "middle" }
                Keycap { icon: "right" }
                Item { height: 83; width: 1 }
                Keycap { icon: "add" }
                Rectangle { width: 53; height: 53; color: app.panel; Code { anchors.centerIn: parent; text: "50%" } }
                Rectangle { width: 53; height: 53; color: app.panel; Stamp { anchors.centerIn: parent; text: "−"; font.pixelSize: 23 } }
                Keycap { icon: "frame" }
            }
            Repeater {
                model: 2
                Item {
                    required property int index
                    x: index ? 1214 : 225; y: 30
                    Repeater {
                        model: 55
                        Rectangle {
                            required property int index
                            x: parent.index ? 0 : -width
                            y: index*10
                            width: index%9 ? 5 : 17; height: 1
                            color: index%9 ? app.rule : app.dim
                        }
                    }
                }
            }
        }
        Scene {
            x: app.preview ? 16 : 240; y: app.preview ? 88 : 98
            width: app.preview ? 1408 : 960
        }
        Rectangle {
            y: 668; visible: !app.preview
            width: parent.width; height: 232; color: app.panel
            Rectangle { width: parent.width; height: 1; color: app.rule }
            Stamp { x: 28; y: 18; text: app.tr2("Layers","Ebenen") }
            Code { x: 337; y: 19; text: "04"; color: app.dim }
            Column {
                x: 16; y: 53; spacing: 1
                Repeater {
                    model: 4
                    Rectangle {
                        required property int index
                        readonly property bool lit: !index && app.selected
                        width: 356; height: 39
                        color: lit ? app.key : app.panel
                        Code { x: 12; height: 39; color: parent.lit ? app.reverse : app.dim; text: "0"+(4-parent.index) }
                        Glyph { x: 61; y: 10; width: 19; symbol: ["clock","bar","text","art"][parent.index]; tint: words.color }
                        Label { id: words; x: 98; height: 39; text: app.layers[parent.index]; color: parent.lit ? app.reverse : app.ink; font.weight: Font.DemiBold }
                        Glyph { x: 321; y: 10; width: 19; symbol: parent.index === 3 ? "lock" : "eye"; tint: words.color }
                        Hit { enabled: !parent.index; onClicked: app.page = 1 }
                    }
                }
            }
            Rectangle { x: 390; height: parent.height; width: 1; color: app.rule }
            Row {
                x: 414; y: 18; spacing: 19
                Stamp { text: app.tr2("Properties","Eigenschaften") }
                Code { text: "//  " + (app.selected ? app.layers[0] : app.tr2("Canvas","Leinwand")); color: app.key }
            }
            Rectangle {
                x: 414; y: 55; width: 989; height: 153; color: app.rule
                Grid {
                    x: 1; y: 1; columns: 4; spacing: 1
                    Readout { name: app.selected ? "X" : app.tr2("Width","Breite"); value: app.selected ? app.box[0]+" px" : "1920 px" }
                    Readout { name: app.selected ? "Y" : app.tr2("Height","Höhe"); value: app.selected ? app.box[1]+" px" : "1080 px" }
                    Readout { name: app.selected ? app.tr2("Width","Breite") : app.tr2("Ratio","Seitenverhältnis"); value: app.selected ? app.box[2]+" px" : "16:9" }
                    Readout { name: app.selected ? app.tr2("Height","Höhe") : app.tr2("Frame rate","Bildrate"); value: app.selected ? app.box[3]+" px" : "60 FPS" }
                    Readout { name: app.selected ? app.tr2("Source","Quelle") : app.tr2("Scaling","Skalierung"); value: app.selected ? app.layers[0] : app.tr2("Fit","Einpassen") }
                    Readout { name: app.selected ? app.tr2("Typeface","Schriftart") : app.tr2("Zoom","Zoom"); value: app.selected ? "Noto Sans Black Italic" : "50 %" }
                    Readout { name: app.selected ? app.tr2("Type size","Schriftgröße") : app.tr2("Snap","Einrasten"); value: app.selected ? "294 px" : app.tr2("Off","Aus") }
                    Readout {
                        name: app.selected ? app.tr2("Colour","Farbe") : app.tr2("Alignment","Ausrichtung")
                        value: app.selected ? "#F8F8ED" : app.tr2("Centre","Zentriert")
                        Rectangle { visible: app.selected; x: 192; y: 24; width: 29; height: 29; color: "#f8f8ed"; border.color: app.rule }
                    }
                }
            }
        }
    }
}
