// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_time.hpp"

#include "public_reply.hpp"
#include "setup_sections.hpp"

namespace subathon::server::program::setup_time {
namespace {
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

struct Operation {
    api_host::CommandHandle handle;
    protected_route::Command command;
    milestone::Access access = milestone::Access::unavailable;
    std::string body;
};
} // namespace

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == state_;
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    auto get = protected_route::decode_command(view.bytes);
    if (!get)
        return (void)handle.finish();
    auto op = std::make_shared<Operation>(Operation{std::move(handle), std::move(*get), {}, {}});
    // A refused forward ends the command; the Host then replies or closes (api_host.hpp).
    (void)op->handle.forward(
        [this, op](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            op->access = ports_.owner(context, session, op->command.lookup, [&](const auto &) {
                // One turn: no save can come between the revision and the values.
                const auto saved = read_saved_timer(session, ports_.installation);
                const auto *file = ports_.configuration();
                if (!saved || !file)
                    return milestone::Access::unavailable;
                // The newest saved timer must be the one in force. Applied again it then gives the
                // same bytes, and without a saved timer the settings themselves come back.
                const auto applied = apply_saved_timer(*file, saved->document);
                const auto *same = std::get_if<ServerFileConfiguration>(&applied);
                if (!same || same->file_document != file->file_document)
                    return milestone::Access::unavailable;
                const bool started = SqliteApplicationBundleStore(session).read_state().has_value();
                op->body = encode(file->timer, saved->revision, !started);
                return milestone::Access::permit;
            });
            session.commit();
            return 1;
        },
        [this, op](SqliteWorkResult work) {
            // Composed only together with its capability.
            const auto answer = milestone::complete(
                work, op->access, ports_.current(), [] { return true; },
                [&] {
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
