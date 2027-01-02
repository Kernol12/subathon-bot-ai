// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The exchange rates of the server (#2108), with the lines of the page Held support. Commands stands above them.
Column {
    id: panel
    objectName: "ratesPanel"
    required property var model
    signal turned() // Something else is shown, or nothing.
    spacing: 14

    component Choice: OrbitButton {
        required property Item host // which hears that the button is locked or went away and had the focus
        compact: true
        primary: false
        onEnabledChanged: {
            if (!enabled && focus) {
                focus = false
                host.abandoned()
            }
        }
    }
    // Reads again, chooses the only source or fetches, and says what became of that. Without a clear answer
    // the last two are locked where they stand, and the same command can be sent again below.
    component Commands: Column {
        id: commands
        objectName: "ratesCommands"
        required property var model
        readonly property string revision: model?.revision ?? "" // "0" before the first choice
        signal abandoned() // A button is locked or went away and had the focus.
        spacing: 14

        // First, so that no other button ever comes up under a second click.
        Choice { objectName: "ratesCheck"; host: commands; enabled: visible && !!commands.model?.canCheck; text: qsTrId("rates.check"); onClicked: commands.model.check() }
        ReviewView.Line { width: parent.width; visible: commands.revision === "0"; text: qsTrId("rates.pick") }
        Flow {
            width: parent.width
            spacing: 10
            Choice { objectName: "ratesChoose"; host: commands; visible: !!commands.revision; enabled: visible && commands.model.canChoose; text: qsTrId("rates.choose"); onClicked: commands.model.choose() }
            Choice { objectName: "ratesFetch"; host: commands; visible: !["", "0"].includes(commands.revision); enabled: visible && commands.model.canChoose; text: qsTrId("rates.refresh"); onClicked: commands.model.refresh() }
        }
        OrbitCard {
            width: commands.width
            visible: commands.model?.report.length > 0
            slim: true
            Repeater { model: commands.model?.report ?? []; delegate: ReviewView.Fact {} }
            Row {
                visible: !!commands.model?.retryId
                spacing: 12
                ReviewView.Line { id: repeated; anchors.verticalCenter: parent.verticalCenter; text: commands.model?.retryId ? qsTrId(commands.model.retryId) : "" }
                Choice { objectName: "ratesRetry"; host: commands; enabled: visible; text: qsTrId("connection.action.retry"); Accessible.description: repeated.text; onClicked: commands.model.retry() }
            }
        }
    }

    Connections {
        target: panel.model
        enabled: panel.visible
        function onChanged() { panel.turned() }
    }
    ReviewView.Line {
        width: parent.width
        visible: text.length > 0
        text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
    }
    OrbitCard {
        width: panel.width
        visible: panel.model?.rows.length > 0
        slim: true
        Repeater {
            // A value and what it means stand side by side.
            model: (panel.model?.rows ?? []).map(line => line.text && line.word ? {caption: line.caption, word: "", text: line.text + " · " + qsTrId(line.word)} : line)
            delegate: ReviewView.Fact {}
        }
    }
}
