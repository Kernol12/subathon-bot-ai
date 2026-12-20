// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B, rows HB07 (issue part) and HB12 on the ACCESS-008 rig (real
// store, writer, host, crypto and LocalLoginOwner) with the production LoginIssue as both the
// AcceptedHandoff and the LifecycleUnitSource (advisor 1280.2 Q-D; 1280.7 Q7). Expected values
// come from http-api-login-v1 (LG) §3 and session-lifecycle-v1 (LC), never from the code.
#include "../session_002/host/composition.hpp"
#include "auth_login_parts.hpp"

using namespace session002;
namespace al = subathon::server::auth_login;

namespace {
struct IssueRig : LoginRig {
    std::shared_ptr<Emitter> emitter = std::make_shared<Emitter>();
    std::shared_ptr<al::LoginIssue> issue;
    // Composition as #1429 will do it: the owner hands every acceptance to LoginIssue, which
    // is also the host's lifecycle source; the emitter is the rig's counting one.
    void start_issue() {
        owner = std::make_shared<ll::LocalLoginOwner>(options);
        al::IssuePorts ports;
        ports.installation_ref =
            text(rows("SELECT installation_ref FROM subathon_account_installation")[0][0]);
        ports.lifetime_policy_ref = "P";
        ports.store = [](const SqliteWorkSession &s, AccountSessionReadScope scope) {
            return std::make_unique<SqliteAccountSessionUnit>(s, scope);
        };
        ports.record_identity = [](const auth::LifecycleWorkIdentity &id) {
            return std::optional<LifecycleRecordIdentity>(LifecycleRecordIdentity{
                "S" + std::to_string(id.work), "R" + std::to_string(id.work)});
        };
        issue = std::make_shared<al::LoginIssue>(owner, [this] { return emitter; }, ports);
        owner->set_handoff(issue);
        transport->retain_replies = true;
        start();
        at(1000);
        auth::AuthPorts auth_ports{{}, dir, issue};
        auth_ports.dispatchers[auth::AuthPurpose::sign_in] = owner;
        auth_host = std::make_unique<auth::AuthHost>(*instance, *policy, std::move(auth_ports));
        AuthAccess::register_simulated_producer(*auth_host, [this](const auto &) {
            return std::optional<auth::testing::SimulatedInput>{{selection, password}};
        });
        AuthAccess::register_simulated_budget(*auth_host, [this] { return edge; });
        watch_releases();
    }
    bool completed(std::size_t n) {
        return QTest::qWaitFor([&] { return issue->completions().size() >= n; }, wait_ms);
    }
};
// The rows of the session keyed `key_hex` (hex(session_ref), column 2 of Store::sessions()).
// The rig's seeded session from base_sql has the key X'53'.
SqlRows session_rows(const SqlRows &all, const QString &key_hex) {
    SqlRows out;
    for (const auto &row : all)
        if (row.at(2).toString() == key_hex)
            out.push_back(row);
    return out;
}
bool lowerhex64(const std::string &t) {
    return t.size() == 64 && std::all_of(t.begin(), t.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
} // namespace

class Api013RegIssueTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // HB07 (LG §3 l.94-102; LC l.429-431): one accepted desktop login gets one committed normal
    // session and one publication of a 64-lowercase-hex token with token-free metadata; the
    // store keeps no token.
    void HB07_accepted_login_issues_and_publishes() {
        scenario([] {
            IssueRig r;
            r.utc->now = 2000;
            r.start_issue();
            auto p = r.peer();
            const auto before = r.store.sessions();
            const auto seeded = session_rows(before, "53");
            (void)r.login(p);
            require(r.completed(1), "HB07: one issue completion");
            const auto c = r.issue->completions().at(0);
            require(c.transaction == TransactionOutcome::committed && !c.failure,
                    "HB07: committed issue");
            require(c.publication == CredentialPublication::handed_to_emitter,
                    "HB07: handed to the emitter");
            const auto &m = r.emitter->sent;
            require(r.emitter->calls == 1 && m && same_token(m->account_ref, "A") &&
                        m->retention == SessionRetention::normal &&
                        m->lifetime_started_utc_ms == 2000 && m->authenticated_utc_ms == 2000 &&
                        m->expires_utc_ms == 2000 + 86400000,
                    "HB07: metadata of a normal session issued at 2000");
            require(lowerhex64(r.emitter->token), "HB07: 64 lowercase hex token");
            const auto hex = QByteArray::fromStdString(r.emitter->token).toHex().toUpper();
            for (const auto &row : r.store.sessions())
                for (const auto &cell : row)
                    require(cell.toByteArray() != hex &&
                                cell.toString().toStdString() != r.emitter->token,
                            "HB07: the store keeps no token");
            const auto after = r.store.sessions();
            require(after.size() == before.size() + 1, "HB07: one new stored session");
            require(seeded.size() == 1 && session_rows(after, "53") == seeded,
                    "HB07: the seeded session is unchanged");
        });
    }
    // HB12 (LG l.111-115): delivery_unknown is no success and is never repeated; the committed
    // session stays.
    void HB12_delivery_unknown_not_repeated() {
        scenario([] {
            IssueRig r;
            r.utc->now = 2000;
            r.emitter->mode = CredentialPublication::delivery_unknown;
            r.start_issue();
            auto p = r.peer();
            const auto before = r.store.sessions();
            const auto seeded = session_rows(before, "53");
            (void)r.login(p);
            require(r.completed(1), "HB12: one issue completion");
            QTest::qWait(300);
            const auto all = r.issue->completions();
            require(all.size() == 1 &&
                        all[0].publication == CredentialPublication::delivery_unknown,
                    "HB12: delivery_unknown, one completion");
            require(r.emitter->calls == 1, "HB12: one publication only");
            const auto after = r.store.sessions();
            require(after.size() == before.size() + 1, "HB12: the new session stays");
            require(seeded.size() == 1 && session_rows(after, "53") == seeded,
                    "HB12: the seeded session is unchanged");
        });
    }
    // HB07 (LG §3 l.94-102; LC l.429-431; auth_login_parts.hpp "the emitter claimed for that
    // original"; advisor 1280.26 item 2): an original started through start_original publishes
    // once through the emitter claimed during that start; the fallback claim of take() is never
    // used. The rig's claim answers its current `emitter`, swapped right after the start.
    void HB07_start_original_keeps_its_emitter() {
        scenario([] {
            IssueRig r;
            r.utc->now = 2000;
            r.start_issue();
            const auto own = r.emitter;
            const auto fallback = std::make_shared<Emitter>();
            auto p = r.peer();
            const auto before = r.store.sessions();
            r.issue->start_original(ok(r.begin(p), "HB07 start: admit Q"));
            r.emitter = fallback;
            require(r.completed(1), "HB07 start: one issue completion");
            const auto c = r.issue->completions().at(0);
            require(c.transaction == TransactionOutcome::committed && !c.failure &&
                        c.publication == CredentialPublication::handed_to_emitter,
                    "HB07 start: committed and handed to the emitter");
            require(own->calls == 1 && fallback->calls == 0 && !fallback->sent &&
                        fallback->token.empty(),
                    "HB07 start: the start's emitter publishes once, the fallback never");
            require(lowerhex64(own->token), "HB07 start: 64 lowercase hex token");
            const auto after = r.store.sessions();
            require(after.size() == before.size() + 1, "HB07 start: one new stored session");
            SqlRows fresh;
            for (const auto &row : after)
                if (std::find(before.begin(), before.end(), row) == before.end())
                    fresh.push_back(row);
            require(fresh.size() == 1, "HB07 start: the new session row");
            const auto hex = [](const std::string &s) {
                return QString::fromLatin1(QByteArray::fromStdString(s).toHex().toUpper());
            };
            const auto &m = own->sent;
            const auto &n = fresh[0];
            require(m && hex(m->installation_ref) == n.at(0).toString() &&
                        hex(m->account_ref) == n.at(1).toString() &&
                        hex(m->session_ref) == n.at(2).toString() &&
                        hex(m->record_revision_ref) == n.at(5).toString() &&
                        m->retention == SessionRetention::normal &&
                        m->lifetime_started_utc_ms == 2000 && m->authenticated_utc_ms == 2000 &&
                        m->expires_utc_ms == 2000 + 86400000,
                    "HB07 start: whole metadata of the committed normal session");
        });
    }
};

QTEST_GUILESS_MAIN(Api013RegIssueTests)
#include "issue_tests.moc"
