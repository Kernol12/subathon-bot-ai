// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rule_editor_model.hpp"

namespace subathon::desktop {

RuleEditorModel::RuleEditorModel(QObject *parent) : QObject(parent) {}

void RuleEditorModel::acceptSnapshot(const RuleEditorSnapshot &snapshot) {
    if (view_ == snapshot)
        return;
    view_ = snapshot;
    emit changed();
}

std::optional<RuleEditorSnapshot> RuleEditorModel::view() const { return view_; }

} // namespace subathon::desktop
