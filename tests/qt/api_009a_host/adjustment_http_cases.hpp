// SPDX-License-Identifier: GPL-3.0-or-later
// #1588 part D: what rows D01 to D09 of http-api-timer-commands-v1 share. setup_time_tests.cpp runs
// them on the real Program and Serving. Bodies, revisions and records are laid out here from that
// contract and sqlite-timer-adjustments-v1, never from a product result.
#pragma once
#include "assembly_fixture.hpp"

#include <QCryptographicHash>

namespace assembly::correction {
constexpr auto state_path = "/api/v1/timer/adjustment"sv,
               command_path = "/api/v1/timer/editorial-commands"sv;
const std::string outcome_unknown = failure("HTTP/1.1 503 Service Unavailable", "outcome_unknown");

// Requested, Main, repaid, added, capped and unapplied.
using Six = std::array<const char *, 6>;
inline std::string result(const std::string &disposition, const Six &six,
                          const std::string &prerequisite = "none",
                          std::string_view correlation = {}) {
    auto body = R"({"disposition":")" + disposition + R"(","prerequisite":")" + prerequisite +
                R"(","adjustment":{)";
    const char *const names[]{"requested_ms",  "main_adjustment_ms", "debt_repaid_ms",
                              "debt_added_ms", "cap_limited_ms",     "unapplied_ms"};
    for (std::size_t i = 0; i < six.size(); ++i)
        body += (i ? ",\"" : "\"") + std::string(names[i]) + "\":\"" + six[i] + '"';
    return ok_reply(body + R"(},"warning":null})", correlation);
}
// TimerLifecycleState of an active timer that waits for no confirmation.
inline std::string timer(const std::string &main, const std::string &utc,
                         const std::string &grace = "120000", const std::string &phase = "main") {
    return R"({"lifecycle":"active","phase":")" + phase + R"(","main_ms":")" + main +
           R"(","grace_ms":")" + grace +
           R"(","awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":")" + utc +
           "\"}";
}
// The facts of a revision beside its installation, timer and configuration. The wait for a
// confirmation is never set in these rows. `root` is that of the latest correction.
struct Facts {
    int lifecycle = 1, phase = 0, mask = 0; // Active and Main
    qint64 root = 0;
};
struct Ask {
    std::string ms, revision, operation = "0a01", policy = {};
    std::optional<std::string> reason = {}; // in hex
    std::string body() const {
        return R"({"operation_id":")" + operation + R"(","expected_revision":")" + revision + '"' +
               (reason ? R"(,"reason":")" + *reason + '"' : "") +
               R"(,"payload":{"kind":"signed_delta","requested_ms":")" + ms + '"' +
               (policy.empty() ? "" : R"(,"negative_policy":")" + policy + '"') + "}}";
    }
};
// The body of +1 with one wrong place each.
inline std::vector<std::string> wrong_shapes(const Ask &ask) {
    const std::string operation = R"("operation_id":"0a01")", amount = R"("requested_ms":"1")",
                      payload = R"({"kind":"signed_delta","requested_ms":"1"})",
                      revision = R"("expected_revision":")" + ask.revision + '"';
    std::vector<std::string> all;
    for (const auto &[from, to] : std::initializer_list<std::pair<std::string, std::string>>{
             {operation, operation + R"(,"actor":"61")"},
             {amount, amount + R"(,"note":"x")"},
             {payload, R"({"kind":"cap_replacement","maximum_remaining_ms":"60"})"},
             {payload, R"({"kind":"deadline_replacement","hard_end_utc_ms":null})"},
             {payload, R"({"kind":"first_start_deadline_check"})"},
             {operation, R"("operation_id":"0a0")"},
             {operation, R"("operation_id":"0A01")"},
             {revision, R"("expected_revision":"0a0")"},
             {revision, R"("expected_revision":"0A01")"},
             {operation, operation + R"(,"reason":"0")"},
             {operation, operation + R"(,"reason":"0A")"},
             {amount, R"("requested_ms":1)"},
             {amount, R"("requested_ms":"+1")"},
             {amount, R"("requested_ms":"01")"},
             {amount, R"("requested_ms":"-0")"},
             {amount, R"("requested_ms":"9223372036854775808")"},
             {amount, R"("requested_ms":"-9223372036854775809")"},
             {amount, amount + R"(,"negative_policy":"stop_at_zero")"}}) {
        auto body = ask.body();
        const auto at = body.find(from);
        require(at != std::string::npos, "one place to change");
        all.push_back(body.replace(at, from.size(), to));
    }
    return all;
}

struct Client {
    AssemblyRig &r;

