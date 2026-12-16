// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-008 (#585) rig: the API-013 host rig (real store, writer, host and crypto) with the
// local-login owner registered as the sign_in dispatcher. The directory is the simulated P6
// port (C:366-367): the head-10 rig store has no v27 identity directory, so the real producers
// answer unavailable there (access_001b README). Admission is the test-only simulated producer
// (R4). Expected values come from the contracts and the case table, never from the owner.
#pragma once
#include "../../fixtures/password_hashing_vectors.hpp"
#include "../api_013/fixture.hpp"
#include "local_login.hpp"

#include <subathon/server/testing/session_clock_host.hpp>

#include <sys/resource.h>
#include <unistd.h>

#include <fstream>
#include <mutex>

namespace subathon::server::local_login::testing {
// Test-only reach into the owner's private views and pause points.
class LocalLoginAccess final {
  public:
    static std::vector<AttemptView> observe(const LocalLoginOwner &o) { return o.observe(); }
    static void pause(LocalLoginOwner &o, std::function<bool(auth::StageKind)> hold,
                      std::function<void(auth::StageKind)> posted = {}, bool native = false) {
        o.pause({std::move(hold), std::move(posted), native});
    }
    static void release(LocalLoginOwner &o) { o.release(); }
};
} // namespace subathon::server::local_login::testing

