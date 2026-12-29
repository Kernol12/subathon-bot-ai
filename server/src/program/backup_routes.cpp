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
// In the order of ManualBackup, without `busy`.
constexpr std::string_view states[]{"running", "complete", "incomplete", "failed", "unknown"};
std::string_view name(BackupPublicKeyStatus key) {
    using enum BackupPublicKeyStatus;
    return key == usable       ? "present"
           : key == none       ? "missing"
           : key == unreadable ? "unreadable"
                               : "invalid";
}

// The decoded text of a string member, kept in `text`.
std::optional<std::string_view> read_text(std::span<const std::byte> bytes,
                                          const auth_body::MemberSlot &slot,
                                          std::span<char, 512> text) noexcept {
    if (!slot.present || slot.kind != auth_body::ValueKind::string ||
        !auth_body::decode_string(bytes.subspan(slot.token_at, slot.token_size),
                                  std::as_writable_bytes(text.first(slot.decoded_size))))
        return std::nullopt;
    return std::string_view(text.data(), slot.decoded_size);
}
constexpr bool is_hex(std::string_view id) {
    return id.find_first_not_of("0123456789abcdef") == std::string_view::npos;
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
        const auto value = read_text(bytes, slots[i], text[i]);
        if (!value)
            return BodyCause::invalid_primitive;
        values[i] = *value;
    }
    const auto every = overlay::decimal(values[hours]), copies = overlay::decimal(values[keep]),
               seen = overlay::decimal(values[expected]);
    const auto id = values[operation];
    // The largest numbers come first, so that the narrower type holds the others.
    if (!every || *every > 8760 || !copies || *copies > 365 || !seen || id.empty() ||
        id.size() % 2 || !is_hex(id))
        return BodyCause::invalid_primitive;
    out.settings = {int(*every), int(*copies)};
    out.expected_revision = *seen;
    return out.settings.in_range() ? std::nullopt : std::optional(BodyCause::invalid_primitive);
}

// A manual backup: its ID, and whether to start it or only to read its state.
struct Request {
    std::array<char, 32> id;
    bool start;
};
// The same for the closed schema of §5: exactly one of the two members.
std::optional<BodyCause> read_now(std::span<const std::byte> bytes, Request &out) noexcept {
    using namespace auth_body;
    constexpr MemberRule rules[]{{"operation_id", 1024, 512}, {"check_id", 1024, 512}};
    MemberSlot slots[std::size(rules)];
    RootShape root;
    if (auto cause = scan_body(bytes, rules, slots, root))
        return cause;
    char text[512];
    out.start = slots[0].present;
    const auto id = read_text(bytes, slots[out.start ? 0 : 1], text);
    if (!root.object || root.members != 1 || !id || id->size() != out.id.size() || !is_hex(*id))
        return BodyCause::invalid_primitive;
    std::ranges::copy(*id, out.id.begin());
    return std::nullopt;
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
std::optional<BodyCause> check_now(std::span<const std::byte> body) noexcept {
    Request request;
    return read_now(body, request);
}

// One command, kept until its completion ends.
struct Dispatcher::Operation {
    api_host::CommandHandle handle;
    protected_route::Command command;
    BackupsChange change{};
    Request request{};
    milestone::Access access = milestone::Access::unavailable;
    TimerSave result = TimerSave::unavailable;
    std::optional<BackupSettings> next{};
    std::string body{};
};

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.save || input->command.route == routes_.now;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.settings;
}

// Inside the unit, for the current owner only. A read stages nothing and is never `conflict`. A
// manual backup needs only the owner here.
TimerSave Dispatcher::run(Operation &op, SqliteWorkContext &context,
                          const SqliteWorkSession &session) const {
    if (op.command.route == routes_.now)
        return TimerSave::staged;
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

// After the known commit, with a current pin and access: a manual backup starts only here.
api_negotiation::Reply Dispatcher::reply(Operation &op) const {
    if (op.command.route == routes_.now) {
        const auto &ask = op.request.start ? ports_.back_up : ports_.manual_state;
        const auto state =
            ask ? ask(QByteArray(op.request.id.data(), op.request.id.size())) : std::nullopt;
        if (!state)
            return public_reply::failure(503, "unavailable");
        if (*state == ManualBackup::busy)
            return public_reply::failure(409, "conflict");
        op.body = R"({"state":)" + in_quotes(states[int(*state)]) + '}';
    }
    if (op.result == TimerSave::conflict)
        return public_reply::failure(409, "conflict");
    return {200,
            {public_reply::no_store, public_reply::json, public_reply::nosniff},
            std::move(op.body)};
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::shared_ptr<Operation> op;
    if (auto input = protected_post::decode_input(view.bytes)) {
        // The transport accepted this body already. Decode it again from the owned command.
        BackupsChange change;
        Request request{};
        if (input->command.route == routes_.now ? read_now(input->body, request)
                                                : read_body(input->body, change))
            return (void)handle.finish();
        op = std::make_shared<Operation>(std::move(handle), std::move(input->command),
                                         std::move(change), request);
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
                [&] { return reply(*op); });
            if (answer)
                (void)op->handle.finish(
                    api_host::OwnedReply{protected_route::encode_reply(*answer)});
            else
                (void)op->handle.finish();
        });
}
} // namespace subathon::server::program::backup_routes
