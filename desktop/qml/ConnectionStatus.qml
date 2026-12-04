// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Localized label for one Connection state and, only when Incompatible, the upgrade guidance
// (http-api-v1 §6). Labels come from the shared catalog through qsTrId.
Item {
    property int connectionState: Connection.Connecting

    // Tests-stage stubs (DESKTOP-001A).
    readonly property string label: ""
    readonly property string guidance: ""
}
