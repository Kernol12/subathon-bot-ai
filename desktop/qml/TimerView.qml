// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: panel
    objectName: "timerPanel"
    property var blockerIds: []
    required property var model
    visible: !!model && model.visible
    width: 460
    spacing: 8

    Row {
        spacing: 12
        Label {
            objectName: "timerStatus"
            text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
            font.bold: true
        }
        Label {
            visible: panel.model?.statusId !== "timer.status.grace"
            text: panel.model?.phaseId ? qsTrId(panel.model.phaseId) : ""
        }
    }
    Label {
        objectName: "timerCountdown"
        text: panel.model?.countdownText ?? ""
        visible: text.length > 0
        width: panel.width
        font.family: "monospace"
        font.pixelSize: 36
        fontSizeMode: Text.HorizontalFit
    }
    Repeater {
        model: panel.model?.reasonIds ?? []
        Label { required property string modelData; text: qsTrId(modelData) }
    }
    Repeater {
        model: panel.blockerIds
        Label {
            required property string modelData
            width: panel.width
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: qsTrId(modelData)
        }
    }
    Row {
        spacing: 8
        Button {
            objectName: "timerStart"
            text: qsTrId("timer.action.start")
            enabled: !!panel.model?.canStart
            onClicked: panel.model.start()
        }
        Button {
            objectName: "timerPause"
            text: qsTrId("timer.action.pause")
            enabled: !!panel.model?.canPause
            onClicked: panel.model.pause()
        }
        Button {
            objectName: "timerResume"
            text: qsTrId("timer.action.resume")
            enabled: !!panel.model?.canResume
            onClicked: panel.model.resume()
        }
        Button {
            objectName: "timerRetry"
            text: qsTrId("timer.action.retry")
            visible: enabled
            enabled: !!panel.model?.canRetry
            onClicked: panel.model.retry()
        }
    }
    Label {
        objectName: "timerMessage"
        width: panel.width
        wrapMode: Text.WordWrap
        text: panel.model?.commandMessageId ? qsTrId(panel.model.commandMessageId) : ""
        visible: text.length > 0
    }
    Label {
        width: panel.width
        wrapMode: Text.WordWrap
        text: panel.model?.readErrorId ? qsTrId(panel.model.readErrorId) : ""
        visible: text.length > 0
    }
}