    // The settings in force. The shipped server, a process of its own, has those of its file.
    std::string configuration() const {
        if (r.program)
            return r.program->configuration()->configuration_ref;
        return std::get<ServerFileConfiguration>(decode_server_file(r.config)).configuration_ref;
    }
    std::string revision(const Facts &facts) const {
        const auto framed = [](const QByteArray &bytes) {
            return be(bytes.size()).last(4) + bytes;
        };
        auto text = "timer.adjust.rev.v1" + framed("I") + framed("main") +
                    framed(bytes_of(configuration()));
        for (const auto fact : {facts.lifecycle, facts.phase, 0, facts.mask})
            text.append(char(fact));
        text += be(std::uint64_t(facts.root));
        return (QByteArray(1, char(facts.mask)) +
                QCryptographicHash::hash(text, QCryptographicHash::Sha256))
            .toHex()
            .toStdString();
    }
    std::string shown(std::string_view state, const Facts &facts) const {
        return ok_reply(R"({"timer":)" + std::string(state) + R"(,"revision":")" + revision(facts) +
                        "\"}");
    }
    std::string ordinary() { return payload(r.wire(AssemblyRig::get(r.auth()))); }

    static std::string asking(std::string_view lines) { return request("GET", state_path, lines); }
    static std::string sending(const std::string &body, std::string_view lines) {
        return AssemblyRig::post_json(command_path, body, lines);
    }
    // The clock, its roots and the records.
    QList<QList<QVariantList>> tables() {
        return {r.image("subathon_clock_checkpoint"), r.image("subathon_clock_evidence"),
                r.image("subathon_timer_adjustments")};
    }
    // The reply of a request that may change nothing: a read, a refusal or a repeat.
    std::string quiet(const std::string &text) {
        const auto before = tables();
        const auto timer = ordinary();
        const auto reply = r.wire(text).bytes;
        return tables() == before && ordinary() == timer ? reply : "It changed the timer: " + reply;
    }
    // The owner's read, whose timer is always that of the ordinary read.
    std::string read() {
        const auto reply = quiet(asking(r.auth()));
        const auto same = reply.find(R"({"timer":)" + ordinary() + ',') != std::string::npos;
        return same ? reply : "Not the ordinary timer: " + reply;
    }
    std::string repeat(const Ask &ask) { return quiet(sending(ask.body(), r.auth())); }

    // A new correction. It has the next clock root and another revision, and its one new record
    // names the owner, the operation, the amount and the reason. `phase` is that of the timer after
    // it.
    std::string accept(const Ask &ask, Facts &facts, std::string_view extra = {}, int phase = 0) {
        const auto old = tables();
        const auto root = [&] {
            return r.value("SELECT revision FROM subathon_clock_checkpoint").toLongLong();
        };
        const auto next = root() + 1;
        const auto reply = r.wire(sending(ask.body(), r.auth() + std::string(extra))).bytes;
        const auto before = revision(facts);
        facts.root = next;
        facts.phase = phase;
        const auto hex = [](const std::string &text) {
            return QByteArray::fromHex(QByteArray::fromStdString(text));
        };
        auto rows = r.image("(SELECT root_revision,actor_ref,operation_ref,revision_before,"
                            "revision_after,requested_ms,ifnull(reason,'absent') "
                            "FROM subathon_timer_adjustments ORDER BY root_revision)");
        const QVariantList record{next,
                                  r.value("SELECT account_ref FROM subathon_accounts "
                                          "WHERE account_ref<>X'42'"),
                                  hex(ask.operation),
                                  hex(before),
                                  hex(revision(facts)),
                                  QString::fromStdString(ask.ms).toLongLong(),
                                  ask.reason ? QVariant(hex(*ask.reason)) : QVariant("absent")};
        const bool one =
            root() == next && rows.size() == old[2].size() + 1 && rows.back() == record &&
            revision(facts) != before &&
            r.image("subathon_timer_adjustments ORDER BY root_revision").first(old[2].size()) ==
                old[2];
        return one ? reply : "Not one more record: " + reply;
    }

    // The owner's use of timer.adjust becomes one grant for each closed interval of ms. An empty
    // one has no limits. Every other right stays.
    void grant(const std::vector<std::optional<std::pair<int, int>>> &intervals) {
        auto done = std::make_shared<std::optional<bool>>();
        const auto work = [intervals](SqliteWorkContext context) -> QVariant {
            using namespace subathon::core;
            auto s = context.begin();
            const auto trust = combined_permission_graph_trust();
            SqlitePermissionGraphUnit graph(s, "I", trust);
            const auto read = graph.load();
            const auto &now = std::get<StoredPermissionGraph>(read);
            auto use = now.use;
            auto &entries = std::ranges::find_if(use.accounts, [](const auto &one) {
                                return !one.individual_entries.empty();
                            })->individual_entries;
            std::erase_if(entries, [](const auto &e) { return e.operation == "timer.adjust"; });
            for (const auto &one : intervals) {
                PermissionQuantityConstraint amount{
                    "adjustment", "ms", PermissionQuantityMode::any, {}, {}};
                if (one)
                    amount = {"adjustment", "ms", PermissionQuantityMode::closed_interval,
                              PermissionRational{std::to_string(one->first), "1"},
                              PermissionRational{std::to_string(one->second), "1"}};
                entries.push_back({PermissionOrigin::individual,
                                   "from-" + (one ? std::to_string(one->first) : "all"),
                                   {},
                                   "timer.adjust",
                                   PermissionEffect::allow,
                                   "1",
                                   {{"timer", PermissionResourceMode::allowed_set, {"main"}}},
                                   {amount}});
            }
            if (graph.replace_use(now.revision, use) != PermissionGraphWrite::staged)
                return {};
            s.commit();
            return 1;
        };
        const auto end = [done](SqliteWorkResult w) {
            *done = w.transaction == TransactionOutcome::committed && w.value;
        };
        require(r.program->enqueue(work, end) == StorageError::none &&
                    QTest::qWaitFor([done] { return done->has_value(); }, 10000) && **done,
                "FIXTURE: the rights are replaced");
    }
};
} // namespace assembly::correction
