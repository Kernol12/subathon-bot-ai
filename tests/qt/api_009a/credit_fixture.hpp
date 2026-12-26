// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../support/acct_004_award_ports.hpp"
#include "../support/sqlite_live_financial_refunds_fixture.hpp"
#include "clock_head_move_p.hpp"
#include "program/intake.hpp"
#include "program/milestone_read.hpp"
#include "start_fixture.hpp"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>
#include <subathon/server/connector_history_profile.hpp>
#include <subathon/server/rule_action_authority.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

namespace api009a4 {
using namespace api009a3;
namespace ci = connector_intake;
namespace rs = rule_chain_state;
namespace tw = twitch_intake;
namespace es = twitch_eventsub;
using Outcome = rs::TurnOutcome;
constexpr StorageLimits limits{64, 4096, 65536, 33554432, 8192, 33554432};

// One file per store, provisioned before Start. The base rule selects 250 bits.
// G2 has two immutable targets, in points in the file.
inline QByteArray fileFor(int main = 80000, bool capped = false, QByteArray amount = "5000",
                          bool points = false) {
    auto bytes = edit(f(), "3600000", QByteArray::number(main));
    if (capped)
        bytes = edit(bytes, R"("maximum_main_ms": null)", R"("maximum_main_ms": 82000)");
    bytes =
        edit(bytes, R"("kind": "subscription", "condition": [])",
             R"("kind":"cheer","condition":[{"count":{"field":"bits","op":"equal","value":250}}])");
    bytes = edit(bytes, R"("fixed": "60000")", R"("fixed": ")" + amount + "\"");
    if (points) {
        bytes = edit(bytes, R"("milliseconds", "target_ref": "main")",
                     R"("micro_points", "target_ref": "track")");
        bytes = edit(bytes, "\"100\"", "\"1000\"");
        return edit(bytes, "\"250.5\"", "\"2000\"");
    }
    auto root = QJsonDocument::fromJson(bytes).object();
    root["milestones"] = QJsonObject{{"track_ref", "track"}, {"targets", QJsonArray{}}};
    return QJsonDocument(root).toJson();
}

template <class T> T awaitResult(auto submit) {
    auto reply = std::make_shared<std::optional<T>>();
    submit([reply](T value) { *reply = std::move(value); });
    require(QTest::qWaitFor([reply] { return reply->has_value(); }, 10000), "completion");
    return std::move(**reply);
}
// #1781: the tag of a Credit whose event runs with more milestones than the start allows.
struct StartedOver {};
struct Credit {
    StartRig r;
    ServerFileConfiguration file;
    std::unique_ptr<RulePorts> rules;
    // `initial` is the writer profile of the first launch only.
    explicit Credit(QByteArray bytes = fileFor(), bool start = true,
                    const StorageLimits &initial = limits)
        : file(resolved(decode_server_file(bytes))) {
        r.bytes = bytes;
        r.prepare();
        launch(initial);
        if (start)
            begin();
    }
    // The grant and the file are those of `bytes`. Only the launch uses `few`, the same file with
    // fewer milestones. The settings of `bytes` are then published before the first Start.
    Credit(StartedOver, const QByteArray &bytes, const QByteArray &few)
        : file(resolved(decode_server_file(bytes))) {
        r.bytes = bytes;
        r.prepare();
        r.bytes = few;
        require(r.launch(limits).status == Status::ready, "program ready");
        r.bytes = bytes;
        Rig::write(r.file, bytes);
        r.program->publish(work([](auto &) {}),
                           std::make_unique<const ServerFileConfiguration>(file));
        rules = std::make_unique<RulePorts>(*r.program, "I", "A");
        begin();
    }
    void launch(const StorageLimits &writer = limits) {
        require(r.launch(writer).status == Status::ready, "program ready");
        rules = std::make_unique<RulePorts>(*r.program, "I", "A");
    }
    void begin() {
        require(r.call(Route::start, start_01) == disposition("started") &&
                    !r.program->unavailable(),
                "Start W1 acknowledged");
    }
    void reopen() {
        rules.reset();
        r.stop();
        launch();
    }
    template <class Body> SqliteWorkResult work(Body body) {
        std::exception_ptr error;
        auto result = qt_test_support::run_work(
            *r.writer,
            [&](SqliteWorkContext ctx) -> QVariant {
                auto s = ctx.begin();
                try {
                    body(s);
                    s.commit();
                } catch (...) {
                    error = std::current_exception();
                    throw;
                }
                return 1;
            },
            10000);
        if (error)
            std::rethrow_exception(error);
        require(result.transaction == Tx::committed && result.error == WorkError::none,
                "committed writer work");
        return result;
    }
    ApplicationStateSnapshot head() {
        ApplicationStateSnapshot h{};
        work([&](auto &s) { h = SqliteApplicationBundleStore(s).read_state().value(); });
        return h;
    }
    RuleEntry enter() {
        return awaitResult<RuleEntry>([&](auto done) { rules->start(done); });
    }
    RuleTurn step() {
        return awaitResult<RuleTurn>([&](auto done) { rules->drive_one(done); });
    }
    bool turn(Outcome expected) {
        auto value = step();
        auto t = std::get_if<rs::Turn>(&value);
        return t && t->outcome == expected;
    }
    bool follows(std::int64_t main, std::int64_t score = 0, std::int64_t debt = 0) {
        auto h = head();
        auto m = sd::clock_head::decode_sas1(h.envelope.document);
        auto balances = [&](const auto &b) {
            return b.size() == 1 && b[0].kind == ApplicationBalanceKind::score &&
                   b[0].target_ref == "track" && b[0].units == score;
        };
        return m && m->configuration == file.configuration_ref &&
               m->configuration == h.configuration_ref && m->timer.main_remaining_ms == main &&
               h.timer.main_remaining_ms == main && m->debt == debt && h.time_debt_ms == debt &&
               balances(m->balances) && balances(h.balances) &&
               r.inspect("SELECT base_token,main_ms FROM subathon_clock_checkpoint") ==
                   SqlRows{{QByteArray::fromStdString(h.token), qlonglong(main)}};
    }
    void manual(bool on) {
        require(r.call(Route::manual_pause, api009a3::pause(on, on ? "02" : "03")) ==
                    disposition("applied"),
                "manual pause change");
    }
};

