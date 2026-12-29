// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/restore_model.hpp"

namespace subathon::desktop {

RestoreModel::RestoreModel(std::function<QTimeZone()>) {}
RestoreModel::~RestoreModel() = default;
void RestoreModel::bind(ConnectionModel &, LoginModel &, RestoreTransport &) {}
void RestoreModel::detach() {}
bool RestoreModel::offered() const { return false; }
QString RestoreModel::statusId() const { return {}; }
QString RestoreModel::noticeId() const { return {}; }
QVariantMap RestoreModel::facts() const { return {}; }
bool RestoreModel::canAsk() const { return false; }
bool RestoreModel::asking() const { return false; }
bool RestoreModel::canCheck() const { return false; }
void RestoreModel::enter() {}
void RestoreModel::ask() {}
void RestoreModel::dismiss() {}
void RestoreModel::confirm() {}
void RestoreModel::check() {}

} // namespace subathon::desktop
