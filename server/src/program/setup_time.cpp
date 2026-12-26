// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_time.hpp"

#include "auth_json_scan.hpp"
#include "public_reply.hpp"

namespace subathon::server::program::setup_time {
namespace {
using auth_body::BodyCause;

// The scan with the reference bounds, then the closed schema of §3. Only a save uses `out`.
std::optional<BodyCause> read_body(std::span<const std::byte> bytes, TimerChange &out) noexcept {
    using namespace auth_body;
    enum Member { initial, maximum, hard_end, end_mode, duration, reuse, operation, expected, all };
    constexpr MemberRule rules[all]{
        {"initial_main_ms", 1024, 512},   {"maximum_main_ms", 1024, 512},
        {"hard_end_utc_ms", 1024, 512},   {"end_mode", 1024, 512},
        {"grace_duration_ms", 1024, 512}, {"grace_reuse", 1024, 512},
        {"operation_id", 1024, 512},      {"expected_revision", 1024, 512}};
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
        const bool none = slot.kind == ValueKind::null && (i == maximum || i == hard_end);
        if (!slot.present ||
            (!none &&
             (slot.kind != ValueKind::string ||
              !decode_string(bytes.subspan(slot.token_at, slot.token_size),
                             std::as_writable_bytes(std::span(text[i]).first(slot.decoded_size))))))
            return BodyCause::invalid_primitive;
        if (!none)
            values[i] = {text[i], slot.decoded_size};
    }
    // An empty text is no number, so only null gives an empty optional without a refusal.
    std::optional<std::int64_t> numbers[all];
    for (const auto i : {initial, maximum, hard_end, duration, expected}) {
        numbers[i] = overlay::decimal(values[i]);
        if (!numbers[i] && slots[i].kind != ValueKind::null)
            return BodyCause::invalid_primitive;
    }
    const auto id = values[operation];
    if (*numbers[initial] == 0 || (numbers[maximum] && *numbers[maximum] < *numbers[initial]) ||
        (values[end_mode] != "immediate" && values[end_mode] != "grace") ||
        (values[reuse] != "fresh" && values[reuse] != "shared") || id.empty() || id.size() % 2 ||
        id.find_first_not_of("0123456789abcdef") != std::string_view::npos)
        return BodyCause::invalid_primitive;
    out.expected_revision = *numbers[expected];
    auto &timer = out.timer;
    timer.initial_main_ms = *numbers[initial];
    timer.maximum_main_ms = numbers[maximum];
    timer.config = {.end_mode = values[end_mode] == "grace" ? core::TimerEndMode::Grace
                                                            : core::TimerEndMode::Immediate,
                    .grace_duration_ms = *numbers[duration],
                    .grace_reuse = values[reuse] == "shared" ? core::GraceReuse::Shared
                                                             : core::GraceReuse::Fresh,
                    .hard_end_utc_ms = numbers[hard_end]};
    return {};
}

std::string quoted(std::int64_t value) { return '"' + std::to_string(value) + '"'; }
std::string quoted(const std::optional<std::int64_t> &value) {
    return value ? quoted(*value) : "null";
}

// Contract §2. The strict file reader refuses `confirmation`, so grace is the only other mode.
std::string encode(const ServerFileTimer &timer, std::int64_t revision, bool editable) {
    const auto &config = timer.config;
    const bool immediate = config.end_mode == core::TimerEndMode::Immediate;
    return R"({"initial_main_ms":)" + quoted(timer.initial_main_ms) + R"(,"maximum_main_ms":)" +
           quoted(timer.maximum_main_ms) + R"(,"hard_end_utc_ms":)" +
           quoted(config.hard_end_utc_ms) + R"(,"end_mode":")" +
           (immediate ? "immediate" : "grace") + R"(","grace_duration_ms":)" +
           quoted(config.grace_duration_ms) + R"(,"grace_reuse":")" +
           (config.grace_reuse == core::GraceReuse::Shared ? "shared" : "fresh") +
           R"(","revision":)" + quoted(revision) + R"(,"editable":)" +
           (editable ? "true}" : "false}");
}
} // namespace

std::optional<BodyCause> check_body(std::span<const std::byte> body) noexcept {
    TimerChange change;
    return read_body(body, change);
}

// One command, kept until its completion ends.
struct Dispatcher::Operation {
    api_host::CommandHandle handle;
    protected_route::Command command;
    TimerChange change{};
    milestone::Access access = milestone::Access::unavailable;
    TimerSave result = TimerSave::unavailable;
    std::unique_ptr<const ServerFileConfiguration> next{};
    std::string body{};
};

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.save;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.state;
}

// Inside the unit, for the current owner only. A read stages nothing and is never `conflict`.
TimerSave Dispatcher::run(Operation &op, SqliteWorkContext &context,
                          const SqliteWorkSession &session) const {
    // One turn: no save can come between the revision and the values.
    const auto *file = ports_.configuration();
    if (!file)
        return TimerSave::unavailable;
    if (op.command.route == routes_.save) {
        op.change.utc_ms = ports_.utc(context);
        const auto result = save_timer(session, ports_.installation, *file, op.change, op.next);
        if (result == TimerSave::staged)
            op.body = R"({"revision":)" + quoted(op.change.expected_revision + 1) + '}';
        return result;
    }
    const auto revisions = revisions_in_force(session, ports_.installation, *file);
    if (!revisions)
        return TimerSave::unavailable;
    const bool started = SqliteApplicationBundleStore(session).read_state().has_value();
    op.body = encode(file->timer, revisions->timer, !started);
    return TimerSave::staged;
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::shared_ptr<Operation> op;
    if (auto input = protected_post::decode_input(view.bytes)) {
        // The transport accepted this body already. Decode it again from the owned command.
        TimerChange change;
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
            ports_.publish(work, std::move(op->next));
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
} // namespace subathon::server::program::setup_time
