// SPDX-License-Identifier: GPL-3.0-or-later
#include "milestone_read.hpp"
#include "public_reply.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringDecoder>
#include <array>
#include <new>

namespace subathon::server::program::milestone {
namespace {
// P §2, with 64 entries and 256-byte references. Validate before handing off any bytes.
// #1793: a name of 160 bytes doubles when every byte is escaped. In the order of Body.
constexpr std::size_t maximum_progress = 37797, maximum_details = maximum_progress + 64 * 384;
constexpr std::array maximum_body{maximum_progress, maximum_details, maximum_progress + 384};
static_assert(maximum_details == 62373 && maximum_details <= 65536);

QString hex(const std::string &ref) {
    return QString::fromLatin1(QByteArray::fromStdString(ref).toHex());
}

// The exact name or null. QString::fromStdString would drop a leading U+FEFF.
QJsonValue name(const ServerFileMilestones &track, std::size_t index) {
    const auto found = index < track.targets.size()
                           ? track.names.find(track.targets[index].milestone_ref)
                           : track.names.end();
    if (found == track.names.end())
        return QJsonValue::Null;
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::ConvertInitialBom);
    return QString(utf8(QByteArrayView(found->second)));
}

std::string encode(const ServerFileMilestones &track, const core::MilestoneProgressionData &data,
                   Body kind, std::span<const std::int64_t> times) {
    QJsonArray targets;
    for (std::size_t i = 0; i < track.targets.size(); ++i) {
        const auto &target = track.targets[i];
        QJsonObject entry{{"milestone_ref", hex(target.milestone_ref)},
                          {"target_micro_points", QString::number(target.target_micro_points)}};
        if (kind == Body::details) {
            entry["name"] = name(track, i);
            entry["reached_utc_ms"] = i < times.size() ? QJsonValue(QString::number(times[i]))
                                                       : QJsonValue(QJsonValue::Null);
        }
        targets.append(entry);
    }
    const auto &projection = data.projection;
    QJsonValue remaining(QJsonValue::Null), interval(QJsonValue::Null);
    if (projection.remaining_micro_points)
        remaining = QString::number(*projection.remaining_micro_points);
    if (projection.interval) {
        const auto &i = *projection.interval;
        interval = QJsonObject{{"earned_micro_points", QString::number(i.earned_micro_points)},
                               {"span_micro_points", QString::number(i.span_micro_points)}};
    }
    QJsonObject body{
        {"track_ref", hex(data.track_ref)},
        {"score_micro_points", QString::number(data.score_micro_points)},
        {"milestones", targets},
        {"completed_count", QString::number(data.completed_prefix.size())},
        {"deficit_micro_points", QString::number(projection.track_deficit_micro_points)},
        {"remaining_micro_points", remaining},
        {"interval", interval}};
    if (kind == Body::label)
        body["next_name"] = name(track, data.completed_prefix.size());
    return QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
}
} // namespace

Reply project(const ServerFileConfiguration *file, const ApplicationStateSnapshot &head,
              const Source &source, Body kind, std::span<const std::int64_t> times) {
    auto failure = public_reply::failure(503, "unavailable");
    if (!file)
        return failure;
    try {
        if (const auto data = progression(*file, head, source)) {
            auto body = encode(file->milestones, *data, kind, times);
            if (!body.empty() && body.size() <= maximum_body[std::size_t(kind)])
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
