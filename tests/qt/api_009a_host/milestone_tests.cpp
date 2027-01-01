// SPDX-License-Identifier: GPL-3.0-or-later
#include "milestone_fixture.hpp"
#include <algorithm>

using namespace progress_test;
namespace {
constexpr auto path = "/api/v1/milestones/progress"sv;
std::string progress(std::string_view fields = {}) { return request("GET", path, fields); }
std::string details(std::string_view fields = {}) {
    return request("GET", "/api/v1/milestones/details", fields);
}

// P §6 on the real listener. Only the example track differs from TimerStack's sample.
struct Track : AssemblyRig {
    void openTrack(bool seeded = false) {
        config = configuration();
        writeOnce(file, config);
        if (seeded)
            seedBetween();
        auto d = deployment(true);
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(*this),
                                                entropy, static_cast<sd::LiveScheduler &>(*this));
        serving = std::make_unique<pg::Serving>(std::move(d));
        program->start(
            launchArgs(), limits,
            [this](const pg::Program::Bound &bound, auto proceed) {
                writer = &bound.writer;
                serving->start(bound, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    proceed(s == Serve::serving);
                });
            },
            [this](pg::Startup s) { startup = std::move(s); });
        require(QTest::qWaitFor([this] { return startup.has_value(); }, 60000) && ready() &&
                    owner(),
                "owner on example track");
    }

    // Inject a committed M02 observation on a stopped store. The Qt M02 and M02p
    // exercise real credit. M11 below goes through the program's actual first Start.
    void seedBetween() {
        {
            SqliteWriter w;
            require(w.open(db) == StorageError::none, "empty store");
            auto result = std::make_shared<std::optional<MigrationResult>>();
            require(sd::enqueue_fresh_store(w, {}, [result](auto r) { *result = std::move(r); })
                                .error == StorageError::none &&
                        QTest::qWaitFor([result] { return result->has_value(); }, 10000) &&
                        (**result).work.transaction == TransactionOutcome::committed,
                    "sealed store");
        }
        const auto f = std::get<ServerFileConfiguration>(decode_server_file(config));
        seed::commit(db, [&](const SqliteWorkSession &s) {
            (void)s.execute(
                {"INSERT INTO subathon_account_installation VALUES(1,X'49',X'69',X'6a')", {}});
            const auto &t = f.timer;
            const auto &ref = f.configuration_ref;
            const subathon::core::TimerState timer{
                subathon::core::TimerLifecycle::Active, subathon::core::CountdownPhase::Main,
                t.initial_main_ms, t.config.grace_duration_ms, false};
            sd::TimerStartStage stage{
                {"I", t.timer_ref, "L", seed::start_key("\x01"), ref, timer, 1000},
                {"seed-observation", "seed-lineage", 1000},
                {{RetainedKind::configuration, ref}, f.rules_document, {}},
                ref,
                {{ApplicationBalanceKind::score, "t", 1500000000}}};
            require(std::get<sd::TimerStartStageResult>(sd::stage_timer_start(s, stage)) ==
                            sd::TimerStartStageResult::staged &&
                        !retain_server_file(s, f),
                    "committed example score and both retained documents");
        });
    }

    void checkRead(const QJsonDocument &expected) {
        const auto before = snapshot();
        const auto cut = image("subathon_clock_checkpoint");
        const auto head = image("subathon_app_head");
        const auto reply = send(progress(auth()));
        QVERIFY(reply.bytes == ok_reply(payload(reply)));
        QCOMPARE(QJsonDocument::fromJson(bytes_of(payload(reply))), expected);
        QVERIFY(snapshot() == before && image("subathon_clock_checkpoint") == cut &&
                image("subathon_app_head") == head);
    }
};

void representation(std::string_view fields, std::string_view body = {}) {
    TimerStack r;
    r.launch_scripted(r.deployment(true));
    QVERIFY(r.ready());
    const auto reply = r.exchange(progress(fields) + std::string(body));
    QVERIFY(reply == failure("HTTP/1.1 400 Bad Request", "invalid_primitive"));
}

