// SPDX-License-Identifier: GPL-3.0-or-later
// #1467 (API-009a-2; EO A 1306.4; rulings 1467.3): the stock composition of the server program
// around its one writer. Contract: this header with the PR case table. Server-private.
// - Host in production mode (api_host::ProductionStore) on Program::Bound's writer, started
//   from Program::start's activation, so the Host verifies the head and reads the installation
//   before clock entry (Q4 = B). Its writer barrier is the program's drain (Program::stop).
// - Public routes: compose_public_routes with overlay_assets::built(); reference.v1 is not
//   composed. Only with `edge` does the profile advertise api.milestone-progress.v1,
//   api.timer-lifecycle.v1, api.owner-setup.v1, api.login.v1, api.setup-status.v1,
//   api.setup-trial.v1, api.provider-status.v1, api.overlay-links.v1, api.twitch-setup.v1,
//   api.streamelements-setup.v1, api.contribution-review.v1, api.setup-time.v1,
//   api.setup-rules.v1, api.milestone-details.v1, api.setup-milestones.v1, api.backup-status.v1,
//   api.backup-settings.v1, api.backup-now.v1, api.timer-adjustment.v1,
//   api.credited-support.v1, api.timer-debt.v1, api.support-refund.v1 and api.own-sessions.v1.
//   Own sign-ins need no enrolled owner, only the sign-in itself. Credited support and its
//   refunds also check the enrolled owner. Setup status, provider status, setup trials,
//   overlay links, the Twitch and StreamElements setup, the contribution review, the time settings,
//   the rules and the milestones of the setup and the backup families check the enrolled owner on
//   every request.
//   api.rates.v1 uses the enrolled owner and the running rate service in ordinary service only.
// - AUTH (#1280): with `edge`, auth_routes' transport, an AuthHost with SetupIssuer,
//   InitialOwner, SqlIdentityProducers, random_candidate_keys() and LoginIssue, the budget of
//   `edge.edge`, one elapsed source (the Host's). Without `edge` the network AUTH routes are not
//   installed (Q2 = A, loopback only) and done reports serving with reason "auth.unavailable".
// - M4 console (ConsoleAdapter) on `<runtime directory>/identity-console.sock`, owner-only.
// - Owner-only overlay.sock and the overlay link routes (#1649) issue grants on the program
//   writer with a verified edge origin. The installation-bound verifier lives through writer
//   drain and serves the overlay reads (#982).
// - One-time owner grant (ES A, Q3 = A): a committed owner login while no T5 provisioning record
//   exists enqueues one provision_owner_permissions work on the same writer before the login
//   reply is handed on; the token is borrowed only for its digest and never kept or logged.
//   already_provisioned is silent; any other refusal logs "permissions.provision_refused" and
//   the next owner login tries again. No retry loop, no restore after T5.
// - Restricted profile (#1877, http-api-restore-v1): a restored copy that waits serves negotiate,
//   login, logout, the review and Continue, and nothing else. It needs `edge` and starts no
//   checker, console, grant or overlay part. After a decision, or an unknown commit of one, the
//   Host stops by itself and `replaces` answers.
// - Timer family (#1468, TL): with `edge`, GET /api/v1/timer and the two POST routes as
//   protected command routes. The access step resolves the session over a read-only reader of
//   the store (1468.2 Q2); each command checks the route's permission in its own forwarded unit,
//   then the program's TimerPorts answer through timer_lifecycle::Dispatcher.
// - Internal POST paths and /api-host/ws stay on the loopback listener; the production
//   dispatcher gives them no state effect and no reply payload (Q5 = A).
#pragma once
#include "auth_budget.hpp"
#include "backup_routes.hpp"
#include "program.hpp"
#include "provider_status.hpp"
#include "review_routes.hpp"
#include "session_policy.hpp"
#include "streamelements_check.hpp"
#include "streamelements_setup.hpp"
#include "twitch_setup.hpp"

#include <QString>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <subathon/server/api_host_drogon.hpp>
#include <vector>

namespace subathon::server::program {

class RateRunner;
inline constexpr auto console_socket_name = "identity-console.sock";

// The bundled-edge facts (#889, #509, #511); trusted data, never client input.
struct EdgeDeployment {
    session_policy::Facts facts;
    session_ingress::AdmittedRegistry registry;
    api_host::auth::EdgeIdentity edge;
};
// Trusted operational data. Both listeners use loopback and ephemeral ports by default.
// A --deployment record fixes the HTTP port.
struct Deployment {
    api_host::Options host;            // store_path stays empty; installation is the bound one
    api_host::DrogonOptions listeners; // loopback only
    std::string origin;                // canonical HTTPS origin for api.v1 negotiate
    std::optional<EdgeDeployment> edge;
    bool network_auth = false;   // network AUTH requested: without `edge` it refuses (A10)
    bool stop_on_signal = false; // the process entry: StopSignalBridge before Host::start
    // Qt only, bound before consoles start.
    provider::Reader providers{};
    twitch_setup::Ports twitch{};
    streamelements_setup::Ports streamelements{};
    streamelements_check::IO check_io{};
    review::Port review{};
    // The Twitch callback address in use, bound with the deployment (#1844).
    std::optional<std::string> twitch_callback{};
    backup_routes::Ports backups{};
    std::function<RateRunner *()> rates{}; // Null until the runner exists (#1927).
};
// Named reasons (no secret): "" (serving with edge), "auth.unavailable" (no edge),
// "auth.budget_unavailable" (budget registration refused), "host.invalid_options",
// "host.refused" (Host start or activation refused), "console.unavailable".
enum class Serve { serving, invalid_options, refused, console_unavailable };

class Serving final {
  public:
    explicit Serving(Deployment);
    ~Serving();
    Serving(const Serving &) = delete;
    Serving &operator=(const Serving &) = delete;
    // Owner thread, once, inside Program::start's activation: builds and starts the composition
    // on `bound` and reports once, after storage activation or a refusal. A refusal leaves no
    // listener and no console.
    void start(const Program::Bound &bound, std::function<void(Serve, std::string reason)> done);
    // #1877: the same inside the restricted activation of `program`, with the restricted profile.
    void start(const Program::Waiting &copy, Program &program,
               std::function<void(Serve, std::string reason)> done);
    // From `drained` of stop() on: whether the process starts its server once more, because the
    // owner's Continue ended this one. A stop signal wins, whenever it arrived.
    bool replaces() const;
    // Host stop, its network barrier, then the program's drain; `drained` runs once after the
    // writer barrier. The Qt loop may exit from `drained`.
    void stop(std::function<void()> drained);
    // Inspection only (rows A08, D04); null before start or after a refusal.
    const api_host::Host *host() const;
    // The actually listening pair, once observed.
    std::optional<api_host::ListenerEndpoints> endpoints() const;
    // The negotiate profile's advertised capabilities, in registry order.
    std::vector<std::string> advertised() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace subathon::server::program
