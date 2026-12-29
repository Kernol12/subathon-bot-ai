// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/review_model.hpp"

namespace subathon::desktop {

ReviewModel::ReviewModel(std::function<QTimeZone()>) {}
ReviewModel::~ReviewModel() = default;
void ReviewModel::bind(ConnectionModel &, LoginModel &, ReviewTransport &) {}
void ReviewModel::detach() {}
bool ReviewModel::offered() const { return false; }
QString ReviewModel::statusId() const { return {}; }
QVariantList ReviewModel::rows() const { return {}; }
bool ReviewModel::canRefresh() const { return false; }
bool ReviewModel::canNext() const { return false; }
void ReviewModel::enter() {}
void ReviewModel::leave() {}
void ReviewModel::refresh() {}
void ReviewModel::next() {}

} // namespace subathon::desktop
