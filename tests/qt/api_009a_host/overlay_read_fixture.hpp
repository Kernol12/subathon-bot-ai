// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "milestone_fixture.hpp"
#include "program/overlay_read.hpp"

#include <QLocalSocket>
#include <QTimer>
#include <array>
#include <utility>

namespace overlay_tests {
using namespace progress_test;
namespace ov = subathon::server::overlay;
using pg::testing::overlay_probe;

constexpr auto timer = "/api/v1/overlay/timer"sv;
constexpr auto progress = "/api/v1/overlay/progress"sv;
constexpr std::array paths{timer, progress};
constexpr auto label = "/api/v1/overlay/progress-label"sv; // #1793
constexpr auto l03 = R"({"lifecycle":"active","phase":"main","main_ms":"3595000",)"
                     R"("grace_ms":"120000","awaiting_confirmation":false,"pause_reasons":[],)"
                     R"("observed_utc_ms":"6000"})"sv;

inline std::string pollRequest(std::string_view path, std::string_view fields = {}) {
    return request("GET", path, fields);
}

// One console issuance on the running host. Only the test client holds the returned token.
struct Reads : AssemblyRig {
    std::string a, b, replacement;
    std::unique_ptr<ov::Grants> issuer;

    std::string issueLink(std::string_view path) {
        const auto name = path == timer ? "timer" : "progress";
        QLocalSocket socket;
        socket.connectToServer(QDir(run).filePath("overlay.sock"));
        const auto line = QByteArray("issue-overlay-link ") + name + "\n";
        require(socket.waitForConnected(5000) && socket.write(line) == line.size(),
                "console request");
        socket.flush();
        require(QTest::qWaitFor([&] { return socket.state() == QLocalSocket::UnconnectedState; },
                                10000),
                "console completion");
        auto result = socket.readAll().toStdString();
        const auto prefix = std::string(origin) + "/overlay/" + name + "#credential=";
        require(result.starts_with(prefix + "ov1.") && result.ends_with('\n') &&
                    result.size() == prefix.size() + 69,
                "issued link");
        return result.substr(prefix.size(), 68);
    }

    void links() {
        a = issueLink(timer);
        b = issueLink(progress);
        require(a != b, "separate grants");
    }
    const std::string &grant(std::string_view path) const { return path == timer ? a : b; }
    void open(bool started = false) {
        launch_scripted(deployment(true));
        require(ready(), "ready host");
        links();
        if (started)
            require(owner() && startTimer(), "authenticated first Start");
    }

    // M02 and M13 use the package example's track. Keep the production Start
    // and change only the score fixture after its acknowledged commit.
    void exampleTrack(const QByteArray &bytes = configuration()) {
        config = bytes;
        writeOnce(file, config);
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
                    owner() && startTimer(),
                "started example track");
        b = issueLink(progress);
        require(count("subathon_app_balances WHERE target_ref=X'74' AND units=0") == 1,
                "one seeded balance");
    }

    // Queue the real #484 replacement without pumping events. In E06 this places
    // it just ahead of the check. In E07 it follows the read and precedes recheck.
    void replaceTimer() { replace(ov::Projection::timer); }
    void replace(ov::Projection projection) {
        issuer = std::make_unique<ov::Grants>(
            "I",
            [this](auto work, auto done) {
                return program->enqueue(std::move(work), std::move(done));
            },
            ov::Sources{[](SqliteWorkContext &) { return std::optional<std::int64_t>{1000}; }});
        issuer->issue(projection, [this](std::string_view value) { replacement = value; });
    }

    // The example event as an older version left it: this score and no milestone history.
    void older(qint64 score) {
        exec("UPDATE subathon_app_balances SET units=" + QString::number(score) +
             " WHERE target_ref=X'74'");
        for (const auto *table : {"prefix_heads", "prefix_revisions", "definition_heads",
                                  "definition_targets", "definition_versions"})
            exec(QString("DELETE FROM subathon_milestone_") + table);
    }
    QByteArray details() {
        return bytes_of(exchange(request("GET", "/api/v1/milestones/details", auth())));
    }

    std::string read(std::string_view path, std::string_view extra = {}) {
        return exchange(pollRequest(path, bearer(grant(path)) + std::string(extra)));
    }
    bool denied(std::string_view path, std::string_view fields) {
        const auto before = overlay_probe.observations;
        return exchange(pollRequest(path, fields)) == forbidden &&
               overlay_probe.observations == before;
    }
    bool unchangedPoll(std::string_view expected) {
        const auto cut = image("subathon_clock_checkpoint");
        const auto head = image("subathon_app_head");
        const auto state = image("subathon_app_states");
        return read(timer) == ok_reply(expected) && image("subathon_clock_checkpoint") == cut &&
               image("subathon_app_head") == head && image("subathon_app_states") == state;
    }
};

inline bool admitted(std::string method, AccountTransportPurpose purpose) {
    PolicyOwner owner;
    auto facts = reference_facts();
    facts.routes = {{std::string(timer), std::move(method), purpose}};
    auto attempt = owner.policy->suspend();
    require(attempt.has_value(), "policy owner");
    return owner.policy->validate(*attempt, facts).has_value();
}

struct Ingress final : AccountIngressSource {
    std::string_view method = "GET";
    std::string field;
    std::array<AccountHeaderView, 1> fields;
    explicit Ingress(const std::string &token)
        : field("Bearer " + token), fields{{{"Authorization", field}}} {}
    AccountIngressRead read_current(const AccountTransportLimits &) override {
        return AccountIngressView{method, origin, "policy-982", fields};
    }
};
} // namespace overlay_tests
