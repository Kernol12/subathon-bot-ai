// SPDX-License-Identifier: GPL-3.0-or-later
#include "restore_routes.hpp"

#include "protected_post.hpp"
#include "public_reply.hpp"
#include "timer_lifecycle_routes.hpp"

namespace subathon::server::program::restore_routes {
namespace {
using api_negotiation::Reply;
using auth_body::BodyCause;
using restore_review::Failure;

// The scan with the reference bounds, then the closed schema. The hexadecimal digits go to `out`.
std::optional<BodyCause> read_body(std::span<const std::byte> bytes,
                                   std::span<char, 64> out) noexcept {
    using namespace auth_body;
    constexpr MemberRule rules[]{{"expected_revision", 1024, 512}};
    MemberSlot slots[1];
    RootShape root;
    if (auto cause = scan_body(bytes, rules, slots, root))
        return cause;
    const auto &slot = slots[0];
    if (!root.object || root.members != 1 || !slot.present || slot.kind != ValueKind::string ||
        slot.decoded_size != out.size() ||
        !decode_string(bytes.subspan(slot.token_at, slot.token_size), std::as_writable_bytes(out)))
        return BodyCause::invalid_primitive;
    if (std::string_view(out.data(), out.size()).find_first_not_of("0123456789abcdef") !=
        std::string_view::npos)
        return BodyCause::invalid_primitive;
    return std::nullopt;
}

std::string text(std::int64_t number) { return '"' + std::to_string(number) + '"'; }
std::string flag(bool value) { return value ? "true" : "false"; }

std::string timer_json(const restore_review::Timer &timer) {
    using enum core::TimerLifecycle;
    const auto &state = timer.state;
    return R"({"lifecycle":")" + std::string(state.lifecycle == Finished ? "finished" : "active") +
           R"(","phase":")" + (state.phase == core::CountdownPhase::Grace ? "grace" : "main") +
           R"(","main_ms":)" + text(state.main_remaining_ms) + R"(,"grace_ms":)" +
           text(state.grace_remaining_ms) + R"(,"awaiting_confirmation":)" +
           flag(state.awaiting_confirmation) + R"(,"pause_reasons":)" +
           timer_lifecycle::reasons_json(timer.pauses) + R"(,"saved_utc_ms":)" +
           text(timer.saved_utc_ms) + R"(,"hard_end_utc_ms":)" +
           (timer.hard_end_utc_ms ? text(*timer.hard_end_utc_ms) : "null") +
           R"(,"hard_end_reached":)" + flag(timer.hard_end_reached) + '}';
}

std::string review_json(const restore_review::Review &review) {
    return R"({"state":")" + std::string(review.continued ? "continued" : "waiting") +
           R"(","restored_utc_ms":)" + text(review.restored_utc_ms) + R"(,"revision":")" +
           review.revision.toHex().toStdString() + R"(","timer":)" +
           (review.timer ? timer_json(*review.timer) : "null") + '}';
}

Reply ok(std::string body) {
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}

Reply refusal(Failure why) {
    if (why == Failure::unauthorized) {
        auto reply = public_reply::failure(401, "not_authorized");
        reply.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
        return reply;
    }
    return why == Failure::denied     ? public_reply::failure(403, "not_authorized")
           : why == Failure::conflict ? public_reply::failure(409, "conflict")
                                      : public_reply::failure(503, "unavailable");
}
} // namespace

std::optional<BodyCause> check_body(std::span<const std::byte> body) noexcept {
    char revision[64];
    return read_body(body, revision);
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    const auto finish = [&handle](const Reply &reply) {
        (void)handle.finish(api_host::OwnedReply{protected_route::encode_reply(reply)});
    };
    // The transport accepted this body already. Decode it again from the owned command.
    const auto input = protected_post::decode_input(view.bytes);
    const auto get = input ? std::nullopt : protected_route::decode_command(view.bytes);
    char seen[64];
    const bool proceeds =
        input && input->command.route == continue_index && !read_body(input->body, seen);
    if (lost_ || !(proceeds || (get && get->route == review_index)))
        return finish(refusal(Failure::unavailable));
    std::optional<Failure> failed;
    std::string body = R"({"state":"continued"})";
    if (proceeds) {
        failed = restore_review::proceed(ports_, input->command.lookup,
                                         QByteArray::fromHex(QByteArray(seen, sizeof seen)));
        lost_ = failed == Failure::unknown;
        if (!failed || lost_) {
            ended_ = true;
            restart_();
        }
        if (lost_)
            return (void)handle.finish(); // No reply: the Host closes the connection.
    } else {
        const auto found = restore_review::read(ports_, get->lookup);
        if (const auto *why = std::get_if<Failure>(&found))
            failed = *why;
        else
            body = review_json(std::get<restore_review::Review>(found));
    }
    // The pin once more, because the answer discloses the copy.
    if (!ports_.current())
        failed = Failure::unavailable;
    finish(failed ? refusal(*failed) : ok(std::move(body)));
}
} // namespace subathon::server::program::restore_routes