// #1771. The stored milestone history of a store, written here from
// sqlite-milestone-target-edits-v1 revision 3 and sqlite-milestone-groups-v1 revision 2, never from
// a product result. `targets` are micro-points of "m1", "m2" and so on. Every table is compared
// whole.
constexpr qint64 point = 1000000;
using Targets = std::vector<qint64>;
// One credited unit that reached milestones: its receipt, the score after it and how many.
struct Reached {
    int receipt;
    qint64 score;
    int count, unit = 1;
};
inline QByteArray framed(const QByteArray &text) {
    QByteArray size(4, '\0');
    qToBigEndian(quint32(text.size()), size.data());
    return size + text;
}
// [63] of rule-chain-state-v1: the SHA-256 of the framed namespace, root and unit.
inline QByteArray unitOperation(int receipt, int unit) {
    return QCryptographicHash::hash(framed("rule-chain.operation") +
                                        framed("rule-intake:" + QByteArray::number(receipt)) +
                                        framed("U" + QByteArray::number(unit)),
                                    QCryptographicHash::Sha256)
        .toHex();
}
inline void stored(Credit &c, const char *what, const QString &sql, const SqlRows &expected) {
    SqliteReader reader;
    require(reader.open(c.r.db) == StorageError::none, "milestone reader");
    const auto result = reader.read({sql, {}}, 4096);
    require(result.error == StorageError::none, "milestone rows read");
    require(result.rows == expected, "milestones: " + std::string(what) + ", rows " +
                                         std::to_string(result.rows.size()) + ", expected " +
                                         std::to_string(expected.size()));
}
// What the first Start writes for the targets.
inline void definition(Credit &c, const Targets &targets) {
    const QByteArray I = "I", R = QByteArray::fromStdString(c.file.configuration_ref),
                     track = QByteArray::fromStdString(c.file.milestones.track_ref);
    const QString name = "FROM subathon_milestone_definition_";
    stored(c, "definition",
           "SELECT installation_ref,track_ref,definition_revision,configuration_ref,"
           "typeof(predecessor_revision) " +
               name + "versions",
           {{I, track, R, R, QString("null")}});
    SqlRows rows;
    for (std::size_t i = 0; i < targets.size(); ++i)
        rows.append({I, track, R, qint64(i) + 1, "m" + QByteArray::number(i + 1), targets[i]});
    stored(c, "targets", "SELECT * " + name + "targets ORDER BY ordinal", rows);
    stored(c, "definition head", "SELECT * " + name + "heads", {{I, track, R}});
}
// The empty prefix of the Start and what each of `credits` added, in this order.
inline void reached(Credit &c, const Targets &targets, const std::vector<Reached> &credits) {
    const QByteArray I = "I", R = QByteArray::fromStdString(c.file.configuration_ref),
                     track = QByteArray::fromStdString(c.file.milestones.track_ref);
    const QString null = "null";
    QByteArray head = "start";
    SqlRows members, groups, revisions{{I, track, head, 0}};
    QList<SqlRow> kept;
    for (const auto &credit : credits) {
        const auto operation = unitOperation(credit.receipt, credit.unit);
        head = "rule-chain.state:" + operation;
        for (int i = 0; i < credit.count; ++i) {
            const auto position = kept.size() + 1;
            const auto number = QByteArray::number(position);
            const auto occurrence = "rule-chain.achieved:" + operation + ":" + number;
            const SqlRow facts{"m" + number, R, targets.at(std::size_t(position - 1)), credit.score,
                               head};
            groups.append(SqlRow{occurrence, I, operation, position} + facts +
                          SqlRow{null, null, 1});
            kept.append(SqlRow{position} + facts + SqlRow{0, I, operation, occurrence, null, null});
        }
        for (const auto &member : kept)
            members.append(SqlRow{I, track, head} + member);
        revisions.append({I, track, head, kept.size()});
    }
    const QString prefix = "subathon_milestone_prefix_";
    stored(c, "members",
           "SELECT installation_ref,track_ref,prefix_revision,ordinal,milestone_ref,"
           "definition_revision,target_micro_points,score_micro_points,completion_context_ref,"
           "origin,operation_scope,operation_ref,application_occurrence_ref,typeof(edit_ref),"
           "typeof(edit_occurrence_ref) FROM " +
               prefix + "members JOIN " + prefix +
               "revisions USING(installation_ref,track_ref,prefix_revision) "
               "ORDER BY prefix_length,ordinal",
           members);
    stored(c, "groups",
           "SELECT occurrence_ref,operation_scope,operation_ref,queue_order,milestone_ref,"
           "definition_revision_ref,target_micro_points,score_micro_points,"
           "completion_context_ref,typeof(presentation_ms),typeof(gap_ms),released "
           "FROM subathon_milestone_groups ORDER BY queue_order",
           groups);
    stored(c, "revisions", "SELECT * FROM " + prefix + "revisions ORDER BY prefix_length",
           revisions);
    stored(c, "prefix head", "SELECT * FROM " + prefix + "heads", {{I, track, head}});
    stored(c, "actions, edits and jobs",
           "SELECT (SELECT count(*) FROM subathon_milestone_actions),"
           "(SELECT count(*) FROM subathon_milestone_edit_operations),"
           "(SELECT count(*) FROM subathon_app_jobs)",
           {{0, 0, 0}});
}
// A store of an older version, or one before its first Start.
inline void noHistory(Credit &c) {
    for (const auto *table : {"definition_versions", "definition_targets", "definition_heads",
                              "prefix_revisions", "prefix_members", "prefix_heads", "groups"})
        require(!c.r.count(QString("subathon_milestone_") + table),
                std::string("no milestone row in ") + table);
}
// Count, deficit, remaining, earned and span as the writer reads them. -1 is null. Empty without
// an answer.
inline std::vector<qint64> figures(Credit &c) {
    std::vector<qint64> out;
    c.work([&](auto &s) {
        const auto read = ProgramMilestones{}.progress(s, c.file, c.file.configuration_ref);
        const auto &data = std::get<std::optional<core::MilestoneProgressionData>>(read);
        if (!data)
            return;
        const auto &p = data->projection;
        out = {qint64(data->completed_prefix.size()), qint64(p.track_deficit_micro_points),
               p.remaining_micro_points ? qint64(*p.remaining_micro_points) : -1,
               p.interval ? qint64(p.interval->earned_micro_points) : -1,
               p.interval ? qint64(p.interval->span_micro_points) : -1};
    });
    return out;
}

