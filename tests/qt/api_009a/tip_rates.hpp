// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../support/sqlite_rate_override_writer_fixture.hpp"
#include "rate_sync.hpp"
#include <subathon/core/exact_valuation.hpp>
#include <subathon/server/sqlite_application_plans.hpp>

// #1577: the rates behind the tips of intake_tests.cpp, on the writer of the running program. The
// shipped rate service saves the choice, the request and the publication, and the shipped owner of
// the manual rates saves the pin. Only the reply of Frankfurter is scripted.
namespace tip_rates {
using namespace subathon::server;
namespace core = subathon::core;
namespace sync = rate_sync;
using qt_test_support::require;

constexpr std::int64_t hour = 3'600'000;
// This day of December 2026 in UTC.
constexpr std::int64_t on(int day, int hours = 0) {
    return 1'796'083'200'000 + ((day - 1) * 24 + hours) * hour;
}
constexpr const char *policy = "frankfurter-ecb-eur-v1";

// One reply, its time and the day of its rates. Each quote is for one EUR.
struct Reply {
    std::int64_t utc;
    std::string date;
    std::vector<std::pair<std::string, std::string>> quotes;
};
inline const Reply F{on(1, 8), "2026-12-01", {{"USD", "1.20"}, {"GBP", "0.80"}}};
inline const Reply G{on(2, 8), "2026-12-02", {{"USD", "1.40"}}};

struct Rates {
    SqliteWriter *const &writer; // Another one after each launch.
    int replies = 0, refs = 0;

    template <class Body> void in(bool save, Body body) {
        std::string problem;
        const auto result = writer->run_idle_owner_work([&](SqliteWorkContext context) {
            const auto session = context.begin();
            try {
                body(session);
            } catch (const std::exception &error) {
                problem = error.what();
                throw;
            }
            save ? session.commit() : session.rollback();
            return QVariant();
        });
        require(result.transaction ==
                        (save ? TransactionOutcome::committed : TransactionOutcome::rolled_back) &&
                    problem.empty(),
                "Work on the idle writer: " + problem);
    }
    RateRevisionResult read() {
        RateRevisionResult found = RateStoreRefusal::unavailable;
        in(false, [&](const auto &s) { found = SqliteRateOverrideUnit(s).head(); });
        return found;
    }
    core::EffectiveRateSnapshot head() { return std::get<core::EffectiveRateSnapshot>(read()); }

    // Asks for the newest rates and publishes this reply. The rows then belong to that request.
    void publish(const Reply &reply) {
        const auto before = head().data().snapshot_ref;
        const sync::Clock now{reply.utc, sync::Tick{"E", reply.utc - on(1)}};
        const auto ref = [this] { return "ref-" + std::to_string(++refs); };
        std::optional<sync::Dispatch> sent;
        sync::Service service(
            "I", {[this](const auto &work) { return writer->run_idle_owner_work(work); },
                  [](auto &&...) { return true; },
                  [now] { return now; },
                  ref,
                  [&sent](sync::Dispatch &&dispatch) { sent.emplace(std::move(dispatch)); },
                  {},
                  sync::make_publisher({"I", [] { return true; }, policy,
                                        [ref] {
                                            auto revision = ref();
                                            return sync::NewRefs{std::move(revision), ref()};
                                        }})});
        (void)service.restore();
        if (!replies++)
            require(service.choose({"owner", "panel", "one", 0},
                                   {"Frankfurter/ECB", "EUR", std::chrono::year{2026} / 12 / 23},
                                   sync::make_settings_log(reply.utc))
                            .outcome == sync::Outcome::accepted,
                    "The choice is saved");
        require(service.wake().outcome == sync::Outcome::accepted && sent, "The request leaves");
        std::string body;
        for (const auto &[currency, rate] : reply.quotes)
            body += (body.empty() ? "" : ",") + (R"({"date":")" + reply.date) +
                    R"(","base":"EUR","quote":")" + currency + R"(","rate":)" + rate + '}';
        body = '[' + body + ']';
        const auto size = body.size();
        require(service.settle(sent->ticket,
                               {sync::Sent::yes, now,
                                FrankfurterHttpFrame{200, {}, std::move(body), size, {}, {}}})
                        .outcome == sync::Outcome::accepted,
                "The reply is published");
        const sync::Day lists[]{std::chrono::year{2026} / 12 / 23};
        in(false, [&](const auto &s) {
            const auto state = std::get<sync::State>(sync::read_state(s, "I", lists));
            const auto &success = state.success.value();
            require(state.sent == sync::Number(replies) && success.at.utc == reply.utc &&
                        success.head != before,
                    "The head moved with this request");
            const auto bytes = [](const std::string &v) { return QByteArray::fromStdString(v); };
            require(s.execute({"SELECT revision_ref,decision_ref,observation_ref FROM "
                               "subathon_rate_sync_publication_occurrences JOIN "
                               "subathon_rate_decisions USING(decision_ref) JOIN "
                               "subathon_rate_observations USING(observation_ref) JOIN "
                               "subathon_rate_head USING(revision_ref)",
                               {}}) ==
                        SqlRows{{bytes(success.head), bytes(success.decision.value()),
                                 bytes(success.observation)}},
                    "The publication wrote the head, its decision and its observation");
        });
    }
    // P, a pin of EUR/USD at 1.50 on the present head and its sources.
    void pin() {
        const auto base = head();
        RateSourceBasis basis{policy, {}, {}};
        for (const auto &source : base.data().sources) {
            auto &kept = basis.observations.emplace_back(source.data().context,
                                                         std::vector<core::RateQuoteInput>{});
            for (const auto &q : source.data().quotes) {
                kept.quotes.push_back({q.from_currency, q.to_currency, q.rate.original()});
                basis.edges.push_back({std::uint32_t(basis.observations.size() - 1),
                                       std::uint64_t(kept.quotes.size())});
            }
        }
        auto edit =
            rate_fixture::edit("pin", base.data().snapshot_ref, "pinned", "pin-1", "decision-pin");
        edit.override_input.original_decimal = "1.50";
        in(true, [&](const auto &s) {
            rate_fixture::Authority authority;
            const auto trust = rate_fixture::literal_rate_trust();
            const SqliteRateOverrideUnit unit(s);
            const auto preview =
                std::get<RateEditPreview>(unit.preview(authority, trust, edit, basis));
            require(std::holds_alternative<RateReceiptSelection>(
                        unit.save(authority, trust, edit, preview, basis,
                                  [] { return std::optional<std::int64_t>(on(1, 12)); })),
                    "The pin is saved");
        });
        require(head().data().snapshot_ref == "pinned", "The head moved to the pin");
    }
};
} // namespace tip_rates
