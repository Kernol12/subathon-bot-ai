// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_sign_out_fixture.hpp"
#include "desktop_time_setup_fixture.hpp"
#include "subathon/desktop/restore_model.hpp"

#include <QLocale>

namespace subathon::desktop::test {

inline const QString kRestore = QStringLiteral("api.restore-review.v1");

// #1878: the example M of a started event (http-api-restore-v1), with each text of `changes`
// replaced by the one after it.
inline QByteArray restoreM(const QByteArrayList &changes = {}) {
    auto body = R"({"state":"waiting","restored_utc_ms":"2000","revision":")" +
                QByteArray(64, '0') +
                R"(","timer":{"lifecycle":"active","phase":"main","main_ms":"90000",)"
                R"("grace_ms":"120000","awaiting_confirmation":false,)"
                R"("pause_reasons":["manual","schedule"],"saved_utc_ms":"1000",)"
                R"("hard_end_utc_ms":"60000","hard_end_reached":false}})";
    for (qsizetype i = 0; i + 1 < changes.size(); i += 2) {
        if (body.count(changes[i]) != 1)
            qFatal("a change of the review has to replace one text");
        body.replace(changes[i], changes[i + 1]);
    }
    return body;
}
inline const QByteArrayList kReached{R"("hard_end_reached":false)", R"("hard_end_reached":true)"};
// The facts of M at UTC+5:45 as restoreLine spells them, laid out by hand, with other values.
inline QString restoreFacts(const QString &clock = "active main 0:01:30 0:02:00 waiting false",
                            const QString &holds = "timer.reason.manual,timer.reason.schedule",
                            const QString &end = "1 January 1970, 05:46 (UTC+5:45) false") {
    return "1 January 1970, 05:45:02 (UTC+5:45) " + clock + ' ' + holds +
           " 1 January 1970, 05:45:01 (UTC+5:45) " + end;
}
inline QString restoreLine(QVariantMap facts) {
    facts["reasons"] = facts["reasons"].toStringList().join(',');
    facts["waiting"] = "waiting " + facts["waiting"].toString();
    QStringList line;
    for (auto key : {"restored", "lifecycle", "phase", "main", "grace", "waiting", "reasons",
                     "saved", "end", "reached"})
        line << facts[key].toString();
    return line.join(' ');
}

// Holds each request until the test answers it.
struct RestorePeer : RestoreTransport {
    int reads = 0, cancelled = 0;
    QByteArrayList writes; // the bodies
    QByteArray bearer = timerAuthorization();
    bool valid = true; // every request came alone and from the session
    Completion pending, late;

    void hold(const QByteArray &authorization, Completion completion) {
        valid &= !pending && authorization == bearer;
        pending = std::move(completion);
    }
    void readRestore(const QByteArray &authorization, Completion completion) override {
        ++reads;
        hold(authorization, std::move(completion));
    }
    void continueRestore(const QByteArray &authorization, const QByteArray &body,
                         Completion completion) override {
        writes << QByteArray(body.constData(), body.size());
        hold(authorization, std::move(completion));
    }
    void cancelRestore() override {
        ++cancelled;
        late = std::exchange(pending, {});
    }
};

// Signed in to a server that offers the review. Nothing is entered yet.
struct RestoreRig {
    struct English {
        QLocale before;
        English() { QLocale::setDefault(QLocale(QLocale::English)); }
        ~English() { QLocale::setDefault(before); }
    } machine;
    SignOutPeer signOut;
    RestorePeer wire;
    TimerRig base;
    RestoreModel model{[] { return quarterToSix(); }};

    explicit RestoreRig(const QString &capability = kRestore)
        : base(timerCapabilities(capability)) {
        base.login.bindSignOut(signOut);
        model.bind(base.connection, base.login, wire);
        base.signIn();
    }

    // Everything the page shows and allows, then the reads, writes, negotiations and sign-ins.
    QString state() const {
        const auto signIns = logins(base.server);
        QStringList all{model.statusId(), model.noticeId()};
        for (const auto &[is, name] : {std::pair(!model.facts().isEmpty(), "facts"),
                                       {model.canAsk(), "ask"},
                                       {model.asking(), "asking"},
                                       {model.canCheck(), "check"},
                                       {model.offered(), "offered"},
                                       {base.login.state() != LoginModel::State::SignedIn, "out"},
                                       {bool(wire.pending), "pending"},
                                       {!wire.valid, "invalid"}})
            all << QString(is ? name : "");
        for (auto count : {qsizetype(wire.reads), wire.writes.size(),
                           base.server.calls.size() - signIns, qsizetype(signIns)})
            all << QString::number(count);
        all.removeAll(QString());
        return all.join(' ');
    }
    // The same after a direct question and a direct Continue.
    QString pushed() {
        model.ask();
        model.confirm();
        return state();
    }
    // Enters, which sends one read alone and locks the page before it.
    bool enter() {
        const bool quiet = !wire.reads && !wire.pending;
        model.enter();
        return quiet && state() == u"overlay.running offered pending 1 0 1 1";
    }
    // Status 0 is a lost answer.
    bool answer(int status, const QByteArray &body = {},
                const QByteArray &type = "application/json") {
        const auto to = std::exchange(wire.pending, {});
        if (to)
            to(status ? TransportResult(reply(status, body, type))
                      : TransportResult(TransportFailure{}));
        return bool(to);
    }
    // Asks and confirms twice, which sends exactly the revision of these digits, once.
    bool send(char digit = '0') {
        const auto before = wire.writes.size();
        model.ask();
        const bool asked = model.asking() && wire.writes.size() == before;
        model.confirm();
        model.confirm();
        return asked && wire.writes.size() == before + 1 &&
               wire.writes.last() == R"({"expected_revision":")" + QByteArray(64, digit) + "\"}";
    }
};

} // namespace subathon::desktop::test
