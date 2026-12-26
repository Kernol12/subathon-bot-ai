// SPDX-License-Identifier: GPL-3.0-or-later
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "milestone_progress_json.hpp"

#include <QJsonArray>
#include <algorithm>

namespace subathon::desktop::guided {
namespace {
using namespace http_json;

bool json(const HttpReply &reply) {
    return hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive);
}

QJsonObject success(const HttpReply &reply) {
    if (reply.status != 200 || !json(reply) || reply.body.size() > 65536)
        return {};
    return strictObject(reply.body).value_or(QJsonObject{});
}

std::optional<qint64> number(const QJsonValue &value) {
    const auto text = value.toString();
    bool ok = false;
    const auto n = text.toLongLong(&ok);
    if (!ok || QString::number(n) != text)
        return {};
    return n;
}

bool count(const QJsonValue &value) {
    const auto n = number(value);
    return n && *n >= 0 && *n <= 4096;
}

QString flag(const QJsonValue &value) {
    if (value.isNull())
        return "provider.unknown";
    return value.toBool() ? "provider.yes" : "provider.no";
}

bool provider(const QJsonObject &object, const QString &name) {
    const auto link = object.value("linked");
    const auto configured = object.value("configured");
    return hasExactMembers(object, {"provider", "configured", "linked"}) &&
           object.value("provider") == name && configured.isBool() &&
           (link.isNull() || (configured.toBool() && link.isBool()));
}
} // namespace

QString duration(qint64 value, const QLocale &locale, bool delta) {
    const auto magnitude = static_cast<quint64>(value);
    const quint64 ms = value < 0 ? 0 - magnitude : magnitude;
    const QString sign = value < 0 ? "-" : delta && value ? "+" : "";
    QString text = sign + QString::number(ms / 3600000) + ":" +
                   QString::number(ms / 60000 % 60).rightJustified(2, '0') + ":" +
                   QString::number(ms / 1000 % 60).rightJustified(2, '0');
    if (ms % 1000)
        text += locale.decimalPoint() + QString::number(ms % 1000).rightJustified(3, '0');
    return text;
}

bool validBits(const QString &bits) {
    if (bits.size() > 7)
        return false;
    const auto n = number(bits);
    return n && *n >= 1 && *n <= 1000000;
}

bool failure(const HttpReply &reply, int status, const QString &code) {
    return reply.status == status && json(reply) && failureCode(reply) == code;
}

