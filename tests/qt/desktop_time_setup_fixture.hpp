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
// limit, each also as "N locked"; "unusable" or a status. #1763: D is G with the limits of N, and
// "G at 1" is G with that revision. #1679: "past" is G with a hard end that has passed.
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
    if (name.startsWith(u"past"))
        set({"hard_end_utc_ms"}, "0");
    if (name.startsWith(u'N') || name.startsWith(u'D')) {
        set({"initial_main_ms"}, "1000");
        set({"maximum_main_ms"}, "1500");
    }
    if (name.startsWith(u'N')) {
        set({"grace_duration_ms"}, "7000");
        set({"grace_reuse"}, "shared");
    } else if (name.startsWith(u"largest")) {
        set({"initial_main_ms", "maximum_main_ms", "hard_end_utc_ms", "grace_duration_ms",
             "revision"},
            "9223372036854775807");
        set({"end_mode"}, "immediate");
        set({"grace_reuse"}, "shared");
    }
    if (name.contains(" at "))
        set({"revision"}, name.section(' ', -1));
    body["editable"] = !name.endsWith(" locked");
    return reply(200, name == u"unusable" ? QByteArray("{}") : QJsonDocument(body).toJson());
}
// #1679: the example G with other values of these members.
inline HttpReply timeWith(const QJsonObject &changes) {
    auto body = QJsonDocument::fromJson(example("setup-time.json")).object();
    for (auto change = changes.begin(); change != changes.end(); ++change)
        body[change.key()] = change.value();
    return reply(200, QJsonDocument(body).toJson());
}

// #1763: the answers to a save, and what one says.
inline HttpReply timeSaved(const QByteArray &revision) {
    return reply(200, "{\"revision\":\"" + revision + "\"}");
}
inline HttpReply timeRefused(int status, const QByteArray &code) {
    return reply(status, "{\"code\":\"" + code + "\",\"correlation_id\":null}");
}
// The ID of a save with exactly these members, in the order of the contract and the revision last,
// or empty. No value holds a colon, so a member that is there twice shows as one too many.
inline QString timeSaveId(const QByteArray &body, const QString &members) {
    static const QRegularExpression hex(
        QRegularExpression::anchoredPattern("([0-9a-f]{2}){1,256}"));
    const QStringList keys{"initial_main_ms",   "maximum_main_ms", "hard_end_utc_ms",  "end_mode",
                           "grace_duration_ms", "grace_reuse",     "expected_revision"};
    const auto values = members.split(' ');
    if (values.size() != keys.size())
        qFatal("a save has seven members besides its ID");
    const auto object = QJsonDocument::fromJson(body).object();
    const auto id = object["operation_id"].toString();
    QJsonObject expected{{"operation_id", id}};
    for (int i = 0; i < keys.size(); ++i)
        expected[keys[i]] = values[i] == u"null" ? QJsonValue() : QJsonValue(values[i]);
    return body.count(':') == 8 && object == expected && hex.match(id).hasMatch() ? id : QString();
}

// Answers a read at once with `timeAlways`, or holds it until the test does. A save always waits
// for the test. Every name is its own.
struct TimePeer : TimeSetupTransport {
    int timeReads = 0;
    bool timeValid = true;
    QByteArray timeBearer = timerAuthorization(); // of the next request
    std::optional<HttpReply> timeAlways;
    Completion timePending;
    QList<Completion> timeLate; // cancelled ones
    QList<QByteArray> timeSaves;
    Completion timeSavePending, timeSaveLate;

    void readTime(const QByteArray &authorization, Completion completion) override {
        ++timeReads;
        timeValid &= !timePending && !timeSavePending && authorization == timeBearer;
        if (timeAlways)
            return completion(*timeAlways);
        timePending = std::move(completion);
    }
    void saveTime(const QByteArray &authorization, const QByteArray &body,
                  Completion completion) override {
        timeValid &= !timePending && !timeSavePending && authorization == timeBearer;
        timeSaves << QByteArray(body.constData(), body.size());
        timeSavePending = std::move(completion);
    }
    void cancelTime() override {
        if (timePending)
            timeLate << std::exchange(timePending, {});
        if (timeSavePending)
            timeSaveLate = std::exchange(timeSavePending, {});
    }
    bool timeAnswer(TransportResult result) {
        if (!timeValid || !timePending)
            return false;
        std::exchange(timePending, {})(std::move(result));
        return true;
    }
    bool timeSaveAnswer(TransportResult result) {
        if (!timeValid || !timeSavePending)
            return false;
        std::exchange(timeSavePending, {})(std::move(result));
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
    // #1763: the draft in one line: what can be done with it, both texts as typed, then every
    // message and the input that is wrong.
    QString draft() const {
        QStringList said{!model.editing()   ? "none"
                         : model.saving()   ? "saving"
                         : model.compared() ? "compare"
                         : model.canSave()  ? "save"
                         : model.matching() ? "same"
                                            : "frozen"};
        if (model.editing())
            said << '[' + model.initial() + "][" + model.maximum() + ']';
        said << model.messageIds() << model.errorField() << model.errorId();
        said.removeAll("");
        return said.join(" | ");
    }
    // Answers the next read, and only then says all.
    QString after(const TransportResult &read) {
        const auto known = next(read);
        return known + " / " + draft();
    }
    // Opens the draft unless it is open, and types both texts.
    QString type(const QString &initial, const QString &maximum) {
        model.edit();
        model.change(initial, maximum);
        return draft();
    }
    // Signs in, reads this and types, by default the limits of D.
    QString drafted(const TransportResult &read = timeReply("G"),
                    const QString &initial = "0:00:01", const QString &maximum = "0:00:01.500") {
        begin();
        const auto known = next(read);
        return known + " / " + type(initial, maximum);
    }
    // Answers the save that is out.
    QString saved(const TransportResult &result) {
        return timeSaveAnswer(result) ? at() + " / " + draft() : "no save";
    }
    // #1679: the rest of the draft in one line: both texts of the hard end as typed and the moment
    // they mean, then the settings at zero.
    QString rest() const {
        const auto said = model.entries();
        const auto text = [&said](const char *key) { return '[' + said[key].toString() + ']'; };
        const auto moment = said["moment"].toString();
        return text("date") + text("time") + (moment.isEmpty() ? "" : " " + moment) + " | " +
               (said["graceApplies"].toBool() ? "grace " : "immediate ") + text("grace") +
               (said["shared"].toBool() ? " shared" : " fresh");
    }
    // Open the draft unless it is open, and enter this.
    QString typeEnd(const QString &date, const QString &clock) {
        model.edit();
        model.changeEnd(date, clock);
        return rest();
    }
    QString typeZero(bool graceApplies, const QString &period, bool shared) {
        model.edit();
        model.changeZero(graceApplies, period, shared);
        return rest();
    }
    // True once the last of `count` saves had exactly these members, and every request came alone
    // and from the session.
    bool sent(int count, const QString &members) const {
        return timeValid && timeSaves.size() == count &&
               !timeSaveId(timeSaves.last(), members).isEmpty();
    }
};

} // namespace subathon::desktop::test