// #1793. The details read, which changes nothing.
inline milestone::Reply details(Credit &c) {
    const auto image = c.r.image();
    SqliteReader reader;
    require(reader.open(c.r.db) == StorageError::none, "details reader");
    auto reply = milestone::details(reader, &c.file);
    require(c.r.image() == image, "details only read");
    return reply;
}
// Its whole body, written here from http-api-milestone-progress-v1 section 2.1: the targets as in
// definition(), the figures as in figures(), a time for each reached milestone or none at all,
// and the name of all of them. An empty name is null.
struct Details {
    Targets targets;
    qint64 score;
    std::vector<qint64> figures, times;
    QString name = {};
};
inline milestone::Reply shows(Credit &c, const Details &expected) {
    const auto number = [](qint64 n) {
        return n < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(QString::number(n));
    };
    QJsonArray milestones;
    for (std::size_t i = 0; i < expected.targets.size(); ++i)
        milestones.append(QJsonObject{
            {"milestone_ref", QString::fromLatin1(("m" + QByteArray::number(i + 1)).toHex())},
            {"target_micro_points", number(expected.targets[i])},
            {"name", expected.name.isEmpty() ? QJsonValue(QJsonValue::Null) : expected.name},
            {"reached_utc_ms", number(i < expected.times.size() ? expected.times[i] : -1)}});
    const auto &f = expected.figures;
    const QJsonObject body{
        {"track_ref",
         QString::fromLatin1(QByteArray::fromStdString(c.file.milestones.track_ref).toHex())},
        {"score_micro_points", number(expected.score)},
        {"milestones", milestones},
        {"completed_count", number(f.at(0))},
        {"deficit_micro_points", number(f.at(1))},
        {"remaining_micro_points", number(f.at(2))},
        {"interval", f.at(3) < 0
                         ? QJsonValue(QJsonValue::Null)
                         : QJsonValue(QJsonObject{{"earned_micro_points", number(f[3])},
                                                  {"span_micro_points", number(f.at(4))}})}};
    auto reply = details(c);
    require(reply.status == 200 && QJsonDocument::fromJson(QByteArray::fromStdString(reply.body)) ==
                                       QJsonDocument(body),
            "details " + std::to_string(reply.status) + ' ' + reply.body.substr(0, 400));
    return reply;
}

