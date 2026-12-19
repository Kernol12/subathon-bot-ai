// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-010 (#560): the reference HTTP profile of docs/contracts/reference-http-v1.md (RH). The
// public POST negotiate processor, the TimerSnapshot projection and the reply rule of the
// protected GET (api-host-lifecycle-boundary-v1 l.110-126). Pure: no Host, transport, event loop
// or SQL. The Host-bound parts are in reference_http_host.hpp.
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/reference_intake.hpp>

namespace subathon::server::reference_http {

inline constexpr std::string_view version = "reference.v1";
inline constexpr std::string_view timer_capability = "reference.timer-snapshot.v1";
inline constexpr std::string_view negotiate_target = "/api/reference/v1/negotiate";
inline constexpr std::string_view timer_target = "/api/reference/v1/timer";

// The trusted reference profile, fixed at composition (RH §2). `serving == false` is the empty
// preference list; `timer_enabled` advertises the timer capability and lets the GET disclose;
// `origin` is the installation's configured HTTPS origin (RH §3 public POST).
struct Profile {
    bool serving = true;
    bool timer_enabled = false;
    std::string origin;
};

// POST /api/reference/v1/negotiate: RH §1-§4 phases 3-4. Exactly one Reply for every request;
// never throws; status 0 only when memory runs out (the host then closes without output). The
// host routes only this method and target here.
api_negotiation::Reply negotiate(const Profile &, const api_negotiation::Request &);

// The TimerSnapshot reply of one committed observation (RH §2, §4 "Snapshot producer/result"):
// 200 with the closed JSON body and the RH §1 headers, or the 503 `unavailable` CommonFailure
// when a fact cannot be represented (never a 200 with substituted values).
api_negotiation::Reply encode_snapshot(const ReferenceSnapshot &);

// The typed refusal of the snapshot read (advisor 560.2 Q2 C): unauthenticated → 401 with the
// challenge, forbidden → 403, unavailable → 503 (RH §4 phase 6).
enum class SnapshotRefusal { unauthenticated, forbidden, unavailable };
struct SnapshotReadCompletion {
    SqliteWorkResult work;
    std::optional<ReferenceSnapshot> snapshot;
    std::optional<SnapshotRefusal> refusal;
};

// The reply rule of the one-unit GET command: the reply to finish with, or nullopt for no reply
// (outcome unknown, or a commit without a normal value). A 200 only for a committed normal
// completion with a snapshot the projection accepts.
std::optional<api_negotiation::Reply> snapshot_reply(const SnapshotReadCompletion &);

// The typed snapshot read unit behind SnapshotRead (reference_http_host.hpp), defined in
// reference_intake.cpp next to the intake helpers it reuses (advisor 560.7 O6). `timer_ref` is
// the trusted timer binding the permission check uses before any head lookup (advisor 560.19);
// `clock` binds the session clock to the context of the unit that enters; `pending` counts this
// reader's prepared units against `limits.pending_reservations`. Qt owner only.
using UnitClock = std::function<std::shared_ptr<CurrentSessionClock>(const SqliteWorkContext &)>;
[[nodiscard]] ReferencePreparedWork
make_snapshot_read(ReferenceConfigurationSource &, std::string timer_ref, UnitClock,
                   const ReferenceRuntimeLimits &,
                   std::shared_ptr<std::atomic<std::uint64_t>> pending,
                   const SessionLookupRequest &, std::function<void(SnapshotReadCompletion)>);

} // namespace subathon::server::reference_http
