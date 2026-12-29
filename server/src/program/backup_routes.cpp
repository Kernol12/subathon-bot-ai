// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_routes.hpp"

#include "auth_json_scan.hpp"
#include "public_reply.hpp"

namespace subathon::server::program::backup_routes {
namespace {
using auth_body::BodyCause;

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

// The scan with the reference bounds, then the closed schema of §4. Only a save uses `out`.
std::optional<BodyCause> read_body(std::span<const std::byte> bytes, BackupsChange &out) noexcept {
    using namespace auth_body;
    enum Member { hours, keep, operation, expected, all };
    constexpr MemberRule rules[all]{{"interval_hours", 1024, 512},
                                    {"keep", 1024, 512},
                                    {"operation_id", 1024, 512},
                                    {"expected_revision", 1024, 512}};
    MemberSlot slots[all];
    RootShape root;
    if (auto cause = scan_body(bytes, rules, slots, root))
        return cause;
    if (!root.object || root.members != all)
        return BodyCause::invalid_primitive;
    char text[all][512];
    std::string_view values[all];
    for (std::size_t i = 0; i < all; ++i) {
        const auto &slot = slots[i];
        if (!slot.present || slot.kind != ValueKind::string ||
            !decode_string(bytes.subspan(slot.token_at, slot.token_size),
                           std::as_writable_bytes(std::span(text[i]).first(slot.decoded_size))))
            return BodyCause::invalid_primitive;
        values[i] = {text[i], slot.decoded_size};
    }
    const auto every = overlay::decimal(values[hours]), copies = overlay::decimal(values[keep]),
               seen = overlay::decimal(values[expected]);
    const auto id = values[operation];
    // The largest numbers come first, so that the narrower type holds the others.
    if (!every || *every > 8760 || !copies || *copies > 365 || !seen || id.empty() ||
        id.size() % 2 || id.find_first_not_of("0123456789abcdef") != std::string_view::npos)
        return BodyCause::invalid_primitive;
    out.settings = {int(*every), int(*copies)};
    out.expected_revision = *seen;
    return out.settings.in_range() ? std::nullopt : std::optional(BodyCause::invalid_primitive);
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

std::optional<BodyCause> check_body(std::span<const std::byte> body) noexcept {
    BackupsChange change;
    return read_body(body, change);
}

// One command, kept until its completion ends.
struct Dispatcher::Operation {
    api_host::CommandHandle handle;
    protected_route::Command command;
    BackupsChange change{};
    milestone::Access access = milestone::Access::unavailable;
    TimerSave result = TimerSave::unavailable;
    std::optional<BackupSettings> next{};
    std::string body{};
};

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.save;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.settings;
}

// Inside the unit, for the current owner only. A read stages nothing and is never `conflict`.
TimerSave Dispatcher::run(Operation &op, SqliteWorkContext &context,
                          const SqliteWorkSession &session) const {
    const auto *file = ports_.configuration();
    if (!file)
        return TimerSave::unavailable;
    const auto settings = ports_.settings();
    if (op.command.route == routes_.save) {
        op.change.utc_ms = ports_.utc(context);
        // Built before the row. Unsigned, because the largest revision has no next one.
        op.body = R"({"revision":")" +
                  std::to_string(std::uint64_t(op.change.expected_revision) + 1) + "\"}";
        return save_backups(session, ports_.installation, *file, settings, op.change, op.next);
    }
    const auto saved = read_saved_backups(session, ports_.installation, *file);
    if (!saved || *saved != settings)
        return TimerSave::unavailable;
    op.body = R"({"interval_hours":")" + std::to_string(settings.interval_hours) + R"(","keep":")" +
              std::to_string(settings.keep) + R"(","revision":")" +
              std::to_string(settings.revision) + "\"}";
    return TimerSave::staged;
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::shared_ptr<Operation> op;
    if (auto input = protected_post::decode_input(view.bytes)) {
        // The transport accepted this body already. Decode it again from the owned command.
        BackupsChange change;
        if (read_body(input->body, change))
            return (void)handle.finish();
        op = std::make_shared<Operation>(std::move(handle), std::move(input->command),
                                         std::move(change));
    } else if (auto get = protected_route::decode_command(view.bytes)) {
        op = std::make_shared<Operation>(std::move(handle), std::move(*get));
    } else {
        return (void)handle.finish();
    }
    // A refused forward ends the command; the Host then replies or closes (api_host.hpp).
    (void)op->handle.forward(
        [this, op](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            op->access = ports_.owner(context, session, op->command.lookup, [&](const auto &actor) {
                op->change.account_ref = actor.account_ref;
                op->result = run(*op, context, session);
                return op->result == TimerSave::unavailable ? milestone::Access::unavailable
                                                            : milestone::Access::permit;
            });
            session.commit();
            return 1;
        },
        [this, op](SqliteWorkResult work) {
            // First of all, also when the pin has changed: a committed save is in force.
            ports_.publish(work, op->next);
            // Composed only together with its capability.
            const auto answer = milestone::complete(
                work, op->access, ports_.current(), [] { return true; },
                [&] {
                    if (op->result == TimerSave::conflict)
                        return public_reply::failure(409, "conflict");
                    return api_negotiation::Reply{
                        200,
                        {public_reply::no_store, public_reply::json, public_reply::nosniff},
                        std::move(op->body)};
                });
            if (answer)
                (void)op->handle.finish(
                    api_host::OwnedReply{protected_route::encode_reply(*answer)});
            else
                (void)op->handle.finish();
        });
}
} // namespace subathon::server::program::backup_routes