// #811 controlled fixture only. Grant this single synthetic lane on the
// disposable store. No program provider startup, key or deployment policy.
struct Cheer final : ci::StartupAuthority, ci::StartupProfileRegistry {
    Credit &c;
    tw::Registration reg{tw::scope("I", "1001"), "registry", "profile", "cursor", "live"};
    tw::History history{reg};
    tw::Live live;
    std::shared_ptr<const ci::StartupProfile> profile = tw::profile(reg, history, live);
    ci::StartupConfiguration cfg{"I", "v1", "A", {}};
    ci::Selection selected{reg.scope, {}, reg.profile_revision};
    ci::StartupDecision resolve(const SqliteWorkSession &,
                                const ci::StartupAuthorityRequest &q) override {
        if (q.scope != reg.scope)
            return ci::StartupDenied{};
        return ci::StartupPermit{q.action, q.scope, "A",        "account",
                                 "grant",  "A",     "decision", q.policy_revision};
    }
    std::shared_ptr<const ci::StartupProfile> select(const ci::Scope &scope, const QByteArray &name,
                                                     const QByteArray &cursor) override {
        return scope == reg.scope && name == reg.profile_revision && cursor == reg.cursor_contract
                   ? profile
                   : nullptr;
    }
    ci::StartupOwner startup;
    explicit Cheer(Credit &credit, bool production_context = false)
        : c(credit),
          startup(*c.r.writer, cfg, *this, *this, ci::StartupExecutionAccount{"I", "A"}) {
        auto frame = [](QByteArray b) { return QByteArray(3, 0) + char(b.size()) + b; };
        ci::PolicyMember member{
            reg.scope, "individual",
            "main",    "overlap",
            true,      frame("lane") + frame("A") + frame("profile") + frame("cursor")};
        cfg.lanes.append({member, "lane", "first", "live", "profile", "cursor", true});
        auto bind = [&](auto submit) {
            auto o = awaitResult<ci::StartupOutcome>(
                [&](auto done) { require(submit(done) == StorageError::none, "lane admitted"); });
            require(o.work && o.work->transaction == Tx::committed && o.result &&
                        o.result->status == ci::IntakeStatus::committed && o.result->projection,
                    "lane committed");
            selected.fence = o.result->projection->sources.front().fence;
        };
        bind([&](auto done) {
            return ci::register_first(
                startup, {"I", "v1", {reg.scope}, {}, {member}, {{reg.scope, "first"}}}, done);
        });
        bind([&](auto done) {
            return ci::activate_first(
                startup,
                {1, "v1", cfg.mode, {{reg.scope, selected.fence, "live", "activation", {}}}}, done);
        });
        c.work([&](auto &s) {
            SqliteRetainedContextStore refs(s);
            require(refs.retain(
                        {{RetainedKind::configuration, "policy"}, "require_evidence_review", {}}) ==
                            RetainDisposition::inserted &&
                        refs.retain({{RetainedKind::arrival_context, "context"},
                                     production_context ? "empty.v1" : "empty",
                                     ConfigurationReference{c.file.configuration_ref}}) ==
                            RetainDisposition::inserted,
                    "retain arrival parents");
        });
    }
    core::ReceiptArrival arrival() const {
        return {1000, "connection", c.file.configuration_ref, "context"};
    }
    ci::IntakeResult submit(auto run) {
        ci::OwnerInputs inputs{
            [this](auto, const auto &scope) {
                return scope == reg.scope ? ci::Authorization::allowed : ci::Authorization::denied;
            },
            history,
            [this](const auto &) {
                core::ContributionConditions facts{};
                facts.review = core::ContributionReview::not_required;
                facts.settlement = core::SettlementGate::clear;
                facts.evidence_admission = {
                    core::EvidencePolicy::require_evidence_review, "policy", {}};
                facts.valuation.monetary = false;
                return ci::CapturedSupport{
                    arrival(), facts, {core::PlanValuationState::not_applicable, {}, {}},
                    {},        {},    {}};
            },
            {},
            tw::validator(reg)};
        acct_004_award::AwardPorts unused;
        auto ports = unused.ports();
        ci::HandoffValidators validators{};
        ci::HistoryProfile route{*this, profile, {}};
        ci::IntakeOwner owner{
            *c.r.writer, startup,
            inputs,      [&](const auto &scope) {return scope==reg.scope?&route:nullptr; },
            {},          {},
            {},          validators,
            ports,       {ApplicationPrincipalKind::automation, "I", "A"}};
        auto out = awaitResult<ci::IntakeOutcome>([&](auto done) {
            require(run(owner, done) == StorageError::none, "intake admission");
        });
        require(out.result && out.completion &&
                    std::get<SqliteWorkResult>(*out.completion).transaction == Tx::committed,
                "intake committed");
        return *out.result;
    }
    auto receive(int id = 1, int bits = 250) {
        auto text = R"({"metadata":{"message_id":"m-)" + std::to_string(id) +
                    R"(","message_type":"notification",
"subscription_type":"channel.cheer","subscription_version":"1"},"payload":{"subscription":{"type":"channel.cheer",
"version":"1","condition":{"broadcaster_user_id":"1001"}},"event":{"broadcaster_user_id":"1001","user_id":"2001",
"user_login":"viewer","user_name":"Viewer","is_anonymous":false,"message":"test","bits":)" +
                    std::to_string(bits) + "}}}";
        auto item = tw::to_item(std::get<es::Event>(es::normalize(text, {"1001"}, arrival())));
        return submit([&](auto &owner, auto done) {
                   return rule_intake::receive(
                       owner, selected, item,
                       [&](const auto &s) {
                           auto h = SqliteApplicationBundleStore(s).read_state().value();
                           auto cut = std::get<sd::LiveCut>(c.r.program->project(h));
                           return rule_intake::Cut{cut.paused, "A"};
                       },
                       done);
               })
            .status;
    }
    void ready(int id = 1, int bits = 250, int phase = 2) {
        auto status = receive(id, bits);
        require(status == ci::IntakeStatus::committed,
                "original receipt status " + std::to_string(int(status)));
        for (int i = 0; i < 2; ++i)
            require(submit([](auto &owner, auto done) {
                        return rule_intake::advance(owner, done);
                    }).attempt.has_value(),
                    "advance custody");
        require(c.r.inspect(
                    "SELECT phase FROM subathon_rule_intake ORDER BY receipt_id DESC LIMIT 1") ==
                    SqlRows{{phase}},
                "capture phase committed");
    }
};

