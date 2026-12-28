// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "connector_intake_owner_p.hpp"
#include "credit_fixture.hpp"
#include <subathon/server/streamelements_intake_profile.hpp>

using namespace api009a4;
namespace {
namespace ws = websocket_client;
namespace se = streamelements_intake;
namespace astro = streamelements_astro;
using Verdict = astro::Status;
const ci::Scope twitchScope{"I", "twitch", "1001", "eventsub"};
const ci::Scope astroScope{"I", "streamelements", "room-1", "astro"};

// #1348 and #1078 CUT1: inclusive, no position, planned generation.
QByteArray cut(const ci::Selection &s) {
    auto field = [](QByteArray value) {
        auto n = value.size();
        return QByteArray(1, char(n >> 24)) + char(n >> 16) + char(n >> 8) + char(n) + value;
    };
    bool tw = s.scope == twitchScope;
    return QByteArray("CUT1") + char(1) +
           field(tw ? "twitch.eventsub.live-only.v1" : "streamelements.astro.live-only.v1") +
           field(tw ? "twitch.eventsub.message" : "streamelements.tip") + char(0) +
           field(s.fence.generation) +
           field(tw ? "twitch.eventsub.first-connect.v1" : "streamelements.astro.first-connect.v1");
}

struct Providers final : twitch::HttpPort {
    Credit c;
    QThread thread;
    QObject worker;
    std::optional<std::string> broadcaster{"1001"};
    std::function<void(ws::Event)> twitchSink, astroSink;
    std::function<void()> retry;
    std::function<void()> opening; // called at every Open, before it counts
    std::int64_t now{};
    std::string nonce;
    std::uint64_t connection{};
    std::atomic<int> opens{}, creates{};
    int tipOpens{}, tipCloses{}; // of StreamElements alone, which connects on Qt
    std::atomic<bool> afterActivation{true};
    std::vector<std::string> requests; // the address of every HTTP call
    int selected;
    bool generated; // the server made the callback address
    IntakePolicy policy;
    std::unique_ptr<Intake> intake;

    struct Socket final : ws::Port {
        Providers &p;
        explicit Socket(Providers &owner) : p(owner) {}
        void execute(const ws::Command &cmd) override {
            if (auto open = std::get_if<ws::Open>(&cmd)) {
                if (p.opening)
                    p.opening();
                // A separate reader at the first Open can see only committed cuts.
                if (p.c.r.count("subathon_intake_sources WHERE cut IS NOT NULL "
                                "AND frontier IS NULL") != p.selected)
                    p.afterActivation = false;
                ++p.opens;
                if (open->url == streamelements_astro_session::endpoint) {
                    p.connection = open->id;
                    ++p.tipOpens;
                }
            } else if (std::holds_alternative<ws::Close>(cmd)) {
                p.tipCloses += QThread::currentThread() != &p.thread;
            } else if (auto send = std::get_if<ws::Send>(&cmd)) {
                auto json = QJsonDocument::fromJson(QByteArray::fromStdString(send->text)).object();
                auto data = json["data"].toObject();
                if (json["type"] == "subscribe" && !data.contains("room") &&
                    data["topic"] == "channel.tips" && data["token"] == QString(12, 'x'))
                    p.nonce = json["nonce"].toString().toStdString();
            }
        }
    };
    std::variant<twitch::HttpResponse, twitch::TransportFailure>
    exchange(const twitch::HttpRequest &r) override {
        requests.push_back(r.url);
        auto body = QJsonDocument::fromJson(QByteArray::fromStdString(r.form_body)).object();
        if (QThread::currentThread() != &thread ||
            body["condition"].toObject()["broadcaster_user_id"] != "1001")
            return twitch::TransportFailure::not_sent;
        ++creates;
        return twitch::HttpResponse{
            202,
            {},
            R"({"data":[{"type":")" + body["type"].toString().toStdString() +
                R"(","version":"1","status":"enabled","transport":{"session_id":"room"}}]})"};
    }
    void authorize(std::function<void(BroadcasterGrant)> start) {
        QMetaObject::invokeMethod(
            &worker,
            [start] {
                start({[](auto) {},
                       [](const twitch::ScopeSet &scopes) -> twitch::Outcome<TwitchLease> {
                           const std::vector<unsigned char> access(12, 'a');
                           return TwitchLease{
                               {twitch::SecretBytes::copy_of(access), 1, "1001", scopes}, "client"};
                       },
                       [](auto generation) { return generation == 1; }, [](auto) {}, [](auto) {},
                       [] { return ConnectorReport{}; }});
            },
            Qt::QueuedConnection);
    }
    explicit Providers(bool twitch = false, bool astro = true, QByteArray trigger = {},
                       bool wait = false)
        : Providers(providerFile(twitch, astro, trigger), int(twitch) + int(astro), wait) {}
    // `file` is complete before Start and names this many providers. With `automatic` the stored
    // set and `broadcaster` decide about Twitch, and without a broadcaster no link was found.
    explicit Providers(const QByteArray &file, int providers = 1, bool wait = false,
                       bool automatic = false)
        : c(file), selected(providers), generated(automatic) {
        require(c.follows(80000) && c.r.program->providers().is_open(), "acknowledged W1");
        if (wait)
            broadcaster.reset();
        setup();
        attach();
    }
