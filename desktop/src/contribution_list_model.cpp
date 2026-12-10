// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/contribution_list_model.hpp"

namespace subathon::desktop {

ContributionListModel::ContributionListModel(QObject *parent) : QObject(parent) {}

void ContributionListModel::acceptSnapshot(const QList<ContributionDetail> &) {}

QList<ContributionSummary> ContributionListModel::rows() const { return {}; }

std::optional<ContributionDetail> ContributionListModel::detail(const QString &) const {
    return std::nullopt;
}

} // namespace subathon::desktop