namespace fin = live_financial_refund_fixture;

// Provider selection is made before M1/T5 and W1. Retain the exact file
// across every restart. Only the external transports and grants are scripted.
inline QByteArray providerFile(bool twitch, bool astro, QByteArray trigger = {}) {
    auto root = QJsonDocument::fromJson(fileFor()).object();
    root["revision"] = 2;
    auto providers = root["providers"].toObject();
    if (twitch)
        providers["twitch"] = QJsonObject{{"installation_callback_url", "https://example.test/cb"}};
    if (astro) {
        auto se = providers["streamelements"].toObject();
        se["channel_id"] = "room-1";
        providers["streamelements"] = se;
    }
    root["providers"] = providers;
    if (!trigger.isEmpty()) {
        auto rules = root["rules"].toObject();
        auto def = rules["definitions"].toArray().first().toObject();
        def["triggers"] = QJsonArray{QJsonDocument::fromJson(trigger).object()};
        rules["definitions"] = QJsonArray{def};
        root["rules"] = rules;
    }
    return QJsonDocument(root).toJson();
}

struct Recovery : twitch::HttpPort {
    std::variant<twitch::HttpResponse, twitch::TransportFailure>
    exchange(const twitch::HttpRequest &) override {
        return twitch::TransportFailure::not_sent;
    }
    IntakeResult reopen(Credit &c, IntakePolicy::Enrollment enrollment) {
        c.reopen();
        require(c.r.program->providers().is_open() && c.follows(80000), "restart on saved W1");
        ProviderIO offline{[](auto) { return std::unique_ptr<websocket_client::Port>{}; }, *this,
                           [] { return twitch_eventsub_session::Now{0, 1000}; }, [](auto, auto) {}};
        IntakePolicy policy{"I", [] { return "1001"; }, nullptr, rs::ChainStoreLimits{}, {}, {}};
        policy.enrollment = std::move(enrollment);
        Intake intake(*c.r.program, offline, policy);
        intake.enroll();
        auto result = awaitResult<IntakeResult>([&](auto done) { intake.drive(done); });
        auto stopped = awaitResult<bool>([&](auto done) { intake.stop([done] { done(true); }); });
        require(stopped, "drain before releasing writer");
        return result;
    }
};

