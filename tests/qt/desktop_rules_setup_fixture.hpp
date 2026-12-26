// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/rules_setup_model.hpp"

namespace subathon::desktop::test {

inline const QString kRules = QStringLiteral("api.setup-rules.v1");

// The contract's example with exactly one place changed.
inline QByteArray rulesWith(const QByteArray &part, const QByteArray &other) {
    auto body = example("setup-rules.json");
    if (body.count(part) != 1)
        qFatal("the example does not hold this once: %s", part.constData());
    return body.replace(part, other);
}

// A copy of the example's rule with this reference and name.
inline QJsonObject ruleLike(const QString &ref, const QString &name) {
    const auto document = QJsonDocument::fromJson(example("setup-rules.json"));
    auto rule = document["definitions"][0].toObject();
    rule["rule_ref"] = ref;
    rule["name"] = name;
    return rule;
}
inline HttpReply rulesOf(const QString &configuration, const QJsonArray &definitions) {
    auto body = QJsonDocument::fromJson(example("setup-rules.json")).object();
    body["configuration_ref"] = configuration;
    body["definitions"] = definitions;
    return reply(200, QJsonDocument(body).toJson());
}

// Alpha and Beta: one group, an exclusion, markup, a line break, a combining mark and two amounts
// that are no plain whole number.
inline HttpReply rulesPair(const QString &first = "20", const QString &second = "20") {
    auto alpha = ruleLike("61", "Alpha"), beta = ruleLike("62", "Beta");
    alpha["priority"] = first;
    beta["priority"] = second;
    alpha["exclusive_group_ref"] = beta["exclusive_group_ref"] = "67";
    alpha["excluded_rule_refs"] = QJsonArray{"62"};
    alpha["description"] = QString("<b>A</b>\ne") + QChar(0x301);
    alpha["actions"] = QJsonDocument::fromJson(R"([
        {"action_ref": "616464", "version_ref": "31",
         "delta": {"unit": "milliseconds", "target_ref": "6d61696e", "fixed": "-0.40"}},
        {"action_ref": "63", "version_ref": "31",
         "delta": {"unit": "micro_points", "target_ref": "70", "fixed": "1.20e+03"}}])")
                           .array();
    beta["enabled"] = false;
    beta["description"] = "";
    beta["actions"] = QJsonArray();
    return rulesOf("7061", {alpha, beta});
}

// "G" is the contract's example, "E0" has no rules and "Many" has six; "Long" is Many with a number
// in the first name and a long last description. "future" has an unknown unit and "unusable"
// nothing. Otherwise a status.
inline HttpReply rulesReply(const QString &name) {
    if (const int status = name.toInt())
        return status == 503 ? unavailable() : reply(status, {});
    if (name == u"G" || name == u"future")
        return reply(200, rulesWith("milliseconds", name == u"G" ? "milliseconds" : "future"));
    if (name == u"E0" || name == u"unusable")
        return name == u"E0" ? rulesOf("6530", {}) : reply(200, "{}");
    if (name == u"Pair")
        return rulesPair();
    if (name != u"Many" && name != u"Long")
        qFatal("unknown rules");
    const bool longest = name == u"Long";
    QJsonArray rules;
    for (int i = 0; i < 6; ++i)
        rules << ruleLike(QString::number(61 + i),
                          longest && !i ? "50 gifts" : QString(QChar('A' + i)));
    if (longest) {
        auto last = rules.takeAt(5).toObject();
        last["description"] = QString("Viele Geschenke ").repeated(40);
        rules << last;
    }
    return rulesOf(longest ? "6c6f" : "6d61", rules);
}

// Answers a read at once with `rulesAlways`, or holds it until the test does. Every name is its
// own.
struct RulesPeer : RulesSetupTransport {
    int rulesReads = 0;
    bool rulesValid = true; // every read came alone and with the bearer
    QByteArray rulesBearer = timerAuthorization();
    std::optional<HttpReply> rulesAlways;
    Completion rulesPending;
    QList<Completion> rulesLate; // cancelled ones

    void readRules(const QByteArray &authorization, Completion completion) override {
        ++rulesReads;
        rulesValid &= !rulesPending && authorization == rulesBearer;
        if (rulesAlways)
            return completion(*rulesAlways);
        rulesPending = std::move(completion);
    }
    void cancelRules() override {
        if (rulesPending)
            rulesLate << std::exchange(rulesPending, {});
    }
    bool rulesAnswer(TransportResult result) {
        if (!rulesValid || !rulesPending)
            return false;
        std::exchange(rulesPending, {})(std::move(result));
        return true;
    }
};

struct RulesRig : TimerRig, RulesPeer {
    FakeClock poll;
    RulesSetupModel model{poll, [this] { return poll.now(); }};

    explicit RulesRig(const QString &capability = kRules)
        : TimerRig(negotiatedWith({"api.login.v1", capability})) {
        model.bind(connection, login, *this);
    }
    // What the model says: the names of the rules, with the selected one in brackets.
    QString at() const {
        QStringList said{model.offered() ? "offered" : "absent", model.statusId()};
        const auto rules = model.rules();
        for (int i = 0; i < rules.size(); ++i) {
            const auto name = rules[i].toMap()["name"].toString();
            said << (i == model.selected() ? '[' + name + ']' : name);
        }
        said.removeAll("");
        return said.join(" | ");
    }
    // Signs in and says how many reads that started, then enters the page.
    QString begin() {
        signIn();
        const bool in = login.state() == LoginModel::State::SignedIn;
        const auto before =
            QString(in ? "in, " : "refused, ") + QString::number(rulesReads) + ", " + at();
        model.enter();
        return before + " / " + QString::number(rulesReads) + ", " + at();
    }
    // Answers the next read, which starts at the latest one second later.
    QString next(const TransportResult &result) {
        if (!rulesPending)
            poll.advance(std::chrono::seconds(1));
        return rulesAnswer(result) ? at() : "no read";
    }
};

} // namespace subathon::desktop::test
