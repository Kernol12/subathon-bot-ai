// SPDX-License-Identifier: GPL-3.0-or-later
#include "milestone_read.hpp"
#include "public_reply.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <new>

namespace subathon::server::program::milestone {
namespace {
// P §2, with 64 entries and 256-byte references. Validate before handing off any bytes.
constexpr std::size_t maximum_body = 37797;
static_assert(maximum_body <= 65536);

QString hex(const std::string &ref) {
    return QString::fromLatin1(QByteArray::fromStdString(ref).toHex());
}

std::string encode(const ServerFileMilestones &track, const core::MilestoneProgressionData &data) {
    QJsonArray targets;
    for (const auto &target : track.targets)
        targets.append(
            QJsonObject{{"milestone_ref", hex(target.milestone_ref)},
                        {"target_micro_points", QString::number(target.target_micro_points)}});
    const auto &projection = data.projection;
    QJsonValue remaining(QJsonValue::Null), interval(QJsonValue::Null);
    if (projection.remaining_micro_points)
        remaining = QString::number(*projection.remaining_micro_points);
    if (projection.interval) {
        const auto &i = *projection.interval;
        interval = QJsonObject{{"earned_micro_points", QString::number(i.earned_micro_points)},
                               {"span_micro_points", QString::number(i.span_micro_points)}};
    }
    const QJsonObject body{
        {"track_ref", hex(data.track_ref)},
        {"score_micro_points", QString::number(data.score_micro_points)},
        {"milestones", targets},
        {"completed_count", QString::number(data.completed_prefix.size())},
        {"deficit_micro_points", QString::number(projection.track_deficit_micro_points)},
        {"remaining_micro_points", remaining},
        {"interval", interval}};
    return QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
}
} // namespace

Reply project(const ServerFileConfiguration *file, const ApplicationStateSnapshot &head,
              const Source &source) {
    auto failure = public_reply::failure(503, "unavailable");
    if (!file)
        return failure;
    try {
        if (const auto data = progression(*file, head, source)) {
            auto body = encode(file->milestones, *data);
            if (!body.empty() && body.size() <= maximum_body)
                return {200,
                        {public_reply::no_store, public_reply::json, public_reply::nosniff},
                        std::move(body)};
        }
    } catch (const std::bad_alloc &) {
        // The failure body is already allocated.
    }
    return failure;
}
} // namespace subathon::server::program::milestone