// #1466 real receive with the author absent at the original cut. Advance
// through evidence and capture only. No update of a retained row.
inline void missingAuthor(Cheer &lane, bool paused = false) {
    const auto text = R"({"metadata":{"message_id":"m","message_type":"notification",
"subscription_type":"channel.cheer","subscription_version":"1"},"payload":{"subscription":{
"type":"channel.cheer","version":"1","condition":{"broadcaster_user_id":"1001"}},"event":{
"broadcaster_user_id":"1001","user_id":"2001","user_name":"Viewer","is_anonymous":false,"bits":250}}})";
    auto item = tw::to_item(std::get<es::Event>(es::normalize(text, {"1001"}, lane.arrival())));
    auto receipt = lane.submit([&](auto &owner, auto done) {
        return rule_intake::receive(
            owner, lane.selected, item,
            [paused](const auto &) { return rule_intake::Cut{paused, {}}; }, done);
    });
    require(receipt.status == ci::IntakeStatus::committed, "receipt without author");
    for (int i = 0; i < 2; ++i)
        require(
            lane.submit([](auto &owner, auto done) { return rule_intake::advance(owner, done); })
                .attempt.has_value(),
            "committed custody before restart");
}
inline ContributionReceipt receipt(Credit &c, std::string id, std::string kind,
                                   std::optional<core::ReceiptMoney> money = {}) {
    core::ReceiptInput input{{{"example", "account"}, "delivery", id},
                             {kind, 1, {}, {}, {}, money, {}, {}},
                             {1000, "source", c.file.configuration_ref, "original-context"}};
    if (money)
        input.facts.payment_reference = core::ReceiptLinkReference{"payment", "P"};
    c.work([&](auto &s) {
        auto ctx = SqliteRetainedContextStore(s).retain(
            {{RetainedKind::arrival_context, "original-context"},
             "empty",
             ConfigurationReference{c.file.configuration_ref}});
        require(ctx == RetainDisposition::inserted || ctx == RetainDisposition::already_present,
                "context");
    });
    core::ReceiptId rid{};
    fin::normal(qt_test_support::run_work(
        *c.r.writer,
        [&](auto context) {
            SqliteReceiptRepository repo(context);
            auto out = ReceiptIntake(repo).ingest(input);
            require(out.disposition == core::ReceiptDisposition::created, "new synthetic receipt");
            rid = out.receipt_id;
            return 1;
        },
        10000));
    return {rid, input.identity, input.facts, input.arrival};
}

// An independent issued cut for fixture-only work before the program ports
// under test run (C11c, C13c and C14). No substitute clock or head edit.
inline RuleCreditCut fixtureCut(Credit &c, const ApplicationStateSnapshot &h) {
    auto live = std::get<sd::LiveCut>(c.r.program->project(h));
    auto m = sd::clock_head::decode_sas1(h.envelope.document).value();
    m.basis = h.token;
    m.clock = {live.clock_lineage, live.observation_ref, h.configuration_ref, m.policy, h.token,
               live.utc_ms,        live.segments};
    auto next = h;
    next.timer = m.timer = live.advanced;
    next.envelope.document = sd::clock_head::encode_sas1(m);
    return {next, "clock-observation-v1", live.transitions, live.paused};
}
inline void bindCut(PreparedApplicationBundle &b, const RuleCreditCut &cut) {
    b.advanced_before = cut.advanced;
    b.advanced_before.token = b.after.token + "-observed";
    b.advance_explanation = cut.advance_explanation;
    b.transitions = cut.transitions;
    auto m = sd::clock_head::decode_sas1(cut.advanced.envelope.document).value();
    m.timer = b.after.timer;
    m.balances = b.after.balances;
    m.debt = b.after.time_debt_ms;
    b.after.envelope.document = sd::clock_head::encode_sas1(m);
}

