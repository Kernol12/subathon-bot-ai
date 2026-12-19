// SPDX-License-Identifier: GPL-3.0-or-later
#include "store.hpp"

using namespace session_002;
class SessionStoreTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    // Table 55–56. LC 429–434,445–452, AS 385–407,461–469. The original tuple stays intact.
    void acceptance_data() {
        QTest::addColumn<bool>("replace");
        QTest::addColumn<QString>("input");
        for (bool replace : {false, true})
            for (auto key :
                 {"delayed", "future", "old", "split", "account", "installation", "credential"})
                QTest::addRow("%s-%s", replace ? "replace" : "insert", key)
                    << replace << QString(key);
    }
    void acceptance() {
        QFETCH(bool, replace);
        QFETCH(QString, input);
        scenario([&] {
            Store store;
            auto expected = store.image();
            auto a = login();
            auto next = original();
            if (!replace)
                next.session_ref = "T";
            next.record_revision_ref = "Q";
            next.digest.fill(1);
            next.lifetime_started_utc_ms = next.authenticated_utc_ms = 1001;
            next.expires_utc_ms = 86401001;
            if (input == "future")
                a.accepted_utc_ms = 1002;
            if (input == "old")
                a.accepted_utc_ms = -299000;
            if (input == "split")
                next.lifetime_started_utc_ms = 1000;
            if (input == "account")
                a.account_revision_ref = "M";
            if (input == "installation")
                a.installation_epoch_ref = "H";
            if (input == "credential")
                a.authenticator_revision_ref = "N";
            if (input == "account" || input == "installation" || input == "credential")
                a.accepted_utc_ms = 1001;
            const auto accepted = a.accepted_utc_ms;
            std::optional<Write> result;
            std::optional<AccountSessionInputError> rejected;
            store.work([&](const auto &s) {
                SqliteAccountSessionUnit u(s, {});
                try {
                    result = replace ? u.replace_session(original(), next, Ret::normal, &a)
                                     : u.insert_session(next, Ret::normal, a);
                } catch (const AccountSessionInputFailure &e) {
                    rejected = e.code();
                }
            });
            QVERIFY(a.accepted_utc_ms == accepted);
            const auto after = store.image();
            if (input == "delayed") {
                if (replace)
                    expected[2].clear();
                expected[2].append(physical(next));
                QVERIFY(result == Write::staged);
            } else {
                QVERIFY(result == Write::stale ||
                        rejected == AccountSessionInputError::invalid_input);
            }
            QVERIFY(after == expected);
        });
    }
    // Table 52,59. AS 488,604–606. A page of two includes the third physical probe.
    void probe_data() {
        QTest::addColumn<int>("budget");
        QTest::newRow("binary") << 1024;
        QTest::newRow("fits") << 240;
        QTest::newRow("short") << 239;
    }
    void probe() {
        QFETCH(int, budget);
        scenario([&] {
            Store store;
            const std::vector<std::string> keys =
                budget == 1024
                    ? std::vector<std::string>{{'\0'}, "A", std::string("A\0", 2), {char(255)}}
                    : std::vector<std::string>{"a", "b", "c"};
            SqlRows rows, read;
            for (const auto &key : keys) {
                auto r = original();
                r.session_ref = key;
                r.digest.fill(std::uint8_t(rows.size()));
                rows.append(physical(r));
            }
            store.seed(rows);
            auto before = store.image();
            AccountSessionRead<LifecyclePageFacts> page;
            store.work([&](const auto &s) {
                SqliteAccountSessionUnit u(s, {}, {4096, std::uint64_t(budget)});
                page = u.read_page("I", "A", {}, 2);
            });
            QVERIFY(store.image() == before);
            if (budget == 239) {
                QVERIFY(std::get_if<AccountSessionReadFailure>(&page) &&
                        std::get<AccountSessionReadFailure>(page) ==
                            AccountSessionReadFailure::resource_limit);
            } else {
                auto *p = std::get_if<LifecyclePageFacts>(&page);
                QVERIFY(p && p->snapshot_ref.size() == 44);
                for (const auto &r : p->sessions)
                    read.append(physical(r));
                QVERIFY(read == rows.mid(0, 3));
            }
        });
    }
};
QTEST_GUILESS_MAIN(SessionStoreTests)
#include "store.moc"
