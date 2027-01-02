// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-004 (#284): the public POST negotiation of http-api-v1 §3 for api.v1, i.e. the
// reference-http-v1 §2 selection and §4 phases with the §3 substitutions. Pure and stateless:
// no Qt event loop, no SQL, no network type. The host calls it on its IO owner with an
// immutable Profile captured before listen (D3). It never authenticates, resolves a session or
// reads authoritative state, and it never answers 503 (D5).

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace subathon::server::api_negotiation {

// The api.v1 capability registry (http-api-v1 §6), in registry order. #1280 (1280.7 Q6):
// api.owner-setup.v1 and api.login.v1.
inline constexpr std::array<std::string_view, 29> registry{"api.timer-editorial.v1",
                                                           "api.milestone-progress.v1",
                                                           "api.timer-lifecycle.v1",
                                                           "api.owner-setup.v1",
                                                           "api.login.v1",
                                                           "api.setup-status.v1",
                                                           "api.setup-trial.v1",
                                                           "api.provider-status.v1",
                                                           "api.overlay-links.v1",
                                                           "api.twitch-setup.v1",
                                                           "api.streamelements-setup.v1",
                                                           "api.contribution-review.v1",
                                                           "api.setup-time.v1",
                                                           "api.setup-rules.v1",
                                                           "api.milestone-details.v1",
                                                           "api.setup-milestones.v1",
                                                           "api.backup-status.v1",
                                                           "api.backup-settings.v1",
                                                           "api.backup-now.v1",
                                                           "api.restore-review.v1",
                                                           "api.timer-adjustment.v1",
                                                           "api.credited-support.v1",
                                                           "api.timer-debt.v1",
                                                           "api.support-refund.v1",
                                                           "api.rates.v1",
                                                           "api.review-previews.v1",
                                                           "api.live-rules.v1",
                                                           "api.setup-trial-kinds.v1",
                                                           "api.own-sessions.v1"};

// unregistered: a valid identifier outside `registry`; invalid_identifier: not the
// identifier grammar; invalid_origin: not an HTTPS origin of at most 1024 bytes.
enum class ProfileFailure { unregistered, duplicate, invalid_identifier, invalid_origin };

class Profile;
// Built once at composition (D4). `enabled` names the capabilities whose families are
// implemented, composed and enabled in this server; each must be in `registry`, once.
// `serving == false` gives the empty preference list (api.v1 disabled, example A06).
// `origin` is the installation's canonical HTTPS origin (reference-http-v1 §3 public POST).
std::variant<Profile, ProfileFailure>
make_profile(bool serving, std::span<const std::string_view> enabled, std::string_view origin);

// Immutable after make_profile; safe to read from any thread.
class Profile {
  public:
    bool serving() const noexcept { return serving_; }
    // The advertised capabilities, in registry order (D6).
    const std::vector<std::string> &advertised() const noexcept { return advertised_; }
    const std::string &origin() const noexcept { return origin_; }

  private:
    Profile() = default;
    bool serving_ = false;
    std::vector<std::string> advertised_;
    std::string origin_;
    friend std::variant<Profile, ProfileFailure>
    make_profile(bool, std::span<const std::string_view>, std::string_view);
};

// One request field: wire order, wire case of the name, value trimmed of outer SP/HTAB.
struct Field {
    std::string_view name, value;
};
struct Request {
    std::string_view method, target; // the host's exact route; the target has no query
    std::span<const Field> fields;
    std::span<const std::byte> body;
};
struct Header {
    std::string name, value;
    bool operator==(const Header &) const = default;
};
// The closed header set of bounded-http-foundation §5 (correction 21), in its fixed order.
struct Reply {
    std::uint16_t status = 0;
    std::vector<Header> headers;
    std::string body; // compact UTF-8 JSON without BOM (D7), or a page's bytes
};

// Exactly one Reply for every Request; never throws for any input. Status 0 only when memory
// runs out: the host then closes without output. The host routes only POST /api/v1/negotiate
// here, so method and target are not checked again.
Reply negotiate(const Profile &, const Request &);

} // namespace subathon::server::api_negotiation