// Q7. Only C16 uses RulePorts for financial work. C11c first needs
// a reversible credit. Its separate correction goes through the bundle owner.
struct Payment final : LiveFinancialRefundInputs, FinancialRefundAuthority {
    Credit &c;
    bool debt;
    ContributionReceipt support;
    core::ContributionId cid{};
    core::ContributionState state{};
    int observations = 0;
    Payment(Credit &credit, bool deficit)
        : c(credit), debt(deficit),
          support(receipt(c, "support", "support", core::ReceiptMoney{"20.0000", "EUR"})) {
        // A Start of this version has written the complete track (#1771).
        const bool recorded = !debt && c.r.count("subathon_milestone_definition_versions");
        if (recorded) {
            Targets targets;
            for (const auto &target : c.file.milestones.targets)
                targets.push_back(target.target_micro_points);
            definition(c, targets);
            reached(c, targets, {});
        }
        c.work([&](auto &s) {
            require(SqliteRetainedContextStore(s).retain(
                        {{RetainedKind::configuration, "payment-policy"}, "confirmed", {}}) ==
                        RetainDisposition::inserted,
                    "payment policy");
            if (!debt && !recorded)
                require(initialize_milestone_track(s, {{"I", "track"},
                                                       c.file.configuration_ref,
                                                       "definition",
                                                       "prefix",
                                                       {},
                                                       std::vector<MilestoneTrackSeed::Member>{}}),
                        "known empty track");
        });
        state.payment_evidence = core::PaymentEvidence::confirmed;
        auto &conditions = state.conditions;
        conditions.valuation = {true, support.facts.money, "quote", false};
        conditions.review = core::ContributionReview::not_required;
        conditions.evidence_admission = {
            core::EvidencePolicy::accept_provider_report, "payment-policy", {}};
        conditions.settlement = core::SettlementGate::clear;
        fin::normal(qt_test_support::run_work(
            *c.r.writer,
            [&](auto ctx) {
                SqliteContributionRepository repo(ctx);
                auto linked = ContributionEvidenceService(repo).observe(
                    {support, ContributionObservationKind::support, state.payment_evidence,
                     VerifiedActivityLink{{support.identity.origin, "support", "event"}, "proof"},
                     conditions});
                require(linked.disposition == ContributionLinkDisposition::created &&
                            linked.contribution_id,
                        "confirmed contribution");
                cid = *linked.contribution_id;
                return 1;
            },
            10000));
    }
    std::optional<RuleCreditCut> cut(const SqliteWorkSession &s,
                                     const ApplicationStateSnapshot &h) {
        if (debt)
            return fixtureCut(c, h);
        auto result = c.rules->credit_cut(s, h);
        if (auto issued = std::get_if<std::optional<RuleCreditCut>>(&result))
            return *issued;
        return {};
    }
    bool original() {
        bool issued = false;
        c.work([&](auto &s) {
            SqliteApplicationBundleStore store(s);
            auto h = store.read_state().value();
            auto observation = cut(s, h);
            if (!observation)
                return;
            issued = true;
            const auto time = debt ? 5000 : 300000;
            std::vector requests{fin::request(fin::Unit::milliseconds, time, "main")};
            if (!debt)
                requests.push_back(fin::request(fin::Unit::micro_points, 40000000, "track"));
            auto plan = fin::File::valued_capture(support, cid, state, requests);
            plan.captured.valuation.historical = core::HistoricalValuation{
                "quote", *support.facts.money, "EUR", "1", {}, "same-currency", "fixture", 40, 41,
                {}};
            fin::File::retain_plan(s, fin::original_plan, plan);
            PreparedApplicationBundle b;
            b.intent = {fin::original,
                        ApplicationOperationKind::original,
                        ApplicationSubjectKind::contribution,
                        support.id,
                        cid,
                        fin::original_plan,
                        h.token,
                        state,
                        fin::document(),
                        {}};
            b.after = observation->advanced;
            b.after.token = "credited";
            b.after.timer.main_remaining_ms += time;
            b.effects = {fin::addition(time, time, 0, 0)};
            if (!debt) {
                b.after.balances.at(0).units += 40000000;
                b.effects.push_back(fin::direct(2, requests[1], fin::CK::score));
            }
            bindCut(b, *observation);
            b.result = fin::document();
            b.audit = fin::audit("original");
            require(store.stage(b).disposition == SqliteBundleStageDisposition::staged,
                    "reversible original");
        });
        return issued;
    }
    FinancialRefundCommand command() {
        auto refund = receipt(c, "reversal", "refund", core::ReceiptMoney{"5.00", "EUR"});
        FinancialRefundCommand cmd{};
        c.work([&](auto &s) {
            auto selected =
                SqliteApplicationBundleStore(s)
                    .read_inputs(fin::original_plan, ApplicationSubjectKind::contribution)
                    .inputs.value();
            cmd = {
                {"test", "reverse"},
                refund.id,
                VerifiedRefundCorrelation{{support.identity.origin, {"payment", "P"}, support.id},
                                          {"refund", "reversal"},
                                          "verified",
                                          cid,
                                          fin::original,
                                          fin::original_plan},
                {"refund-plan", 1},
                0,
                selected.current_state.token,
                selected.current_contribution.value().contribution.state,
                {ApplicationPrincipalKind::account, "I", "A"},
                {"A", "reverse", "synthetic", fin::document()}};
        });
        return cmd;
    }
    bool allows(const SqliteWorkSession &, FinancialAuthorityUse use,
                const ApplicationPrincipalBinding &who, const ApplicationOperationKey &key,
                const FinancialPaymentKey &payment) override {
        return (use == FinancialAuthorityUse::accept || use == FinancialAuthorityUse::disclose) &&
               who.kind == ApplicationPrincipalKind::account && who.installation_ref == "I" &&
               who.principal_ref == "A" && fin::same(key, {"test", "reverse"}) &&
               payment ==
                   FinancialPaymentKey{support.identity.origin, {"payment", "P"}, support.id};
    }
    std::optional<LiveFinancialRefundFacts> select(const SqliteWorkSession &s,
                                                   const ApplicationStateSnapshot &h) override {
        ++observations;
        auto observation = cut(s, h);
        if (!observation)
            return {};
        auto m = sd::clock_head::decode_sas1(observation->advanced.envelope.document).value();
        m.clock.configuration_ref = m.configuration;
        m.clock.policy_revision_ref = m.policy;
        m.clock.checked_head_token = m.basis ? *m.basis : h.token;
        return LiveFinancialRefundFacts{m.clock,
                                        c.file.timer.config,
                                        "pause",
                                        observation->paused,
                                        false,
                                        {},
                                        core::RefundDeficitPolicy::CarryTimeDebt,
                                        {"I", "track"},
                                        MilestoneRefundPolicy::review};
    }
    FinancialWorkReply refund(const FinancialRefundCommand &cmd,
                              const FinancialEntitlement &proposal) {
        auto result = qt_test_support::run_work(
            *c.r.writer,
            [&](auto ctx) {
                auto s = ctx.begin();
                auto reply = stage_live_financial_refund(s, cmd, proposal, *this, *this);
                s.commit();
                return QVariant::fromValue(std::move(reply));
            },
            10000);
        return acknowledged_financial_reply(result).value();
    }
};

