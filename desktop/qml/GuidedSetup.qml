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
        ? ["guided.blockers", ...model.blockerIds] : []
    visible: hasBody || !!notice
    spacing: 8

    component Caption: Label {
        width: setup.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
    }

    component Pair: Row {
        id: pair
        required property string titleId
        property string valueId: ""
        property string literal: ""
        property bool heading: false
        spacing: 12
        width: setup.width
        Caption {
            width: (pair.width - pair.spacing) * 0.48
            text: qsTrId(pair.titleId)
            font.bold: pair.heading
        }
        Caption {
            width: (pair.width - pair.spacing) * 0.52
            text: pair.valueId ? qsTrId(pair.valueId) : pair.literal
        }
    }
    component Step: Pair {
        topPadding: 6
        heading: true
    }

    Row {
        visible: setup.hasBody
        spacing: 8
        Caption {
            width: setup.width - toggle.width - parent.spacing
            anchors.verticalCenter: parent.verticalCenter
            font.bold: true
            text: setup.started ? qsTrId("guided.started") : qsTrId("guided.title")
        }
        Button {
            id: toggle
            objectName: "setupToggle"
            text: setup.model?.expanded ? qsTrId("guided.hide") : qsTrId("guided.show")
            onClicked: setup.model.toggle()
        }
    }
    Caption {
        visible: !!setup.notice
        text: setup.notice ? qsTrId(setup.notice) : ""
    }
    Column {
        visible: setup.hasBody && !!setup.model?.expanded
        spacing: 6
        Caption { text: qsTrId("guided.resume") }
        Column {
            visible: setup.valid
            spacing: 6
            Caption { visible: !setup.started; text: qsTrId("guided.reminders") }
            Caption { text: qsTrId("guided.lock") }
            Caption { text: qsTrId("guided.file_help") }
            Button {
                objectName: "consoleJump"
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
            Pair { titleId: "provider.configured"; valueId: setup.facts.twitch ?? "" }
            Pair { titleId: "provider.linked"; valueId: setup.facts.linked ?? "" }
            Caption { text: qsTrId("provider.streamelements") }
            Pair { titleId: "provider.configured"; valueId: setup.facts.elements ?? "" }
            Pair { titleId: "provider.stored"; valueId: setup.facts.stored ?? "" }
            Caption { text: qsTrId("guided.token") }
            Step { titleId: "guided.timer"; valueId: "guided.done" }
            Caption { text: qsTrId("guided.file") }
            Pair { titleId: "guided.initial"; literal: setup.facts.initial ?? "" }
            Pair { titleId: "guided.maximum"; literal: setup.facts.maximum || qsTrId("guided.unlimited") }
            Step { titleId: "guided.rules"; valueId: setup.facts.ruleState ?? "" }
            Caption { text: qsTrId("guided.file") }
            Pair { titleId: "guided.definitions"; literal: setup.facts.rules ?? "" }
            Step { titleId: "milestone.title"; valueId: setup.facts.targetState ?? "" }
            Caption { text: qsTrId("guided.file") }
            Pair { titleId: "guided.targets"; literal: setup.facts.targets ?? "" }
            Step { titleId: "guided.scene"; valueId: "guided.later" }
            Caption { text: qsTrId("guided.overlay") }
            Step { titleId: "guided.simulation"; valueId: "guided.later" }
        }

        Column {
            visible: setup.trial
            spacing: 6
            Caption { font.bold: true; text: qsTrId("guided.trial") }
            Caption { text: qsTrId("guided.synthetic") }
            Caption { text: qsTrId("guided.excludes") }
            Row {
                spacing: 10
                Label {
                    text: qsTrId("guided.bits")
                    anchors.verticalCenter: parent.verticalCenter
                    textFormat: Text.PlainText
                }
                TextField {
                    objectName: "trialBits"
                    width: 132
                    maximumLength: 2147483647
                    readOnly: !!setup.model?.pending
                    text: setup.model?.bits ?? ""
                    onTextEdited: setup.model.edit(text)
                    Accessible.name: qsTrId("guided.bits")
                }
                Button {
                    objectName: "runTrial"
                    enabled: !setup.model?.pending
                    text: qsTrId("guided.run")
                    onClicked: setup.model.submit()
                }
            }
        }
        Caption {
            visible: !!setup.model?.trialId
            text: setup.model?.trialId ? qsTrId(setup.model.trialId) : ""
        }
        Column {
            visible: !!setup.figures.bits
            spacing: 6
            Caption { font.bold: true; text: qsTrId("guided.result") }
            Pair { titleId: "guided.bits"; literal: setup.figures.bits ?? "" }
            Pair { titleId: "guided.matched"; literal: setup.figures.matched ?? "" }
            Pair { titleId: "guided.change"; literal: setup.figures.change ?? "" }
            Pair { titleId: "guided.after"; literal: setup.figures.after ?? "" }
            Pair { titleId: "guided.score"; literal: setup.figures.score ?? "" }
            Pair { titleId: "guided.limited"; valueId: setup.figures.limited ?? "" }
        }
        Step { visible: setup.valid; titleId: "timer.action.start"; valueId: setup.facts.start ?? "" }
        Column {
            visible: setup.valid && !setup.started && !setup.blockers.length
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
