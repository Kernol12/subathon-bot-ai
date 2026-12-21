// SPDX-License-Identifier: GPL-3.0-or-later
#include "timer_lifecycle_json.hpp"
#include "http_json.hpp"

#include <QJsonArray>
#include <QTimeZone>

#include <limits>

namespace subathon::desktop::timer_json {
namespace {

bool json(const HttpReply &reply) {
    return http_json::hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive);
}

std::optional<qint64> signed64(const QJsonValue &value) {
    const auto text = value.toString();
    bool ok = false;
    const auto number = text.toLongLong(&ok);
    if (!ok || QString::number(number) != text)
        return std::nullopt;
    return number;
}

// The wire order is significant. Keep the exact reason alongside its projector category.
bool decodeReasons(const QJsonArray &array, Observation &result) {
    static const QStringList names{"manual",          "schedule",
                                   "stream_offline",  "designated_client_disconnected",
                                   "recovery_review", "stream_status_unknown"};
    constexpr TimerHold holds[]{TimerHold::Manual,   TimerHold::Scheduled,
                                TimerHold::Offline,  TimerHold::ClientDisconnect,
                                TimerHold::Recovery, TimerHold::Other};
    auto &set = result.sample.holds.emplace();
    qsizetype previous = -1;
    for (const auto &entry : array) {
        const auto index = names.indexOf(entry.toString());
        if (index <= previous)
            return false;
        previous = index;
        set.insert(holds[index]);
        result.reasons.append("timer.reason." + names.at(index));
    }
    return true;
}

} // namespace

std::optional<Observation> observation(const HttpReply &reply) {
    if (reply.status != 200 || !json(reply))
        return std::nullopt;
    const auto object = http_json::strictObject(reply.body);
    if (!object || !http_json::hasExactMembers(*object, {"lifecycle", "phase", "main_ms",
                                                         "grace_ms", "awaiting_confirmation",
                                                         "pause_reasons", "observed_utc_ms"}))
        return std::nullopt;
    const auto waiting = object->value("awaiting_confirmation");
    const auto reasons = object->value("pause_reasons");
    Observation result;
    if (!waiting.isBool() || !reasons.isArray() || !decodeReasons(reasons.toArray(), result))
        return std::nullopt;

    auto &sample = result.sample;
    sample.waitingForFinishConfirmation = waiting.toBool();
    const auto lifecycle = object->value("lifecycle").toString();
    const auto phase = object->value("phase");
    const auto main = object->value("main_ms");
    const auto grace = object->value("grace_ms");
    const auto utc = object->value("observed_utc_ms");
    if (lifecycle == u"ready") {
        if (!phase.isNull() || !main.isNull() || !grace.isNull() || !utc.isNull() ||
            waiting.toBool() || !result.reasons.isEmpty())
            return std::nullopt;
        sample.lifecycle = TimerLifecycle::Ready;
        return result;
    }

    const auto mainMs = signed64(main);
    const auto graceMs = signed64(grace);
    result.utcMs = signed64(utc);
    if ((lifecycle != u"active" && lifecycle != u"finished") ||
        (phase.toString() != u"main" && phase.toString() != u"grace") || !mainMs || *mainMs < 0 ||
        !graceMs || *graceMs < 0 || !result.utcMs)
        return std::nullopt;
    sample.lifecycle = lifecycle == u"active" ? TimerLifecycle::Active : TimerLifecycle::Finished;
    sample.phase = phase.toString() == u"main" ? TimerPhase::Main : TimerPhase::Grace;
    sample.remainingMain = TimerDuration(*mainMs);
    sample.remainingGrace = TimerDuration(*graceMs);
    // Keep the signed observation key even outside the representable UTC calendar.
    if (*result.utcMs != std::numeric_limits<qint64>::min()) {
        const auto date = QDateTime::fromMSecsSinceEpoch(*result.utcMs, QTimeZone::UTC);
        if (date.isValid() && date.toMSecsSinceEpoch() == *result.utcMs)
            sample.observationUtc = date;
    }
    return result;
}

QString readError(const HttpReply &reply) {
    if (reply.status == 403)
        return QStringLiteral("timer.error.denied");
    if (reply.status == 503 && json(reply) && http_json::failureCode(reply) == u"unavailable")
        return QStringLiteral("timer.error.unavailable");
    return QStringLiteral("timer.error.protocol");
}

QString commandMessage(TimerTransport::Kind kind, const HttpReply &reply) {
    if (reply.status == 403)
        return QStringLiteral("timer.command.denied");
    if (!json(reply))
        return {};
    if (reply.status >= 400 && reply.status < 500) {
        const auto code = http_json::failureCode(reply);
        // Only a recognized HTTP §4 refusal settles the attempt.
        if ((reply.status == 400 && (code == u"invalid_encoding" || code == u"invalid_json" ||
                                     code == u"invalid_primitive")) ||
            ((reply.status == 404 || reply.status == 405 || reply.status == 406 ||
              reply.status == 415) &&
             code == u"invalid_primitive") ||
            ((reply.status == 413 || reply.status == 431) && code == u"resource_limit"))
            return QStringLiteral("timer.command.failed");
        return {};
    }
    if (reply.status != 200)
        return {};
    const auto object = http_json::strictObject(reply.body);
    if (!object || !http_json::hasExactMembers(*object, {"disposition"}))
        return {};
    const auto value = object->value("disposition").toString();
    static const QStringList start{"started", "already_started", "deadline_reached"};
    static const QStringList manual{"applied", "unchanged", "not_started", "finished"};
    const auto &allowed = kind == TimerTransport::Kind::Start ? start : manual;
    return allowed.contains(value) ? "timer.command." + value : QString{};
}

} // namespace subathon::desktop::timer_json