#ifdef WRITER_PROFILE_889
    struct BeforeStart {};
    Providers(bool twitch, bool astro, BeforeStart wait)
        : Providers(providerFile(twitch, astro), int(twitch) + int(astro), wait) {}
    Providers(const QByteArray &file, int providers, BeforeStart)
        : c(file, false), selected(providers), generated(false) {
        setup();
    }
#endif
    void setup() {
        worker.moveToThread(&thread);
        thread.start();
        policy = {"I",
                  [this] { return broadcaster; },
                  nullptr,
                  rs::ChainStoreLimits{},
                  [](auto use) { use(std::vector<unsigned char>(12, 'x')); },
                  [this](auto start) { authorize(start); }};
        if (generated)
            policy.automatic = [this] {
                return IntakePolicy::Automatic{registered_members(c.r.db, "I"), broadcaster,
                                               !broadcaster};
            };
    }
    void attach() {
        ProviderIO io{[this](auto sink) {
                          (QThread::currentThread() == &thread ? twitchSink : astroSink) =
                              std::move(sink);
                          return std::make_unique<Socket>(*this);
                      },
                      *this, [this] { return twitch_eventsub_session::Now{now, 1000 + now}; },
                      [this](auto at, auto wake) {
                          if (QThread::currentThread() != &thread)
                              retry = at ? std::move(wake) : std::function<void()>{};
                      }};
        intake = std::make_unique<Intake>(*c.r.program, io, policy);
        intake->enroll();
    }
    void detach() {
        bool drained = false;
        intake->stop([&] { drained = true; });
        if (!QTest::qWaitFor([&] { return drained; }, 10000))
            qFatal("Intake did not drain");
        intake.reset();
    }
    // The next server process on the same store. It connects again after its start. `damage`
    // changes the closed store.
    void relaunch(const QStringList &damage = {}) {
        if (intake)
            detach();
        c.rules.reset();
        c.r.stop();
        if (!damage.empty())
            account_sessions_fixture::corrupt(c.r.db, damage);
        c.launch();
        opens = tipOpens = tipCloses = 0;
        attach();
    }
    bool reconnect() {
        astroSink(ws::Closed{connection, {1001, {}, {}}});
        now += 1000;
        if (!retry)
            return false;
        std::exchange(retry, {})();
        return ack();
    }
    ~Providers() {
        if (intake)
            detach();
        auto qt = QThread::currentThread();
        QMetaObject::invokeMethod(
            &worker, [&] { worker.moveToThread(qt); }, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
    }
    IntakeResult drive() {
        return awaitResult<IntakeResult>([&](auto done) { intake->drive(done); });
    }
    bool activate() {
        auto result = drive();
        if (!result.lanes || result.lanes->configuration.execution_principal != "A" ||
            result.lanes->activation.sources.size() != selected ||
            !QTest::qWaitFor([&] { return opens == selected; }, 5000) || !afterActivation)
            return false;
        auto &set = *result.lanes;
        for (const auto &lane : set.configuration.lanes) {
            bool tw = lane.member.scope == twitchScope;
            if ((tw && !set.twitch) || (!tw && !set.astro))
                return false;
            auto s = tw ? set.twitch->active : set.astro->source;
            if (s.scope != (tw ? twitchScope : astroScope) || lane.member.scope != s.scope ||
                !lane.member.primary || lane.planned_generation != s.fence.generation ||
                lane.profile_revision != s.profile || s.profile.isEmpty() ||
                !std::ranges::any_of(set.activation.sources, [&](const auto &row) {
                    return row.scope == s.scope && row.fence == s.fence && row.cut == cut(s) &&
                           !row.frontier;
                }))
                return false;
        }
        return set.configuration.lanes.size() == selected;
    }
    void event(ws::Event input) {
        QMetaObject::invokeMethod(
            &worker,
            [&] {
                if (twitchSink)
                    twitchSink(std::move(input));
            },
            Qt::BlockingQueuedConnection);
    }
    bool welcome() {
        if (!activate())
            return false;
        event(ws::Opened{1});
        event(ws::Text{
            1,
            R"({"metadata":{"message_type":"session_welcome"},"payload":{"session":{"id":"room","keepalive_timeout_seconds":10}}})"});
        return creates == 4;
    }
    bool ack() {
        if (!astroSink || !connection)
            return false;
        nonce.clear();
        astroSink(ws::Opened{connection});
        astroSink(ws::Text{connection, R"({"type":"welcome"})"});
        if (nonce.empty())
            return false;
        astroSink(
            ws::Text{connection, R"({"type":"response","nonce":")" + nonce +
                                     R"(","data":{"topic":"channel.tips","room":"room-1"}})"});
        auto report = intake->status().astro;
        return report && report->connector.connection == ConnectorConnection::connected;
    }
    // A receipt names no contribution yet, also when it is admitted (#1587).
    bool final(std::string frame, std::uint64_t count, Verdict verdict,
               std::optional<ci::HoldReason> hold = {}) {
        astroSink(ws::Text{connection, std::move(frame)});
        auto r = drive().astro;
        if (!r || r->completions != count || !r->terminal || r->terminal->verdict != verdict) {
            const auto got = r && r->terminal ? r->terminal->verdict : std::nullopt;
            qInfo("tip %d: verdict %d, expected %d", r ? int(r->completions) : -1,
                  got ? int(*got) : -1, int(verdict));
            return false;
        }
        auto &o = r->terminal->intake;
        if (!o.completion || !o.result || o.result->contribution)
            return false;
        auto w = std::get_if<SqliteWorkResult>(&*o.completion);
        return w && w->transaction == Tx::committed && w->error == WorkError::none &&
               o.result->hold == hold;
    }
    // Only tips recorded before #1587, or none.
    bool audit(int originals) {
        drive();
        auto entries = c.r.inspect("SELECT provenance FROM subathon_intake_entries");
        if (entries.size() != originals)
            return false;
        for (auto &row : entries) {
            auto captured = ci::owner::decode_capture(row[0].toByteArray());
            if (!captured || !captured->item.position.isEmpty() ||
                !captured->item.disjointness_proof.isEmpty())
                return false;
        }
        return c.r.count("subathon_receipts") == originals &&
               c.r.count("subathon_intake_entries WHERE phase=2 AND receipt_id IS NOT NULL "
                         "AND contribution_id IS NULL") == originals &&
               !c.r.count("subathon_contributions") && !c.r.count("subathon_rule_intake") &&
               !c.r.count("subathon_intake_holds") && !c.r.count("subathon_app_operations") &&
               c.follows(80000);
    }
};
} // namespace