// Shipped host for committed preconditions. The fixture creates no groups.
struct SetupPorts final : RuleCreditClock, rs::MilestonePort {
    Credit &c;
    explicit SetupPorts(Credit &credit) : c(credit) {}
    std::optional<RuleCreditCut> advance(const SqliteWorkSession &,
                                         const ApplicationStateSnapshot &h) override {
        return fixtureCut(c, h);
    }
    Groups stage(const SqliteWorkSession &, const rs::chain::EventBinding &) override { return {}; }
    std::optional<Groups> staged(const SqliteWorkSession &, const std::string &,
                                 const std::string &) override {
        return Groups{};
    }
    std::optional<rs::GroupState> state(const SqliteWorkSession &, const std::string &) override {
        return {};
    }
};
inline rs::chain::ChainKey precredit(Credit &c) {
    rs::RootCapture root{c.file.rules,
                         std::vector<std::string>(c.file.rules.data().rules.size(), "A")};
    rule_intake::Arrivals arrivals("I", root, 1);
    SetupPorts ports(c);
    ProgramMilestones milestones; // The shipped port, so that its history grows (#1771).
    ServerFileResolution file = c.file;
    ServerFileRuleActions actions(file, ports);
    PermissionGraphRuleAuthority authority("I", combined_permission_graph_trust());
    rs::RuleChainHost host(*c.r.writer, "I", {arrivals, actions, milestones, &authority});
    require(host.start() == rs::ChainRefusal::none, "fixture host");
    auto t = host.step();
    require(t.outcome == Outcome::committed && t.chain, "fixture credit");
    return *t.chain;
}
} // namespace api009a4