// 1331.2 Q1: only the temporary refusal is asserted. An unregistered GET
// would give the same fixed response, so also demand its Bearer challenge.
void shipped(std::string_view text) {
    TimerStack r;
    r.launch_scripted(r.deployment(true));
    QVERIFY(r.ready());
    const auto reply = r.send(text);
    QVERIFY(reply.closed && reply.bytes == fixed_400);
    QVERIFY(r.exchange(progress()) == unauthorized);
}
} // namespace

class MilestoneTests final : public QObject {
    Q_OBJECT
  private slots:
    void CAP_negotiation() {
        const auto required = post(
            "/api/v1/negotiate",
            R"({"supported_versions":["api.v1"],"required_capabilities":["api.milestone-progress.v1"]})",
            false);
        {
            AssemblyRig noEdge;
            noEdge.configure();
            QVERIFY(noEdge.boot(false));
            QVERIFY(
                noEdge
                    .wire(post("/api/v1/negotiate",
                               R"({"supported_versions":["api.v1"],"required_capabilities":[]})",
                               false))
                    .bytes == ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(noEdge.wire(required).bytes ==
                    failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                            "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
            QVERIFY(noEdge.shutdown());
        }
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        QVERIFY(
            r.exchange(required) ==
            ok_reply(
                R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1","api.timer-lifecycle.v1","api.owner-setup.v1","api.login.v1","api.setup-status.v1","api.setup-trial.v1","api.provider-status.v1","api.overlay-links.v1","api.twitch-setup.v1","api.streamelements-setup.v1","api.contribution-review.v1","api.setup-time.v1","api.setup-rules.v1","api.milestone-details.v1","api.setup-milestones.v1","api.backup-status.v1","api.backup-settings.v1","api.backup-now.v1","api.timer-adjustment.v1","api.credited-support.v1","api.timer-debt.v1"]})"));
    }
    void M02_assembled_paused() {
        Track r;
        r.openTrack(true);
        QVERIFY(r.manual(true, "02") && r.mainTime(true) == 3600000);
        r.checkRead(example("between"));
    }
    void M06_missing() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.owner());
        QVERIFY(r.exchange(progress()) == unauthorized);
    }
    void M07_bearer_origin() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.owner());
        r.exec("UPDATE subathon_account_sessions SET state=1");
        QVERIFY(r.exchange(progress(r.auth() + origin_line)) == forbidden);
    }
    void M07_cookie_marker() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.owner());
        QVERIFY(r.exchange(progress(account_cookie(r.token) + origin_line)) == forbidden);
    }
    void Browser_shipped_refusal_until_1455_1339() {
        Track r;
        r.openTrack();
        QVERIFY(r.startTimer());
        const auto fields = account_cookie(r.token) + std::string(marker) + origin_line;
        QVERIFY(r.exchange(progress(fields)) == unavailable);
        QVERIFY(r.exchange(progress(r.auth())).starts_with("HTTP/1.1 200 OK\r\n"));
    }
    void M08_revoke_track() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.owner());
        auto done = std::make_shared<std::optional<bool>>();
        QCOMPARE(r.program->enqueue(
                     [](SqliteWorkContext context) -> QVariant {
                         auto s = context.begin();
                         const auto trust = combined_permission_graph_trust();
                         SqlitePermissionGraphUnit graph(s, "I", trust);
                         auto stored = std::get<StoredPermissionGraph>(graph.load());
                         std::size_t removed = 0;
                         for (auto &account : stored.use.accounts)
                             removed +=
                                 std::erase_if(account.individual_entries, [](const auto &entry) {
                                     return entry.operation == "milestone.progress.read";
                                 });
                         if (removed != 1 || graph.replace_use(stored.revision, stored.use) !=
                                                 PermissionGraphWrite::staged)
                             return {};
                         s.commit();
                         return 1;
                     },
                     [done](SqliteWorkResult w) {
                         *done = w.transaction == TransactionOutcome::committed && w.value;
                     }),
                 StorageError::none);
        QVERIFY(QTest::qWaitFor([done] { return done->has_value(); }, 10000) && **done);
        QVERIFY(r.exchange(TimerStack::get(r.auth())) == ok_reply(l01));
        // No head: observing before permission would return 503.
        QVERIFY(r.exchange(progress(r.auth())) == forbidden);
    }
    void M11_G3_first_start() {
        Track r;
        r.openTrack();
        const auto before = r.snapshot();
        const auto initial = r.exchange(progress(r.auth()));
        QVERIFY(r.snapshot() == before && !r.count("subathon_app_head"));
        QVERIFY(r.startTimer());
        auto zero = example("before-first").object();
        zero["score_micro_points"] = "0";
        zero["remaining_micro_points"] = "1000000000";
        QVERIFY(initial == unavailable);
        r.checkRead(QJsonDocument(zero));
    }
    // #1793, GET /api/v1/milestones/details.
    void A1_details_capability() {
        const auto offer = [](std::string_view required) {
            return post("/api/v1/negotiate",
                        R"({"supported_versions":["api.v1"],"required_capabilities":[)" +
                            std::string(required) + "]}",
                        false);
        };
        const auto required = offer(R"("api.milestone-details.v1")");
        AssemblyRig noEdge;
        noEdge.configure();
        QVERIFY(noEdge.boot(false));
        QVERIFY(noEdge.wire(offer("")).bytes ==
                ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
        QVERIFY(noEdge.wire(required).bytes ==
                failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                        "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        QVERIFY(noEdge.shutdown());
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        QCOMPARE(
            bytes_of(r.exchange(required)),
            bytes_of(ok_reply(
                R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1",)"
                R"("api.timer-lifecycle.v1","api.owner-setup.v1","api.login.v1",)"
                R"("api.setup-status.v1","api.setup-trial.v1","api.provider-status.v1",)"
                R"("api.overlay-links.v1","api.twitch-setup.v1","api.streamelements-setup.v1",)"
                R"("api.contribution-review.v1","api.setup-time.v1","api.setup-rules.v1",)"
                R"("api.milestone-details.v1","api.setup-milestones.v1","api.backup-status.v1","api.backup-settings.v1","api.backup-now.v1","api.timer-adjustment.v1","api.credited-support.v1","api.timer-debt.v1"]})")));
    }
    void A2_details_missing() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.owner());
        QCOMPARE(bytes_of(r.exchange(details())), bytes_of(unauthorized));
    }
    void A3_details_revoked_track() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.owner());
        auto done = std::make_shared<std::optional<bool>>();
        const auto admitted = r.program->enqueue(
            [](SqliteWorkContext context) -> QVariant {
                auto s = context.begin();
                const auto trust = combined_permission_graph_trust();
                SqlitePermissionGraphUnit graph(s, "I", trust);
                auto stored = std::get<StoredPermissionGraph>(graph.load());
                std::size_t removed = 0;
                for (auto &account : stored.use.accounts)
                    removed += std::erase_if(account.individual_entries, [](const auto &entry) {
                        return entry.operation == "milestone.progress.read";
                    });
                if (removed != 1 ||
                    graph.replace_use(stored.revision, stored.use) != PermissionGraphWrite::staged)
                    return {};
                s.commit();
                return 1;
            },
            [done](SqliteWorkResult w) {
                *done = w.transaction == TransactionOutcome::committed && w.value;
            });
        QVERIFY(admitted == StorageError::none &&
                QTest::qWaitFor([done] { return done->has_value(); }, 10000) && **done);
        // No head: observing before permission would return 503.
        QCOMPARE(bytes_of(r.exchange(details(r.auth()))), bytes_of(forbidden));
    }
    void A4_details_first_start() {
        Track r;
        r.openTrack();
        const auto before = r.snapshot();
        QCOMPARE(bytes_of(r.exchange(details(r.auth()))), bytes_of(unavailable));
        QVERIFY(r.snapshot() == before && r.startTimer());
        const auto after = r.snapshot();
        QCOMPARE(bytes_of(r.exchange(details(r.auth()))),
                 bytes_of(ok_reply(detailsOf(started(), {}))));
        QVERIFY(r.snapshot() == after);
    }
    void M16_query_shipped_refusal_until_1455_1339() {
        shipped(request("GET", "/api/v1/milestones/progress?", ""));
    }
    void M16_body() { representation("Content-Length: 1\r\n", "x"); }
    void M16_type() { representation("Content-Type: application/json\r\n"); }
    void M16_conditional() { representation("If-None-Match: *\r\n"); }
    void M17_post_shipped_refusal_until_1455_1339() { shipped(post(path, "{}")); }
};
QTEST_GUILESS_MAIN(MilestoneTests)
#include "milestone_tests.moc"
