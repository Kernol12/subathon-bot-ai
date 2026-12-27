// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The countdown on its dial, inside the card of the page Timer. Everything longer stands below:
// pause reasons and start blockers before the actions, their outcome after them.
Column {
    id: panel
    objectName: "timerPanel"
    property var blockerIds: []
    property var facts: ({}) // of the guided setup, empty without a present read
    property string twitchHint: "" // what a Start now means for Twitch
    required property var model
    // What the dial shows, from two reads after the first Start. phaseId announces every change of
    // the timer, and is empty before the Start and without a present read.
    readonly property int sweep: facts.start === "guided.done" && model?.phaseId ? model.sweepOf(facts.maximumMs) : -1
    required property bool dark
    required property color warn
    property real dialSize: 460
    readonly property real zoom: dialSize / 460
    width: 500
    spacing: 10

    component Line: Label {
        width: parent.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 16
    }
    component Notes: Column {
        width: panel.width
        spacing: 6
    }
    component Action: OrbitButton {
        id: action
        property bool pauses: false
        readonly property real room: width - contentItem.implicitWidth - 22
        compact: true
        width: (panel.width - 2 * 6) / 3
        horizontalPadding: 10
        leftPadding: mark.visible ? 32 : 10
        // A small play or pause mark where the text leaves room for it.
        Canvas {
            id: mark
            readonly property color ink: action.contentItem.color
            x: action.room / 2
            y: (action.height - height) / 2
            width: 12
            height: 14
            visible: action.room >= 20
            Accessible.ignored: true
            renderTarget: Canvas.Image
            onInkChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.fillStyle = ink
                if (action.pauses) {
                    ctx.fillRect(0, 0, 4, 14)
                    ctx.fillRect(8, 0, 4, 14)
                    return
                }
                ctx.moveTo(0, 0)
                ctx.lineTo(12, 7)
                ctx.lineTo(0, 14)
                ctx.fill()
            }
        }
    }

    Item {
        anchors.horizontalCenter: parent.horizontalCenter
        width: panel.dialSize
        height: panel.dialSize
        OrbitDial {
            objectName: "timerDial"
            anchors.fill: parent
            dark: panel.dark
            sweep: panel.sweep
        }
        // Narrow enough for the round face at every size; a long status wraps.
        Column {
            anchors.centerIn: parent
            width: panel.dialSize * 0.68
            spacing: 4
            Line {
                visible: text.length > 0 && panel.model?.statusId !== "timer.status.grace"
                text: panel.model?.phaseId ? qsTrId(panel.model.phaseId) : ""
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 13
                font.weight: Font.DemiBold
                color: palette.placeholderText
            }
            Label {
                id: time
                objectName: "timerCountdown"
                anchors.horizontalCenter: parent.horizontalCenter
                text: panel.model?.countdownText ?? ""
                visible: text.length > 0
                font.bold: true
                font.pixelSize: Math.floor(70 * panel.zoom * Math.min(1, 300 / Math.max(1, full.advanceWidth)))
                font.letterSpacing: -2 * panel.zoom
                TextMetrics {
                    id: full
                    text: time.text
                    font.family: time.font.family
                    font.bold: true
                    font.pixelSize: 70
                    font.letterSpacing: -2
                }
            }
            Line {
                objectName: "timerStatus"
                anchors.horizontalCenter: parent.horizontalCenter
                width: panel.dialSize * 0.55
                text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: !time.visible ? 24 : panel.zoom < 0.8 ? 15 : 18
                font.weight: Font.DemiBold
                color: panel.model?.statusId === "timer.status.running" ? palette.link
                     : panel.model?.statusId === "timer.status.paused" ? panel.warn : palette.windowText
            }
            // Not in the grace period, when the digits show another time.
            Line {
                objectName: "timerMaximum"
                anchors.horizontalCenter: parent.horizontalCenter
                width: panel.dialSize * 0.55
                visible: text.length > 0
                text: panel.sweep >= 0 && panel.model?.phaseId === "timer.phase.main"
                      ? qsTrId("timer.maximum").replace("{duration}", panel.facts.maximum.replace(/^(\d+:\d\d):00$/, "$1")) : ""
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 13
                color: palette.placeholderText
                Accessible.name: text
            }
        }
    }
    Notes {
        visible: (panel.model?.reasonIds.length ?? 0) + panel.blockerIds.length > 0
        Repeater {
            model: panel.model?.reasonIds ?? []
            Line { required property string modelData; text: qsTrId(modelData) }
        }
        Repeater {
            model: panel.blockerIds
            Line {
                required property string modelData
                required property int index
                font.bold: index === 0
                text: qsTrId(modelData)
            }
        }
    }
    Line {
        objectName: "timerTwitchHint"
        visible: text.length > 0
        text: panel.twitchHint
        Accessible.name: text
    }
    Row {
        spacing: 6
        Action {
            objectName: "timerStart"
            text: qsTrId("timer.action.start")
            enabled: !!panel.model?.canStart
            onClicked: panel.model.start()
        }
        Action {
            pauses: true
            objectName: "timerPause"
            text: qsTrId("timer.action.pause")
            enabled: !!panel.model?.canPause
            onClicked: panel.model.pause()
        }
        Action {
            objectName: "timerResume"
            text: qsTrId("timer.action.resume")
            enabled: !!panel.model?.canResume
            onClicked: panel.model.resume()
        }
    }
    OrbitButton {
        objectName: "timerRetry"
        width: panel.width
        text: qsTrId("timer.action.retry")
        visible: enabled
        enabled: !!panel.model?.canRetry
        onClicked: panel.model.retry()
    }
    Notes {
        visible: !!panel.model?.commandMessageId || !!panel.model?.readErrorId
        Line {
            objectName: "timerMessage"
            text: panel.model?.commandMessageId ? qsTrId(panel.model.commandMessageId) : ""
            visible: text.length > 0
        }
        Line {
            text: panel.model?.readErrorId ? qsTrId(panel.model.readErrorId) : ""
            visible: text.length > 0
            color: palette.linkVisited
        }
    }
}
