// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_routes.hpp"

#include "public_reply.hpp"

namespace subathon::server::program::backup_routes {
namespace {
std::string in_quotes(std::string_view word) { return '"' + std::string(word) + '"'; }
// A time and the fixed word beside it.
std::string record(const QByteArray &utc, std::string_view name, std::string_view word) {
    return R"({"utc":)" + in_quotes(utc.toStdString()) + ',' + in_quotes(name) + ':' +
           in_quotes(word) + '}';
}
// In the order of BackupStatus::Failure::Reason and BackupStatus::Result.
constexpr std::string_view reasons[]{"failed", "incomplete", "pending"};
constexpr std::string_view results[]{"ok",           "incomplete", "failed",
                                     "start_failed", "crashed",    "timed_out"};
std::string_view name(BackupPublicKeyStatus key) {
    using enum BackupPublicKeyStatus;
    return key == usable       ? "present"
           : key == none       ? "missing"
           : key == unreadable ? "unreadable"
                               : "invalid";
}
} // namespace

api_negotiation::Reply project(const BackupStatus &status, BackupPublicKeyStatus key) {
    std::string observed = in_quotes("unknown"), complete = observed, failure = observed,
                due = observed;
    if (const auto &facts = status.facts) {
        observed = in_quotes(facts->observed_at.toStdString());
        complete = in_quotes(facts->last_complete.value_or("none").toStdString());
        failure = facts->last_failure ? record(facts->last_failure->utc, "reason",
                                               reasons[int(facts->last_failure->reason)])
                                      : in_quotes("none");
        due = in_quotes(facts->next_due.toStdString());
    }
    const auto check = status.last_check ? record(status.last_check->utc, "result",
                                                  results[int(status.last_check->result)])
                                         : in_quotes("unknown");
    return {200,
            {public_reply::no_store, public_reply::json, public_reply::nosniff},
            R"({"observed_at":)" + observed + R"(,"last_complete":)" + complete +
                R"(,"last_failure":)" + failure + R"(,"next_due":)" + due + R"(,"public_key":)" +
                in_quotes(name(key)) + R"(,"running":)" + (status.running ? "true" : "false") +
                R"(,"last_check":)" + check + '}'};
}
} // namespace subathon::server::program::backup_routes
