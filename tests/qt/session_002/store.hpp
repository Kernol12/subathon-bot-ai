// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../support/session_installation_epoch_fixture.hpp"

namespace session_002 {
using namespace subathon::server;
using namespace account_sessions_fixture;
using installation_epoch_fixture::identity_tables;
using Time = std::int64_t;
using Ret = SessionRetention;
using Write = LifecycleWriteResult;
using Digest = AccountSessionDigest;
inline AcceptedSessionAuthentication login() {
    return {"I", "A", "t", "E", "F", "K", "L", "U", AcceptedSignInMethod::local_password, 1000};
}
inline SessionRecordFacts original() {
    return {"I", "A", "S", "E", "F", "R", {}, SessionRecordState::active, 1000, 1000, 86401000};
}
inline QByteArray bytes(const Digest &d) { return {reinterpret_cast<const char *>(d.data()), 32}; }
inline SqlRow physical(const SessionRecordFacts &s, Ret retention = Ret::normal) {
    return {blob(s.installation_ref),
            blob(s.account_ref),
            blob(s.session_ref),
            blob(s.installation_epoch_ref),
            blob(s.account_epoch_ref),
            blob(s.record_revision_ref),
            1,
            bytes(s.digest),
            int(s.state),
            int(retention),
            qint64(s.lifetime_started_utc_ms),
            qint64(s.authenticated_utc_ms),
            qint64(s.expires_utc_ms)};
}
struct Store {
    Database db;
    Observer observe{db.path};
    auto image() {
        return installation_epoch_fixture::read_image(
            identity_tables, [&](const QString &sql) { return observe.rows(sql); });
    }
    template <class F> void work(F body) {
        run(db.writer, [&](auto ctx) -> QVariant {
            auto s = ctx.begin();
            Cleanup cleanup{s};
            body(s);
            s.commit();
            return 1;
        });
    }
    void seed(const SqlRows &rows) {
        work([&](const auto &s) {
            (void)s.execute({"DELETE FROM main.subathon_account_sessions", {}});
            for (const auto &r : rows)
                (void)s.execute({"INSERT INTO main.subathon_account_sessions VALUES"
                                 "(?,?,?,?,?,?,?,?,?,?,?,?,?)",
                                 r});
        });
    }
};
} // namespace session_002
