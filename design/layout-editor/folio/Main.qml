// Standalone screen study. Only the view switches and timer selection are interactive.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window

Window {
    id: app
    visible: true
    title: tr2("Layout editor", "Layout-Editor") + "  /  Folio"
    readonly property bool capture: Qt.application.arguments.includes("render-stills")
    width: capture ? 1440 : Math.min(1440, Screen.width * 0.9, Screen.height * 1.4)
    height: width * 0.625
    color: base
    property int page: 0
    property bool german: false
    property bool dark: false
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
            app.dark = app.selected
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
            case "stack": line(2,7,12,2,22,7,12,12,2,7); line(2,12,12,17,22,12); line(2,17,12,22,22,17); break
            case "clock": circle(12,12,9); line(12,6,12,12,16,14); break
            case "bar": c.strokeRect(2,8,20,8); c.fillRect(5,11,9,2); break
            case "text": line(5,7,5,4,19,4,19,7); line(12,4,12,20); line(9,20,15,20); break
            case "art": c.strokeRect(3,4,18,16); circle(8,9,1.5); line(3,18,9,13,12,16,17,10,21,15); break
            case "lock": c.strokeRect(5,10,14,11); c.beginPath(); c.arc(12,9,4.5,Math.PI,2*Math.PI); c.stroke(); break
            case "eye": c.beginPath(); c.moveTo(2,12); c.bezierCurveTo(7,2,17,2,22,12); c.bezierCurveTo(17,22,7,22,2,12); c.stroke(); circle(12,12,3); break
            case "add": line(5,12,19,12); line(12,5,12,19); break
            case "undo": line(8,4,3,9,8,14); c.beginPath(); c.moveTo(4,9); c.lineTo(15,9); c.bezierCurveTo(23,9,23,20,15,20); c.lineTo(12,20); c.stroke(); break
            case "middle": line(12,2,12,22); c.fillRect(3,6,18,4); c.fillRect(6,14,12,4); break
            case "back": line(10,5,3,12,10,19); line(4,12,21,12); break
            case "sun": circle(12,12,5); for(let i=0;i<8;++i){c.translate(12,12); c.rotate(Math.PI/4); c.translate(-12,-12); line(12,2,12,3.5)} break
            case "moon": c.beginPath(); c.moveTo(11,3); c.bezierCurveTo(-4,6,4,28,18,19); c.lineTo(21,15); c.bezierCurveTo(12,19,7,10,11,3); c.stroke(); break
            case "snap": line(3,3,3,13); c.beginPath(); c.arc(12,13,9,0,Math.PI); c.stroke(); line(21,13,21,3,15,3,15,13); c.beginPath(); c.arc(12,13,3,0,Math.PI); c.stroke(); line(9,13,9,3,3,3); line(3,8,9,8); line(15,8,21,8); break
            }
        }
    }

    readonly property color base: dark ? "#202c2a" : "#e6e8df"
    readonly property color paper: dark ? "#192421" : "#fcfaf3"
    readonly property color ink: dark ? "#f8f4e7" : "#193c33"
    readonly property color quiet: dark ? "#b8c6bc" : "#55685e"
    readonly property color rule: dark ? "#40524a" : "#cdd4c9"
    readonly property color seal: dark ? "#ffb59b" : "#a34128"
    readonly property color wash: dark ? "#384b40" : "#dce8da"
    readonly property color handle: "#b83827"
    readonly property var box: [123, 301, 996, 281]
    readonly property var layers: [tr2("Main timer","Haupttimer"),tr2("Heading","Überschrift"),tr2("Milestone bar","Meilensteinbalken"),tr2("Seascape","Küstenbild")]

    component Serif: Label {
        font.family: "Noto Serif"
        font.pixelSize: 25
        font.weight: Font.Medium
    }
    component Small: Label {
        color: app.quiet
        font.capitalization: Font.AllUppercase
        font.letterSpacing: 2
        font.pixelSize: 12
        font.bold: true
    }
    component Rule: Rectangle { width: parent.width; height: 1; color: app.rule }
    component Entry: Item {
        required property string name
        required property string value
        width: 286; height: 45
        Label { height: parent.height; text: parent.name; color: app.quiet; font.pixelSize: 14 }
        Label { anchors.right: parent.right; height: parent.height; text: parent.value; font.weight: Font.DemiBold }
        Rule { anchors.bottom: parent.bottom }
    }
    component Action: Row {
        required property string icon
        required property string caption
        spacing: 9
        Glyph { symbol: parent.icon; width: 21 }
        Label { text: parent.caption; height: 21; font.weight: Font.Medium }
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
                    const cream = "#fff1d4", ink = "#103f43"
                    c.fillStyle = cream
                    c.fillRect(0,0,1920,1080)
                    disk(1496,381,265,"#ed653f")
                    // Fine, horizontal cloud banks across the disc.
                    function bank(x,y,w,h) {
                        c.fillStyle = cream
                        c.beginPath()
                        c.moveTo(x,y)
                        c.bezierCurveTo(x+w*.34,y-h*.13,x+w*.31,y-h,x+w*.56,y-h)
                        c.bezierCurveTo(x+w*.78,y-h,x+w*.76,y-h*.13,x+w,y)
                        c.fill()
                    }
                    bank(1510,278,470,46)
                    bank(1390,298,510,9)
                    bank(1100,471,388,22)
                    bank(1180,486,425,8)
                    function bird(x,y,w) {
                        c.beginPath()
                        c.moveTo(x-w,y-w*.32)
                        c.quadraticCurveTo(x-w*.39,y-w*.4,x,y)
                        c.quadraticCurveTo(x+w*.35,y-w*.67,x+w,y-w*.54)
                        c.quadraticCurveTo(x+w*.4,y-w*.43,x,y+w*.21)
                        c.quadraticCurveTo(x-w*.47,y-w*.26,x-w,y-w*.32)
                        c.fillStyle = ink
                        c.fill()
                    }
                    bird(1144,235,53)
                    bird(1060,163,32)
                    bird(1246,151,25)
                    bird(1200,311,22)
                    poly("#9fb9a0",840,810,1260,657,1380,649,1580,568,1660,575,1920,452,1920,1080,840,1080)
                    poly("#658e81",960,870,1410,730,1660,607,1730,602,1920,537,1920,1080,960,1080)
                    function wave(col,a,b,d,e,f,g) {
                        c.beginPath()
                        c.moveTo(0,a)
                        c.bezierCurveTo(630,b,1000,d,1920,e)
                        c.lineTo(1920,1080)
                        c.lineTo(0,1080)
                        c.fillStyle = col
                        c.fill()
                        c.strokeStyle = f
                        c.lineWidth = 2
                        for(let i=1;i<=g;++i) {
                            c.beginPath()
                            c.moveTo(0,a+i*12)
                            c.bezierCurveTo(630,b+i*10,1000,d+i*20,1920,e+i*8)
                            c.stroke()
                        }
                    }
                    wave("#438888",907,704,941,616,"#98bea5",11)
                    wave("#166264",742,1036,636,928,"#4e9591",8)
                    wave(ink,883,645,1256,702,"#3d7271",15)
                    wave("#0c3039",988,761,1186,997,"#1a5053",6)
                    // A small sail just above the near current.
                    poly(cream,1411,808,1481,658,1481,808)
                    poly(cream,1494,686,1540,808,1494,808)
                    poly("#102e35",1390,820,1553,820,1524,847,1417,847)
                    let seed = 1731
                    function rand() { seed = seed*48271 % 2147483647; return seed/2147483647 }
                    for(let i=0;i<27000;i++) {
                        c.fillStyle = i%2 ? "rgba(65,35,5,.09)" : "rgba(255,242,193,.15)"
                        c.fillRect(rand()*1920,rand()*1080,rand()*4,rand()*3)
                    }
                }
            }
            Label {
                x: 170; y: 207
                text: app.tr2("TIME LEFT","RESTZEIT")
                font.pixelSize: 42; font.letterSpacing: 12; font.bold: true
                color: "#ae3f24"
            }
            Rectangle {
                x: 170; y: 641; width: 860; height: 16; radius: 8; color: "#d2d2b6"
                Rectangle { width: parent.width*.65; height: parent.height; radius: 8; color: "#be472a" }
                Rectangle { x: parent.width*.65 - 19; y: -11; width: 38; height: 38; radius: 19; color: "#be472a"; border.width: 5; border.color: "#fff1d4" }
            }
            Hit { onClicked: if (!app.preview) app.page = 0; cursorShape: Qt.ArrowCursor }
            Item {
                x: app.box[0]; y: app.box[1]; width: app.box[2]; height: app.box[3]
                Label {
                    anchors.centerIn: parent
                    text: "04:26:18"
                    font.family: "Noto Serif"; font.pixelSize: 215; color: "#103f43"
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
            width: parent.width; height: 94; color: app.paper
            Row {
                x: 34; y: 24; spacing: 22
                Serif { text: app.tr2("Evening tide","Abendflut"); font.pixelSize: 31; height: 46 }
                Small { text: app.tr2("Draft","Entwurf"); color: app.seal; height: 48 }
            }
            Row {
                anchors.right: parent.right; anchors.rightMargin: 34; spacing: 22; y: 24
                Label {
                    height: 46; width: 60; horizontalAlignment: Text.AlignHCenter
                    text: app.tr2("English","Deutsch"); font.weight: Font.Medium
                    Hit { onClicked: app.german = !app.german }
                }
                Item {
                    width: 36; height: 46
                    Glyph { anchors.centerIn: parent; symbol: app.dark ? "sun" : "moon"; width: 22 }
                    Hit { onClicked: app.dark = !app.dark }
                }
                Rectangle {
                    width: view.width+50; height: 46; radius: 23; color: app.ink
                    Label {
                        id: view
                        anchors.centerIn: parent; color: app.paper; font.weight: Font.DemiBold
                        text: app.preview ? app.tr2("Return to editor","Zurück zum Editor") : app.tr2("Preview scene","Szene ansehen")
                    }
                    Hit { onClicked: app.page = app.preview ? 0 : 2 }
                }
            }
            Rule { y: 93 }
        }
        Rectangle {
            visible: !app.preview
            y: 94; width: 350; height: 806; color: app.paper
            Small { x: 32; y: 29; text: app.tr2("Layers","Ebenen") }
            Glyph { x: 295; y: 26; symbol: "stack"; width: 21 }
            Column {
                x: 18; y: 65; spacing: 4
                Repeater {
                    model: 4
                    Rectangle {
                        required property int index
                        width: 314; height: 54
                        radius: 9
                        color: !index && app.selected ? app.wash : "transparent"
                        Rectangle {
                            x: 14; y: 8; width: 38; height: 38; radius: 19
                            color: ["#c4dcd2","#f4d6bb","#e9dea7","#c5d7dc"][parent.index]
                            Glyph {
                                anchors.centerIn: parent; width: 20; tint: "#173c36"
                                symbol: ["clock","text","bar","art"][parent.parent.index]
                            }
                        }
                        Label { x: 69; height: 54; text: app.layers[parent.index]; font.weight: Font.Medium; font.pixelSize: 16 }
                        Glyph { x: 277; y: 17; symbol: parent.index === 3 ? "lock" : "eye"; tint: app.quiet }
                        Hit { enabled: !parent.index; onClicked: app.page = 1 }
                    }
                }
            }
            Rule { x: 32; y: 315; width: 286 }
            Small { x: 32; y: 345; text: app.tr2("Properties","Eigenschaften") }
            Serif { x: 32; y: 378; text: app.selected ? app.layers[0] : app.tr2("Canvas","Leinwand") }
            Column {
                x: 32; y: 435
                Entry { name: app.selected ? app.tr2("Source","Quelle") : app.tr2("Width","Breite"); value: app.selected ? app.layers[0] : "1920 px" }
                Entry { name: app.selected ? "X  /  Y" : app.tr2("Height","Höhe"); value: app.selected ? app.box[0] + "  /  " + app.box[1] + " px" : "1080 px" }
                Entry { name: app.selected ? app.tr2("Size","Größe") : app.tr2("Aspect ratio","Seitenverhältnis"); value: app.selected ? app.box[2] + " × " + app.box[3] + " px" : "16:9" }
                Entry { name: app.selected ? app.tr2("Typeface","Schriftart") : app.tr2("Scaling","Skalierung"); value: app.selected ? "Noto Serif" : app.tr2("Fit","Einpassen") }
                Entry { name: app.selected ? app.tr2("Type size","Schriftgröße") : app.tr2("Frame rate","Bildrate"); value: app.selected ? "215 px" : "60 FPS" }
                Entry {
                    visible: app.selected
                    name: app.tr2("Colour","Farbe"); value: "#103F43"
                    Rectangle { x: 181; y: 13; width: 19; height: 19; radius: 10; color: "#103f43"; border.color: app.quiet }
                }
                Entry { visible: app.selected; name: app.tr2("Format","Format"); value: "hh:mm:ss" }
            }
        }
        Item {
            visible: !app.preview
            x: 350; y: 94; width: 1090; height: 806
            Hit { cursorShape: Qt.ArrowCursor; onClicked: app.page = 0 }
            Row {
                x: 55; y: 51; spacing: 35
                Action { icon: "add"; caption: app.tr2("Add element","Element hinzufügen") }
                Action { icon: "middle"; caption: app.tr2("Align","Ausrichten") }
                Action { icon: "snap"; caption: app.tr2("Snap","Einrasten") }
            }
            Row {
                anchors.right: parent.right; anchors.rightMargin: 55; y: 51; spacing: 28
                Glyph { symbol: "undo"; width: 22 }
                Glyph { symbol: "undo"; width: 22; opacity: .45; transform: Scale { origin.x: 11; xScale: -1 } }
            }
            Rule { y: 101; x: 55; width: 980; color: app.quiet; opacity: .4 }
            Small { x: 55; y: 736; text: app.tr2("Canvas","Leinwand") + "   /   1920 × 1080" }
            Row {
                x: 916; y: 733; spacing: 19
                Label { text: "−" }
                Label { text: "51 %"; font.weight: Font.DemiBold }
                Label { text: "+" }
            }
        }
        Repeater {
            model: 5
            Rectangle {
                required property int index
                x: painting.x - index*2; y: painting.y + 5 + index
                width: painting.width + index*4; height: painting.height + index
                color: "#071d261d"
            }
        }
        Scene {
            id: painting
            x: app.preview ? 44 : 405; y: app.preview ? 116 : 235
            width: app.preview ? 1352 : 980
        }
    }
}