namespace access008 {
using namespace api013;
namespace ll = subathon::server::local_login;
namespace pv = password_vectors;
using Access = ll::testing::LocalLoginAccess;
using ll::Category;

// The one member of the refusal set: http-api-v1 CommonFailure `not_authorized` (l.105-106),
// advisor 585.2 Q2. A literal here, never the owner's constant.
inline constexpr std::string_view refusal = "not_authorized";
inline constexpr std::string_view wrong = "wrong horse battery";
// Whole-token equality: every byte and the length.
inline bool same_token(std::string_view got, std::string_view want) {
    return got.size() == want.size() && std::equal(got.begin(), got.end(), want.begin());
}
inline std::string text(std::span<const std::byte> s) {
    return {reinterpret_cast<const char *>(s.data()), s.size()};
}
inline std::string text(const QVariant &v) { return v.toByteArray().toStdString(); }
// Lowered hashing cost from composition (585.2 scope item 8): desired t=2, m=64 MiB, the API's
// minimum memory, admitted 256 MiB.
inline ll::LoginOptions test_options() {
    ll::LoginOptions o;
    o.hashing = {2, 67108864, 268435456};
    return o;
}
struct Utc final : CurrentSessionClock {
    std::atomic<std::int64_t> now{1000};
    std::atomic<bool> up{true};
    SessionClockResolution sample_current() override {
        if (!up.load())
            return SessionSourceUnavailable{};
        return SessionClockSample{now.load()};
    }
};
// Simulated P6: username -> answer. `streamer` is account A of the rig store, `helper` H.
struct Dir final : auth::DirectoryPort {
    std::mutex mutex;
    std::map<std::string, auth::DirectoryAnswer, std::less<>> answers{
        {"streamer", auth::DirectoryEntry{"A", "b1", "r1"}},
        {"helper", auth::DirectoryEntry{"H", "b2", "r2"}}};
    std::atomic<unsigned> calls{0};
    void set(std::string name, auth::DirectoryAnswer a) {
        std::lock_guard lock(mutex);
        answers.insert_or_assign(std::move(name), std::move(a));
    }
    auth::DirectoryAnswer resolve(std::string_view, std::string_view s) override {
        ++calls;
        std::lock_guard lock(mutex);
        const auto f = answers.find(s);
        if (f == answers.end())
            return AccountSessionReadFailure::missing;
        return f->second;
    }
};
// The private success handoff port (Q3): keeps every accepted login it is given.
struct Keep final : ll::AcceptedHandoff {
    std::vector<ll::AcceptedLogin> taken;
    void take(ll::AcceptedLogin a) override { taken.push_back(std::move(a)); }
};
// Every Qt message of the row, for the no-leak checks (the previous handler still runs).
struct Messages {
    static inline std::mutex mutex;
    static inline std::vector<std::string> seen;
    static inline QtMessageHandler previous = nullptr;
    Messages() {
        std::lock_guard lock(mutex);
        seen.clear();
        previous = qInstallMessageHandler(&handle);
    }
    ~Messages() { qInstallMessageHandler(previous); }
    static void handle(QtMsgType t, const QMessageLogContext &c, const QString &s) {
        {
            std::lock_guard lock(mutex);
            seen.push_back(s.toStdString());
        }
        if (previous)
            previous(t, c, s);
    }
    static bool contain(std::string_view secret) {
        std::lock_guard lock(mutex);
        for (const auto &m : seen)
            if (m.find(secret) != std::string::npos)
                return true;
        return false;
    }
};

struct LoginRig : AuthRig {
    std::shared_ptr<Utc> utc = std::make_shared<Utc>();
    std::unique_ptr<subathon::server::session_clock::HostClock> clock =
        subathon::server::session_clock::testing::HostClockAccess::create(*instance, utc);
    std::shared_ptr<Dir> dir = std::make_shared<Dir>();
    std::shared_ptr<Keep> keep = std::make_shared<Keep>();
    std::shared_ptr<ll::LocalLoginOwner> owner;
    ll::LoginOptions options = test_options();
    std::vector<std::string> taken_replies;
    LoginRig() {
        selection = "streamer";
        password.clear(); // h0 verifies the empty password
    }
    ~LoginRig() {
        if (owner)
            owner->shutdown();
        keep->taken.clear();
        auth_host.reset();
    }
    // Rows before start only: the writer is idle (account_sessions_fixture::corrupt).
    void seed(const QStringList &sql) { account_sessions_fixture::corrupt(store.path, sql); }
    // Composition as #1306 will do it: one owner as sign_in dispatcher, the success port set.
    void start_login() {
        owner = std::make_shared<ll::LocalLoginOwner>(options);
        owner->set_handoff(keep);
        transport->retain_replies = true;
        start();
        at(1000);
        auth::AuthPorts ports{{}, dir};
        ports.dispatchers[auth::AuthPurpose::sign_in] = owner;
        auth_host = std::make_unique<auth::AuthHost>(*instance, *policy, std::move(ports));
        AuthAccess::register_simulated_producer(*auth_host, [this](const auto &) {
            return std::optional<auth::testing::SimulatedInput>{{selection, password}};
        });
        AuthAccess::register_simulated_budget(*auth_host, [this] { return edge; });
        watch_releases();
    }
    // Admits one sign_in Q for (selection, password) and gives it to the owner.
    std::optional<Category> login(const host::PeerLease &p) {
        return owner->start(ok(begin(p), "Admit Q"));
    }
    std::vector<ll::AttemptView> views() const { return Access::observe(*owner); }
    ll::AttemptView view(std::size_t i = 0) const {
        const auto v = views();
        require(v.size() > i, "Attempt view exists");
        return v[i];
    }
    // Waits until attempt i's pipeline ended; `where` names the row's own assertion.
    void finished(const char *where, std::size_t i = 0) {
        require(QTest::qWaitFor(
                    [&] {
                        const auto v = views();
                        return v.size() > i && v[i].done;
                    },
                    wait_ms),
                where);
    }
    // AuthRig::change for a QStringList (ordinary command SQL on the actual writer).
    void apply(const host::PeerLease &p, const QStringList &sql) {
        change(p, std::vector<QString>(sql.begin(), sql.end()));
    }
    // Holds the owner's next post of `kind` until resume(); the flag turns true once held.
    std::shared_ptr<std::atomic<bool>> hold(StageKind kind) {
        auto held = std::make_shared<std::atomic<bool>>(false);
        Access::pause(*owner, [kind, held](StageKind k) {
            if (k != kind)
                return false;
            held->store(true);
            return true;
        });
        return held;
    }
    void held(const std::shared_ptr<std::atomic<bool>> &h, const char *where) {
        require(QTest::qWaitFor([&] { return h->load(); }, wait_ms), where);
    }
    void resume() { Access::release(*owner); }
    // Every reply handed to the transport, taken once on IO, as bytes.
    const std::vector<std::string> &replies() {
        // After a host stop the IO owner is joined: no IO step; a reply there is unreadable.
        const bool io = !transport->joined();
        if (io)
            transport->on_io([] {}); // the IO queue runs every posted handoff first
        for (auto i = taken_replies.size(); i < transport->handoffs.load(); ++i)
            taken_replies.push_back(!io ? std::string() : transport->on_io([&] {
                return text(success(transport->replies[i]->take(), "IO reply take").bytes);
            }));
        return taken_replies;
    }
    // Rows read the store only while the writer is idle.
    SqlRows rows(const QString &sql) const {
        account_sessions_fixture::Observer o(store.path);
        return o.rows(sql);
    }
    // Credential (revision, verifier) of `account` (hex of its key), empty when absent.
    std::pair<std::string, std::string> credential(const QString &account = "41") const {
        const auto r = rows("SELECT revision_ref,encoded_verifier FROM subathon_local_credentials "
                            "WHERE hex(account_ref)='" +
                            account + "'");
        return r.isEmpty() ? std::pair<std::string, std::string>{}
                           : std::pair{text(r[0][0]), text(r[0][1])};
    }
    // Every account, credential, installation and session row: the "nothing changed" read.
    SqlRows everything() const {
        auto all = rows("SELECT hex(account_ref),application_access_enabled,hex(session_epoch_ref),"
                        "hex(revision_ref) FROM subathon_accounts ORDER BY account_ref");
        all += rows("SELECT hex(account_ref),hex(revision_ref),hex(encoded_verifier) FROM "
                    "subathon_local_credentials ORDER BY account_ref");
        all += store.facts();
        all += store.sessions();
        return all;
    }
    // The full current facts of `account` from the store, as #262's stage would read them.
    CompleteLocalCredentialFacts current(const QString &account = "41") const {
        const auto a = rows("SELECT account_ref,application_access_enabled,session_epoch_ref,"
                            "revision_ref FROM subathon_accounts WHERE hex(account_ref)='" +
                            account + "'");
        const auto i = rows("SELECT installation_ref,session_epoch_ref,revision_ref FROM "
                            "subathon_account_installation");
        require(a.size() == 1 && i.size() == 1, "Current account and installation rows");
        const auto c = credential(account);
        const auto key = text(a[0][0]), inst = text(i[0][0]);
        return {{inst, {key, c.first, c.second}},
                {{inst, key, text(a[0][2]), a[0][1].toInt() == 1}, text(a[0][3])},
                {{inst, text(i[0][1])}, text(i[0][2])},
                {}};
    }
    // with_accepted for accepted login i at UTC `utc_ms` and elapsed `elapsed_ms`.
    std::variant<ll::MintReservation, Category> reserve(std::size_t i, std::uint64_t work,
                                                        std::int64_t utc_ms,
                                                        std::uint64_t elapsed_ms = 2000,
                                                        const QString &account = "41") {
        auto &a = keep->taken.at(i);
        const std::string attempt(a.attempt_ref());
        return owner->with_accepted(a, work, attempt, current(account), utc_ms, elapsed_ms * ms);
    }
    // Live auth requests and whether the permit is held (C:329-338).
    std::uint64_t live_requests() const { return inspect_auth().requests; }
    bool permit_held() const { return inspect_auth().permit_held; }
    // The host releases the permit in its sweep after the last borrow returned
    // (api_host_auth.cpp AuthJob::Impl, host_wake): a bounded wait.
    void released(const char *where) {
        require(QTest::qWaitFor([&] { return !permit_held(); }, wait_ms), where);
    }
};
inline QStringList credential_sql(std::string_view account_hex, std::string_view verifier) {
    QByteArray hex = QByteArray(verifier.data(), qsizetype(verifier.size())).toHex();
    return {QString("UPDATE subathon_local_credentials SET encoded_verifier=X'%1' WHERE "
                    "hex(account_ref)='%2'")
                .arg(QString::fromLatin1(hex), QString::fromLatin1(account_hex))};
}
// Account H (`helper`), enabled, with no local credential.
inline const QStringList helper_account{
    "INSERT INTO subathon_accounts SELECT installation_ref,X'48',1,X'46',X'4b' FROM "
    "subathon_account_installation"};
inline bool category_seen(const ll::AttemptView &v, Category c) {
    return std::find(v.categories.begin(), v.categories.end(), c) != v.categories.end();
}
// LA21 on this rig without a seam: a soft address-space limit 16 MiB above the current
// mapping, so the next 64 MiB hash generation cannot map its work area. Test-only.
struct AddressSpaceCap {
    rlimit before{};
    bool set = false;
    void apply() {
        std::ifstream statm("/proc/self/statm");
        unsigned long long pages = 0;
        require(bool(statm >> pages) && getrlimit(RLIMIT_AS, &before) == 0, "Read the mapping");
        const rlimit cap{rlim_t(pages * sysconf(_SC_PAGESIZE) + (16ull << 20)), before.rlim_max};
        require(set = setrlimit(RLIMIT_AS, &cap) == 0, "Lower the address-space limit");
    }
    void restore() {
        require(!std::exchange(set, false) || setrlimit(RLIMIT_AS, &before) == 0,
                "Restore the address-space limit");
    }
    ~AddressSpaceCap() { (void)(set && setrlimit(RLIMIT_AS, &before) == 0); }
};
} // namespace access008
