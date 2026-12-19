// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "store.hpp"
#include "session_lifecycle_p.hpp"
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
#include <algorithm>
#include <cstring>
#include <future>
#include <QCoreApplication>

namespace session_002 {
using F = LifecycleFailure;
using Source = LifecycleSourceFailure;
using Pub = CredentialPublication;
using Tx = TransactionOutcome;
using Cmd = SessionLifecycleCommand;
using Result = SessionLifecycleCompletion;
using State = InspectedSessionState;
using Page = SessionInspectionPage;
using Meta = SessionCredentialMetadata;
using Identity = LifecycleRecordIdentity;
using Inspect = InspectAccountSessions;
using Revoke = RevokeAccountSession;
using Text = std::string;
using View = std::string_view;
using Clock = std::shared_ptr<CurrentSessionClock>;

// SR 331,333. Read the independent published digest column.
inline Digest vector_digest(char digit) {
    QFile file(QFINDTESTDATA("../../../docs/contracts/session-resolution-v1.md"));
    require(file.open(QIODevice::ReadOnly), "SR vectors");
    while (!file.atEnd()) {
        auto fields = file.readLine().split(char(96));
        if (fields.size() != 5 || fields[1] != QByteArray(64, digit))
            continue;
        const auto raw = QByteArray::fromHex(fields[3]);
        require(raw.size() == 32 && raw.toHex() == fields[3], "Canonical SR digest");
        Digest result;
        std::memcpy(result.data(), raw.data(), 32);
        return result;
    }
    throw std::runtime_error("Missing SR vector");
}
struct Native {
    bool fail_init{}, fail_hash{}, random{}, wiped{}, bad_size{};
    unsigned draws{}, hashes{}, initializations{};
    unsigned char fill = 255;
    const void *published{};
};
inline Native native;
extern "C" {
int __real_sodium_init();
void __real_randombytes_buf(void *, size_t);
void __real_sodium_memzero(void *, size_t);
int __real_crypto_generichash(unsigned char *, size_t, const unsigned char *, unsigned long long,
                              const unsigned char *, size_t);
int __wrap_sodium_init() {
    ++native.initializations;
    return native.fail_init ? -1 : __real_sodium_init();
}
void __wrap_randombytes_buf(void *p, size_t n) {
    ++native.draws;
    native.bad_size |= n != 32;
    if (native.random)
        __real_randombytes_buf(p, n);
    else
        std::memset(p, native.fill, n);
}
void __wrap_sodium_memzero(void *p, size_t n) {
    __real_sodium_memzero(p, n);
    if (p == native.published && n == 64)
        native.wiped = true;
}
int __wrap_crypto_generichash(unsigned char *out, size_t n, const unsigned char *in,
                              unsigned long long len, const unsigned char *key, size_t k) {
    ++native.hashes;
    return native.fail_hash ? -1 : __real_crypto_generichash(out, n, in, len, key, k);
}
}
// Only leak detection scans inside a value. All credential comparisons use whole values.
inline bool leak(View v) {
    return v.find(Text(32, char(255))) != View::npos || v.find(Text(64, 'f')) != View::npos;
}
inline bool leaked{};
inline QtMessageHandler previous{};
inline void messages(QtMsgType t, const QMessageLogContext &c, const QString &m) {
    if (leak(m.toStdString()) || leak(m.toLatin1().toStdString()))
        leaked = true;
    else if (previous)
        previous(t, c, m);
}
inline void scan(const auto &m) {
    leaked |= leak(m.installation_ref) || leak(m.account_ref);
    if constexpr (requires { m.sessions; }) {
        leaked |= leak(m.snapshot_ref) || leak(m.next_after_session_ref.value_or(""));
        for (auto &r : m.sessions)
            leaked |= leak(r.session_ref) || leak(r.record_revision_ref);
    } else
        leaked |= leak(m.session_ref) || leak(m.record_revision_ref);
}
struct Sample : CurrentSessionClock {
    Time now = 1000;
    bool unavailable{};
    int calls{};
    SessionClockResolution sample_current() override {
        ++calls;
        if (unavailable)
            return SessionSourceUnavailable{};
        return SessionClockSample{now};
    }
};
template <class T> LifecycleRead<T> project(AccountSessionRead<T> v) {
    if (auto p = std::get_if<T>(&v))
        return std::move(*p);
    switch (std::get<AccountSessionReadFailure>(v)) {
    case AccountSessionReadFailure::missing:
        return Source::missing;
    case AccountSessionReadFailure::invalid_data:
        return Source::invalid_data;
    case AccountSessionReadFailure::resource_limit:
        return Source::resource_limit;
    default:
        return Source::unavailable;
    }
}
struct Host : Store,
              SessionLifecyclePorts,
              SessionLifetimeSettingsV1,
              SessionRecordIdentityProducer,
              SessionCredentialEmitter {
    Digest d0 = vector_digest('0'), d1 = vector_digest('f');
    LifecycleIngressBinding ingress{"I", "P"};
    LifecycleActor actor{ingress, d0};
    IssueAccountSession issue{ingress, "t"};
    RotateAccountSession rotate{actor};
    LogoutAccountSession logout{actor};
    Inspect inspect{actor, "A", {}, 2};
    Revoke revoke{actor, "A", "S"};
    SessionRecordFacts base = original();
    CurrentAcceptanceFacts facts{login(), {"I", "A", "F", true}, {"I", "E"}, "K", "L", "U", "p"};
    SessionLifetimePolicy policy{"P"};
    SessionLifecycleLimits limits;
    std::shared_ptr<Sample> exec = std::make_shared<Sample>(), pub = std::make_shared<Sample>();
    Text fault, new_key = "T", revision = "Q";
    std::optional<Source> acceptance_failure;
    int bindings{}, actors{}, accepted{}, settings{}, identities{}, writes{}, pages{}, selected{};
    int emissions{}, completions{}, finished{}, publications{}, probes{};
    bool normal{}, valid = true;
    Time staged_acceptance{};
    std::optional<Meta> sent;
    std::optional<Result> last, first;
    std::optional<QVariant> foreign;
    std::optional<SqliteWorkResult> queued;
    std::vector<std::unique_ptr<SessionLifecycleService>> services;
    Host() {
        native = {};
        base.digest = d0;
        seed({physical(base)});
        leaked = false;
        previous = qInstallMessageHandler(messages);
    }
    ~Host() override { qInstallMessageHandler(previous); }
    void at(Time t) { exec->now = pub->now = t; }
    void other() {
        auto r = base;
        r.session_ref = "U";
        r.digest.fill(2);
        seed({physical(base), physical(r)});
        revoke.actor.original_digest = r.digest;
    }
    LifecycleRead<SessionLifetimePolicy>
    load_lifetime_policy(const SessionLifecycleLimits &) override {
        ++settings;
        return policy;
    }
    LifecycleRead<Identity> new_record_identity(std::optional<View> key) override {
        ++identities;
        return Identity{key ? Text(*key) : new_key, revision};
    }
    Pub publish(std::span<const char, 64> token, const Meta &m, SessionClockSample t) override {
        ++emissions;
        scan(m);
        sent = m;
        native.published = token.data();
        const View value(token.data(), 64);
        valid &=
            normal && t.now_utc_ms == pub->now && pub->calls == emissions &&
            std::all_of(value.begin(), value.end(),
                        [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }) &&
            (native.random || value == Text(64, native.fill ? 'f' : '0'));
        if (fault == "throw")
            throw std::runtime_error("Emitter lost");
        if (fault == "unknown")
            return Pub::delivery_unknown;
        if (fault == "invalid")
            return static_cast<Pub>(255);
        if (fault == "suppressed")
            return Pub::suppressed;
        if (fault == "not-requested")
            return Pub::not_requested;
        return Pub::handed_to_emitter;
    }
    struct Unit final : SessionLifecycleUnit {
        Host &h;
        SqliteWorkSession s;
        SqliteAccountSessionUnit store;
        Unit(Host &host, const SqliteWorkSession &session, AccountSessionReadScope scope)
            : h(host), s(session), store(s, scope) {}
        LifecycleRead<std::monostate> check_ingress(const LifecycleIngressBinding &b) override {
            if (b.installation_ref != "I" || b.policy_revision_ref != "P" || h.fault == "ingress")
                return Source::unavailable;
            return std::monostate{};
        }
        LifecycleRead<LifecycleCurrentSession> load_actor(const SessionLookupRequest &q) override {
            ++h.actors;
            auto answer = project(store.read_lifecycle_actor(q, h.limits.resolution));
            if (auto p = std::get_if<LifecycleCurrentSession>(&answer)) {
                if (h.fault == "link" || h.fault == "large")
                    p->current.account.account_ref = "B";
                if (h.fault == "large")
                    p->current.snapshot_ref.resize(4097, 'p');
                if (h.fault == "retention")
                    p->retention = static_cast<Ret>(255);
            }
            return answer;
        }
        LifecycleRead<CurrentAcceptanceFacts> load_accepted(View t) override {
            ++h.accepted;
            if (h.acceptance_failure)
                return *h.acceptance_failure;
            if (t != h.facts.accepted.attempt_ref)
                return Source::missing;
            return h.facts;
        }
        LifecycleRead<SessionLifetimePolicy> load_lifetime_policy() override {
            return h.load_lifetime_policy(h.limits);
        }
        LifecycleRead<Identity> new_record_identity(std::optional<View> k) override {
            auto drawn = h.new_record_identity(k);
            // AS 363–367. Contrast a detected duplicate with malformed success (LC 406–408).
            if (h.fault == "duplicate" && std::get<Identity>(drawn).record_revision_ref == "R")
                return Source::unavailable;
            return drawn;
        }
        LifecycleRead<std::monostate> check_access(const LifecycleAccessRequest &) override {
            return Source::unavailable;
        }
        LifecycleRead<CompleteSessionFacts> load_selected(View i, View a, View k) override {
            ++h.selected;
            auto v = project(store.read_selected(i, a, k));
            if (h.fault == "cas")
                std::get<CompleteSessionFacts>(v).session.record_revision_ref = "old";
            return v;
        }
        LifecycleRead<LifecyclePageFacts>
        load_page(View i, View a, const std::optional<Text> &after, std::uint64_t size) override {
            ++h.pages;
            auto v = project(store.read_page(i, a, after, size));
            if (auto p = std::get_if<LifecyclePageFacts>(&v)) {
                h.probes = int(p->sessions.size());
                if (h.fault == "probe" && !p->sessions.empty())
                    p->sessions.back().account_ref = "B";
                if (h.fault == "bad-page" && !p->sessions.empty())
                    p->sessions.front().account_ref = "B";
            }
            return v;
        }
        Write insert_session(const SessionRecordFacts &r, Ret t,
                             const AcceptedSessionAuthentication &a) override {
            ++h.writes;
            h.staged_acceptance = a.accepted_utc_ms;
            auto w = store.insert_session(r, t, a);
            if (h.fault == "sql" && w == Write::staged)
                (void)s.execute({"INSERT INTO main.absent_session_table VALUES(1)", {}});
            return w;
        }
        Write replace_session(const SessionRecordFacts &old, const SessionRecordFacts &r, Ret t,
                              const AcceptedSessionAuthentication *a) override {
            ++h.writes;
            return store.replace_session(old, r, t, a);
        }
        Write revoke_session(const SessionRecordFacts &old, View rev) override {
            ++h.writes;
            return store.revoke_session(old, rev);
        }
    };
    std::pair<std::unique_ptr<SessionLifecycleUnit>, Clock>
    bind_execution(const SqliteWorkContext &, const SqliteWorkSession &s,
                   const SessionLifecycleLimits &) override {
        AccountSessionReadScope scope{};
        scope.read_scope_ref.fill(std::uint8_t(++bindings));
        return {std::make_unique<Unit>(*this, s, scope), exec};
    }
    Clock bind_publication() override {
        ++publications;
        if (fault == "scope")
            return {};
        return pub;
    }
    using Pair = std::pair<SqliteWriter::Work, SqliteWriter::WorkCompletion>;
    Pair prepare(const Cmd &cmd) {
        auto &svc = services.emplace_back(std::make_unique<SessionLifecycleService>(*this, limits));
        try {
            return take_work(
                svc->make_work(cmd, cmd.index() < 3 ? this : nullptr, [this](Result r) {
                    ++completions;
                    if (r.reply)
                        std::visit([](auto &m) { scan(m); }, *r.reply);
                    last = std::move(r);
                    if (!first)
                        first = last;
                }));
        } catch (const std::exception &e) {
            leaked |= leak(e.what());
            return {};
        }
    }
    bool post(Pair pair) {
        if (!pair.first || !pair.second)
            return false;
        return db.writer.enqueue_work(
                   [this, body = std::move(pair.first)](auto ctx) {
                       normal = false;
                       auto v = body(ctx);
                       if (fault == "after")
                           throw std::runtime_error("Postcommit");
                       return v;
                   },
                   [this, done = std::move(pair.second)](SqliteWorkResult r) {
                       normal =
                           r.transaction == Tx::committed && r.error == WorkError::none && r.value;
                       // Drop or misroute only the private envelope. Preserve real writer outcome.
                       if (fault == "save")
                           foreign = r.value;
                       if (fault == "absent")
                           r.value.reset();
                       if (fault == "wrong")
                           r.value = QVariant(1);
                       if (fault == "foreign")
                           r.value = std::move(foreign);
                       done(std::move(r));
                       ++finished;
                       valid &= last && last->transaction == r.transaction &&
                                last->work_error == r.error;
                   }) == StorageError::none;
    }
    bool wait(int count) {
        return QTest::qWaitFor([&] { return finished == count; }, 10000) && valid &&
               completions == count && !leaked;
    }
    bool call(const Cmd &c) { return post(prepare(c)) && wait(finished + 1); }
    template <class T> const T *reply() {
        if (!last || last->transaction != Tx::committed || last->work_error != WorkError::none ||
            last->failure || !last->reply)
            return nullptr;
        return std::get_if<T>(&*last->reply);
    }
    bool refused(const Cmd &c, F f, int ids = 0, unsigned tokens = 0, int mutations = 0) {
        auto before = image();
        const bool ran = call(c);
        const bool unchanged = image() == before;
        return ran && unchanged && last->failure == f && !last->reply && emissions == 0 &&
               last->transaction == Tx::rolled_back && identities == ids &&
               native.draws == tokens && writes == mutations && !publications;
    }
    bool credential(Time expiry, bool rotating = false) {
        auto expected = image();
        auto r = base;
        r.record_revision_ref = "Q";
        r.digest = d1;
        if (rotating)
            expected[2].clear();
        else {
            r.session_ref = new_key;
            r.lifetime_started_utc_ms = r.authenticated_utc_ms = exec->now;
        }
        r.expires_utc_ms = expiry;
        expected[2].append(physical(r, issue.retention));
        auto exact = [&](const Meta &m) {
            return m.installation_ref == "I" && m.account_ref == "A" &&
                   m.session_ref == r.session_ref && m.record_revision_ref == "Q" &&
                   m.retention == issue.retention &&
                   m.lifetime_started_utc_ms == r.lifetime_started_utc_ms &&
                   m.authenticated_utc_ms == r.authenticated_utc_ms && m.expires_utc_ms == expiry;
        };
        if (!call(rotating ? Cmd(rotate) : Cmd(issue)))
            return false;
        auto m = reply<Meta>();
        return m && exact(*m) && sent && exact(*sent) && image() == expected &&
               last->publication == Pub::handed_to_emitter && emissions == 1 && identities == 1 &&
               native.draws == 1 && !native.bad_size && native.hashes == 1 && native.wiped &&
               exec->calls == 1 && settings == !rotating && writes == 1 &&
               (rotating || (accepted == 1 && staged_acceptance == facts.accepted.accepted_utc_ms));
    }
    bool page(std::vector<Text> keys, std::optional<Text> next = {}, Text self = "S") {
        auto before = image();
        if (!call(inspect))
            return false;
        auto p = reply<Page>();
        if (!p || p->sessions.size() != keys.size() || p->next_after_session_ref != next ||
            p->account_ref != "A" || p->installation_ref != "I" ||
            p->observed_utc_ms != exec->now || p->snapshot_ref.size() != 44 ||
            last->publication != Pub::not_requested)
            return false;
        for (size_t i = 0; i < keys.size(); ++i)
            if (p->sessions[i].session_ref != keys[i] ||
                p->sessions[i].is_requesting_session != (keys[i] == self))
                return false;
        return before == image();
    }
    void keys(std::vector<Text> names) {
        SqlRows rows;
        for (const auto &key : names) {
            auto s = base;
            s.session_ref = key;
            if (!rows.empty())
                s.digest.fill(std::uint8_t(rows.size()));
            rows.append(physical(s));
        }
        seed(rows);
    }
};
} // namespace session_002
