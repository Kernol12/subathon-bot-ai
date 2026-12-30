// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: setup
    objectName: "guidedSetup"
    required property var model
    required property bool timerVisible
    required property bool canStart
    required property bool providerFacts
    property bool timeOffered: false // the page Time is
    property bool targetsOffered: false // the saved milestones are
    required property Item guide
    signal showGuide()

    readonly property var facts: model?.status ?? ({})
    readonly property var figures: model?.result ?? ({})
    readonly property string notice: model?.statusId ?? ""
    readonly property bool valid: !!facts.start
    readonly property bool started: facts.start === "guided.done"
    readonly property bool trial: !!model?.offered
    readonly property bool hasBody: valid || (trial && notice !== "guided.checking")
    readonly property var blockers: model?.blockerIds.length
        ? ["guided.blockers", ...model.blockerIds.map(id => timeOffered && id === "guided.deadline" ? "time.deadline" : id)] : []
    readonly property bool offered: hasBody || !!notice
    readonly property bool open: hasBody && !!model?.expanded
    visible: offered
    spacing: 10

    component Caption: Label {
        width: parent.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 14
    }
    component Heading: Caption {
        font.pixelSize: 18
        font.bold: true
    }

    component Pair: Row {
        id: pair
        required property string titleId
        property string valueId: ""
        property string literal: ""
        property bool heading: false
        spacing: 12
        width: parent.width
        Caption {
            width: (pair.width - pair.spacing) * 0.48
            text: qsTrId(pair.titleId)
            font.bold: pair.heading
            font.pixelSize: pair.heading ? 16 : 14
        }
        Caption {
            width: (pair.width - pair.spacing) * 0.52
            text: pair.valueId ? qsTrId(pair.valueId) : pair.literal
            font.pixelSize: pair.heading ? 16 : 14
        }
    }
    component Step: Pair {
        topPadding: 10
        heading: true
    }

    Row {
        visible: setup.hasBody
        spacing: 14
        Heading {
            width: setup.width - toggle.width - parent.spacing
            anchors.verticalCenter: parent.verticalCenter
            text: setup.started ? qsTrId("guided.started") : qsTrId("guided.title")
        }
        OrbitButton {
            id: toggle
            compact: true
            primary: false
            objectName: "setupToggle"
            text: setup.model?.expanded ? qsTrId("guided.hide") : qsTrId("guided.show")
            onClicked: setup.model.toggle()
        }
    }
    Caption {
        visible: !!setup.notice
        font.pixelSize: 16
        text: setup.notice ? qsTrId(setup.notice) : ""
    }
    Column {
        visible: setup.open
        width: parent.width
        spacing: 8
        Caption { text: qsTrId("guided.resume") }
        Column {
            visible: setup.valid
            width: parent.width
            spacing: 6
            Caption { visible: !setup.started; text: qsTrId("guided.reminders") }
            Caption { text: qsTrId("guided.lock") }
            Caption {
                visible: !(setup.timeOffered && setup.targetsOffered)
                text: qsTrId(setup.targetsOffered ? "milestone.file_time" : setup.timeOffered ? "time.file" : "guided.file_help")
            }
            OrbitButton {
                objectName: "consoleJump"
                compact: true
                primary: false
                visible: !!setup.guide
                text: qsTrId("guided.jump")
                onClicked: setup.showGuide()
            }
            Caption { visible: !setup.guide; text: qsTrId("guided.no_guide") }

            Step { titleId: "guided.owner"; valueId: "guided.done" }
            Caption { text: qsTrId("guided.signed_in") }
            Step { titleId: "guided.url"; valueId: "guided.done" }
            Caption { text: qsTrId("guided.address") }
            Step { titleId: "guided.language"; valueId: "guided.later" }
            Caption { text: qsTrId("guided.local") }
            Step { titleId: "guided.zone"; valueId: "guided.later" }
            Step { titleId: "guided.currency"; valueId: "guided.done" }
            Caption { text: setup.facts.currency ?? "" }
            Caption { text: qsTrId("guided.conversion") }
            Step { titleId: "guided.services"; valueId: setup.facts.services ?? "" }
            Caption { text: qsTrId("guided.link") }
            Caption { visible: setup.providerFacts; text: qsTrId("guided.check") }
            Caption { text: qsTrId("provider.twitch") }
            Pair { titleId: "provider.return_address"; valueId: setup.facts.twitch ?? "" }
            Pair { titleId: "provider.linked"; valueId: setup.facts.linked ?? "" }
            Caption { text: qsTrId("provider.streamelements") }
            Pair { titleId: "provider.configured"; valueId: setup.facts.elements ?? "" }
            Pair { titleId: "provider.stored"; valueId: setup.facts.stored ?? "" }
            Caption { text: qsTrId("guided.token") }
            Step { titleId: "guided.timer"; valueId: "guided.done" }
            Caption { text: qsTrId(setup.timeOffered ? "time.source" : "guided.file") }
            Pair { titleId: "guided.initial"; literal: setup.facts.initial ?? "" }
            Pair { titleId: "guided.maximum"; literal: setup.facts.maximum || qsTrId("guided.unlimited") }
            Step { titleId: "guided.rules"; valueId: setup.facts.ruleState ?? "" }
            Caption { text: qsTrId("rules.source") }
            Pair { titleId: "guided.definitions"; literal: setup.facts.rules ?? "" }
            Step { titleId: "milestone.title"; valueId: setup.facts.targetState ?? "" }
            Caption { text: qsTrId(setup.targetsOffered ? "milestone.source" : "guided.file") }
            Pair { titleId: "guided.targets"; literal: setup.facts.targets ?? "" }
            Step { titleId: "guided.scene"; valueId: "guided.later" }
            Caption { text: qsTrId("guided.overlay") }
            Step { titleId: "guided.simulation"; valueId: "guided.later" }
        }

        // The trial and its outcome, apart from the live steps.
        OrbitCard {
            visible: setup.trial || !!setup.model?.trialId
            width: parent.width
            side: 20
            rim: 18
            color: palette.base
            Column {
                visible: setup.trial
                width: parent.width
                spacing: 6
                Heading { text: qsTrId("guided.trial") }
                Caption { text: qsTrId(setup.timeOffered ? "time.trial" : "guided.synthetic") }
                Caption { text: qsTrId("guided.excludes") }
            }
            Row {
                visible: setup.trial
                spacing: 10
                Caption {
                    width: implicitWidth
                    text: qsTrId("guided.bits")
                    anchors.verticalCenter: parent.verticalCenter
                }
                TextField {
                    id: bits
                    objectName: "trialBits"
                    width: 140
                    height: 48
                    leftPadding: 15
                    rightPadding: 15
                    font.pixelSize: 16
                    maximumLength: 2147483647
                    readOnly: !!setup.model?.pending
                    text: setup.model?.bits ?? ""
                    onTextEdited: setup.model.edit(text)
                    // As in OrbitField: set by an assistive tool.
                    onTextChanged: if (setup.model && text !== setup.model.bits) textEdited()
                    Accessible.name: qsTrId("guided.bits")
                    background: Rectangle {
                        radius: 6
                        color: palette.base
                        border.width: bits.activeFocus ? 2 : 1
                        border.color: bits.activeFocus ? palette.highlight : palette.mid
                    }
                }
                OrbitButton {
                    objectName: "runTrial"
                    // Once the timer has started, its own actions are the primary ones.
                    primary: !setup.started
                    enabled: !setup.model?.pending
                    text: qsTrId("guided.run")
                    onClicked: setup.model.submit()
                }
            }
            Caption {
                visible: !!setup.model?.trialId
                font.pixelSize: 16
                text: setup.model?.trialId ? qsTrId(setup.model.trialId) : ""
            }
            Column {
                visible: !!setup.figures.bits
                width: parent.width
                spacing: 6
                Caption { font.bold: true; font.pixelSize: 16; text: qsTrId("guided.result") }
                Pair { titleId: "guided.bits"; literal: setup.figures.bits ?? "" }
                Pair { titleId: "guided.matched"; literal: setup.figures.matched ?? "" }
                Pair { titleId: "guided.change"; literal: setup.figures.change ?? "" }
                Pair { titleId: "guided.after"; literal: setup.figures.after ?? "" }
                Pair { titleId: "guided.score"; literal: setup.figures.score ?? "" }
                Pair { titleId: "guided.limited"; valueId: setup.figures.limited ?? "" }
            }
        }
        Step { visible: setup.valid; titleId: "timer.action.start"; valueId: setup.facts.start ?? "" }
        Column {
            visible: setup.valid && !setup.started && !setup.blockers.length
            width: parent.width
            spacing: 6
            Caption { text: qsTrId("guided.blockers"); font.bold: true }
            Caption { text: qsTrId("guided.clear") }
            Caption {
                text: !setup.timerVisible ? qsTrId("guided.no_timer")
                    : setup.canStart ? qsTrId("guided.start") : qsTrId("guided.disabled")
            }
        }
    }
}
