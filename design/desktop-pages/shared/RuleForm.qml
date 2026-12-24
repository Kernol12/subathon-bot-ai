// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The chosen rule, read from top to bottom: when, if, then.
ColumnLayout {
    id: form
    readonly property var rule: Mock.rules[Mock.rule]
    spacing: 12
    Toggle {
        label: Mock.t("Rule is on", "Regel ist eingeschaltet")
        hint: Mock.t("Changes apply to support that arrives after saving.", "Änderungen gelten für Unterstützung, die nach dem Speichern eintrifft.")
        on: form.rule.on
    }
    Hairline {}
    component Step: ColumnLayout {
        id: step
        property string caption
        property string value
        property string more
        Layout.fillWidth: true
        spacing: 6
        Txt { group: true; Layout.fillWidth: true; text: step.caption }
        Pick { choices: [step.value] }
        Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: step.more }
    }
    Step { caption: Mock.t("When", "Wenn"); value: form.rule.trigger }
    Step { caption: Mock.t("If", "Falls"); value: form.rule.condition }
    Step { caption: Mock.t("Then", "Dann"); value: form.rule.effect }
    Step {
        visible: form.rule.group.length > 0
        caption: Mock.t("Group", "Gruppe")
        value: form.rule.group
        more: Mock.t("Only one rule of this group applies, the one with the highest priority.",
                     "Aus dieser Gruppe gilt nur eine Regel, nämlich die mit der höchsten Priorität.")
    }
    Field { visible: form.rule.group.length > 0; label: Mock.t("Priority", "Priorität"); text: Mock.rule === 2 ? "20" : "10" }
}