std::unique_ptr<Status> status(const HttpReply &reply) {
    const auto o = success(reply);
    if (!hasExactMembers(o, {"steps", "start_blockers", "reporting_currency", "timer_initial_ms",
                             "timer_maximum_ms", "rule_count", "milestone_count", "providers"}))
        return {};
    const auto currency = o["reporting_currency"].toString();
    const auto initial = number(o["timer_initial_ms"]);
    const auto maximum = number(o["timer_maximum_ms"]);
    if (currency.size() != 3 ||
        !std::all_of(currency.begin(), currency.end(),
                     [](QChar c) { return c >= u'A' && c <= u'Z'; }) ||
        !initial || *initial <= 0 ||
        (!o["timer_maximum_ms"].isNull() && (!maximum || *maximum < *initial)) ||
        !count(o["rule_count"]) || !count(o["milestone_count"]))
        return {};

    const auto providers = o["providers"].toArray();
    if (providers.size() != 2)
        return {};
    const auto twitch = providers.at(0).toObject();
    const auto elements = providers.at(1).toObject();
    if (!provider(twitch, "twitch") || !provider(elements, "streamelements"))
        return {};
    const bool configured = twitch["configured"].toBool() || elements["configured"].toBool();
    const auto rules = o["rule_count"].toString();
    const auto targets = o["milestone_count"].toString();
    const auto steps = o["steps"].toArray();
    if (steps.size() != 12)
        return {};
    const bool started = steps.last().toObject().value("state").toString() == "done";
    // Compare the complete array, including closed pairs and the relationships in §2.
    auto step = [](const QString &name, const QString &state) {
        return QJsonObject{{"step", name}, {"state", state}};
    };
    const QJsonArray expected{step("owner", "done"),
                              step("public_url", "done"),
                              step("language", "not_available"),
                              step("timezone", "not_available"),
                              step("reporting_currency", "done"),
                              step("services", configured ? "not_available" : "open"),
                              step("timer", "done"),
                              step("rules", rules == "0" ? "open" : "done"),
                              step("milestones", targets == "0" ? "open" : "done"),
                              step("scene", "not_available"),
                              step("simulation", "not_available"),
                              step("start", started ? "done" : "open")};
    if (steps != expected || !o["start_blockers"].isArray())
        return {};
    const auto codes = o["start_blockers"].toArray();
    QStringList blockers;
    if (!codes.isEmpty()) {
        if (started)
            return {};
        if (codes == QJsonArray{"hard_end_reached", "start_not_permitted"})
            blockers = {"guided.deadline", "guided.permission"};
        else if (codes == QJsonArray{"hard_end_reached"})
            blockers = {"guided.deadline"};
        else if (codes == QJsonArray{"start_not_permitted"})
            blockers = {"guided.permission"};
        else
            return {};
    }

    auto s = std::make_unique<Status>();
    s->started = started;
    s->blockers = blockers;
    s->initial = *initial;
    s->maximum = maximum;
    s->fields = {{"currency", currency},
                 {"rules", rules},
                 {"targets", targets},
                 {"ruleState", rules == "0" ? "guided.open" : "guided.done"},
                 {"targetState", targets == "0" ? "guided.open" : "guided.done"},
                 {"services", configured ? "guided.console" : "guided.open"},
                 {"start", started ? "guided.done" : "guided.open"},
                 {"twitch", flag(twitch["configured"])},
                 {"linked", flag(twitch["linked"])},
                 {"elements", flag(elements["configured"])},
                 {"stored", flag(elements["linked"])}};
    return s;
}

QVariantMap Status::display(const QLocale &locale) const {
    auto view = fields;
    view["initial"] = duration(initial, locale);
    view["maximum"] = maximum ? duration(*maximum, locale) : QString{};
    view["maximumMs"] = maximum ? QString::number(*maximum) : QString{};
    return view;
}

std::unique_ptr<Trial> trial(const HttpReply &reply, const QString &bits) {
    const auto o = success(reply);
    if (!o["simulated"].toBool())
        return {};
    auto t = std::make_unique<Trial>();
    if (hasExactMembers(o, {"simulated", "disposition", "reason"})) {
        const auto reason = o["reason"].toString();
        if (o["disposition"].toString() != "not_simulated" ||
            (reason != "limit_reached" && reason != "missing_fact" && reason != "unsupported_rule"))
            return {};
        t->reason = "guided." + reason;
        return t;
    }
    const auto change = number(o["main_delta_ms"]);
    const auto after = number(o["main_after_ms"]);
    const auto score = number(o["score_delta_micro_points"]);
    const QJsonArray excluded{"other_events", "live_state", "permissions", "milestones",
                              "providers"};
    if (!hasExactMembers(o, {"simulated", "bits", "matched_rules", "main_delta_ms", "main_after_ms",
                             "score_delta_micro_points", "limited", "not_covered"}) ||
        o["bits"].toString() != bits || !count(o["matched_rules"]) || !change || !after || !score ||
        !o["limited"].isBool() || o["not_covered"].toArray() != excluded)
        return {};
    t->bits = bits;
    t->matched = o["matched_rules"].toString();
    t->change = *change;
    t->after = *after;
    t->score = *score;
    t->limited = o["limited"].toBool();
    return t;
}

QVariantMap Trial::display(const QLocale &locale) const {
    if (!reason.isEmpty())
        return {};
    return {{"bits", bits},
            {"matched", matched},
            {"change", duration(change, locale, true)},
            {"after", duration(after, locale)},
            {"score", milestone_json::signedPoints(score, locale)},
            {"limited", limited ? "provider.yes" : "provider.no"}};
}
} // namespace subathon::desktop::guided
