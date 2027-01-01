// SPDX-License-Identifier: GPL-3.0-or-later
#include "timer_lifecycle_json.hpp"
#include "http_json.hpp"

#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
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

std::optional<Observation> observation(const HttpReply &reply, TimerTransport::Kind kind) {
    if (reply.status != 200 || !json(reply))
        return std::nullopt;
    auto object = http_json::strictObject(reply.body);
    Observation result;
    if (object && kind != TimerTransport::Kind::Read) {
        QStringList members{"timer", "revision"};
        if (kind == TimerTransport::Kind::DebtRead) {
            members << "time_debt_ms";
            result.debtMs = signed64(object->value("time_debt_ms"));
            if (!result.debtMs || *result.debtMs < 0)
                return std::nullopt;
        }
        static const QRegularExpression form(QRegularExpression::anchoredPattern("[0-9a-f]{66}"));
        result.revision = object->value("revision").toString();
        if (!http_json::hasExactMembers(*object, members) ||
            !form.match(result.revision).hasMatch())
            return std::nullopt;
        object = object->value("timer").toObject();
    }
    if (!object || !http_json::hasExactMembers(*object, {"lifecycle", "phase", "main_ms",
                                                         "grace_ms", "awaiting_confirmation",
                                                         "pause_reasons", "observed_utc_ms"}))
        return std::nullopt;
    const auto waiting = object->value("awaiting_confirmation");
    const auto reasons = object->value("pause_reasons");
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
            waiting.toBool() || !result.reasons.isEmpty() || result.debtMs.value_or(0))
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

Correction correction(const HttpReply &reply, qint64 requestedMs,
                      std::optional<TimerViewModel::RemovalPolicy> policy) {
    using State = TimerViewModel::CorrectionState;
    Correction result;
    if (reply.status != 200) {
        result.message = commandMessage(TimerTransport::Kind::Correction, reply);
        if (!result.message.isEmpty())
            result.state = State::Refused;
        else if (reply.status == 409 && json(reply) && http_json::failureCode(reply) == u"conflict")
            result.state = State::Conflict;
        return result;
    }
    const auto object =
        http_json::successObject(reply, {"disposition", "prerequisite", "adjustment", "warning"});
    const auto amounts = object["adjustment"].toObject();
    const auto main = signed64(amounts["main_adjustment_ms"]),
               repaid = signed64(amounts["debt_repaid_ms"]),
               added = signed64(amounts["debt_added_ms"]),
               limited = signed64(amounts["cap_limited_ms"]),
               unapplied = signed64(amounts["unapplied_ms"]);
    // Each part has the sign of the request and at most what is left of it, so that nothing can
    // overflow. In the end nothing is left. New debt counts against a removal, and once it is not
    // negative its sign can be turned. The timer never holds 2^63 ms that it could lose.
    auto rest = requestedMs;
    const auto take = [&rest](qint64 part) {
        const bool fits = rest < 0 ? part <= 0 && part >= rest : part >= 0 && part <= rest;
        rest -= fits ? part : 0;
        return fits;
    };
    if (!object["warning"].isNull() || amounts.size() != 6 ||
        signed64(amounts["requested_ms"]) != requestedMs || !main || !repaid || !added ||
        !limited || !unapplied || *repaid < 0 || *added < 0 || *limited < 0 ||
        *main == std::numeric_limits<qint64>::min() || !take(*main) || !take(*repaid) ||
        !take(-*added) || !take(*limited) || !take(*unapplied) || rest != 0)
        return result;

    static const QHash<QString, QString> refusals{
        {"policy_not_ready none", "timer.command.failed"},
        {"timer_review_required none", "timer.command.failed"},
        {"numeric_overflow_review none", "timer.command.failed"},
        {"prerequisite_not_ready finished_policy", "timer.command.finished"},
        {"prerequisite_not_ready first_start_absolute_main", "timer.command.not_started"}};
    const auto outcome = object["disposition"].toString() + ' ' + object["prerequisite"].toString();
    // Only a stop at zero leaves a part out, and only the other choice makes debt of it.
    const bool stops = policy == TimerViewModel::RemovalPolicy::StopAtZero;
    if (outcome == u"accepted none" && (stops ? *added : *unapplied) == 0)
        result = {State::Recorded, {}, *main, *repaid, *added, *limited, *unapplied};
    else if (refusals.contains(outcome) && *unapplied == requestedMs)
        result = {State::Refused, refusals[outcome]};
    return result;
}

} // namespace subathon::desktop::timer_json
