// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/time_setup_model.hpp"

namespace subathon::desktop::test {

inline const QString kTime = QStringLiteral("api.setup-time.v1");

// Checks the machine's own data first: without it no row about a clock change means anything.
inline QTimeZone berlin() {
    const QTimeZone zone("Europe/Berlin");
    for (const auto &[utc, offset] : {std::pair(1711846799999, 3600),
                                      {1711846800000, 7200},
                                      {1729989000000, 7200},
                                      {1729992600000, 3600}})
        if (zone.offsetFromUtc(QDateTime::fromMSecsSinceEpoch(utc, QTimeZone::UTC)) != offset)
            qFatal("no usable time zone data for Europe/Berlin");
    return zone;
}
inline QTimeZone quarterToSix() { return QTimeZone::fromSecondsAheadOfUtc(20700); }

// The contract's examples G, "G end" with a hard end, and N, "largest" with every number at its
// limit, each also as "N locked"; "unusable" or a status.
inline HttpReply timeReply(const QString &name) {
    if (const int status = name.toInt())
        return status == 503 ? unavailable() : reply(status, {});
    auto body = QJsonDocument::fromJson(example("setup-time.json")).object();
    const auto set = [&](const QStringList &keys, const QString &value) {
        for (const auto &key : keys)
            body[key] = value;
    };
    if (name == u"G end")
        set({"hard_end_utc_ms"}, "1805137200000");
    if (name.startsWith(u'N')) {
        set({"initial_main_ms"}, "1000");
        set({"maximum_main_ms"}, "1500");
        set({"grace_duration_ms"}, "7000");
        set({"grace_reuse"}, "shared");
    } else if (name.startsWith(u"largest")) {
        set({"initial_main_ms", "maximum_main_ms", "hard_end_utc_ms", "grace_duration_ms",
             "revision"},
            "9223372036854775807");
        set({"end_mode"}, "immediate");
        set({"grace_reuse"}, "shared");
    }
    body["editable"] = !name.endsWith(" locked");
    return reply(200, name == u"unusable" ? "{}" : QJsonDocument(body).toJson());
}

// Answers a read at once with `timeAlways`, or holds it until the test does. Every name is its own.
struct TimePeer : TimeSetupTransport {
    int timeReads = 0;
    bool timeValid = true;
    QByteArray timeBearer = timerAuthorization(); // of the next request
    std::optional<HttpReply> timeAlways;
    Completion timePending;
    QList<Completion> timeLate; // cancelled ones

    void readTime(const QByteArray &authorization, Completion completion) override {
        ++timeReads;
        timeValid &= !timePending && authorization == timeBearer;
        if (timeAlways)
            return completion(*timeAlways);
        timePending = std::move(completion);
    }
    void cancelTime() override {
        if (timePending)
            timeLate << std::exchange(timePending, {});
    }
    bool timeAnswer(TransportResult result) {
        if (!timeValid || !timePending)
            return false;
        std::exchange(timePending, {})(std::move(result));
        return true;
    }
};

struct TimeRig : TimerRig, TimePeer {
    FakeClock poll;
    QTimeZone zone = QTimeZone::UTC;
    TimeSetupModel model{poll, [this] { return poll.now(); }, [this] { return zone; }};

    explicit TimeRig(const QString &capability = kTime)
        : TimerRig(negotiatedWith({"api.login.v1", capability})) {
        model.bind(connection, login, *this);
    }
    // Everything the model says, in the order of the contract.
    QString at() const {
        QStringList said{model.offered() ? "offered" : "absent", model.statusId()};
        const auto facts = model.display();
        for (auto key : {"initial", "maximum", "date", "time", "moment", "graceApplies", "grace",
                         "shared", "editable"})
            said << facts[key].toString();
        said.removeAll("");
        return said.join(" | ");
    }
    // Signs in and says how many reads that started.
    QString begin() {
        signIn();
        const bool in = login.state() == LoginModel::State::SignedIn;
        return (in ? "in, " : "refused, ") + QString::number(timeReads) + ", " + at();
    }
    // Answers the next read, which starts at the latest one second later.
    QString next(const TransportResult &result) {
        if (!timePending)
            poll.advance(std::chrono::seconds(1));
        return timeAnswer(result) ? at() : "no read";
    }
};

} // namespace subathon::desktop::test
