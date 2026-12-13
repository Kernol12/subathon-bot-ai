// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/contribution_list_model.hpp"

namespace subathon::desktop {

ContributionListModel::ContributionListModel(QObject *parent) : QObject(parent) {}

// Keep the server observation together so rows and details use the same snapshot.
void ContributionListModel::acceptSnapshot(const QList<ContributionDetail> &sample) {
    if (sample_ == sample)
        return;
    sample_ = sample;
    emit changed();
}

QList<ContributionSummary> ContributionListModel::rows() const {
    QList<ContributionSummary> summaries;
    summaries.reserve(sample_.size());
    for (const auto &contribution : sample_)
        summaries.append(contribution.summary);
    return summaries;
}

std::optional<ContributionDetail> ContributionListModel::detail(const QString &id) const {
    for (const auto &contribution : sample_) {
        if (contribution.summary.id == id)
            return contribution;
    }
    return std::nullopt;
}

} // namespace subathon::desktop
