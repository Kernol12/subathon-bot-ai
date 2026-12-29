// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B: the AUTH bridge (auth_routes.hpp) as the transport's extension
// (auth_transport.hpp). The transport answers on the peer's IO owner; the bridge admits on the
// Qt owner through the AuthHost. A sign_in original's reply target is known only while its
// starter call runs (the emitter claimed there delivers to it); the secret output delivers to
// the initial_owner original admitted last.
#include "auth_routes.hpp"

#include "auth_route_decoders.hpp"
#include "auth_transport.hpp"

#include <QMetaObject>
#include <QObject>

namespace subathon::server::auth_routes {
namespace {
namespace auth = api_host::auth;
namespace at = auth_transport;

// The reply target of one admitted original: its transport's answers and its ticket.
struct Target {
    std::shared_ptr<at::Replies> replies;
    std::uint64_t ticket = 0;
};

// The emitter of one claimed sign_in original (http-api-login-v1 §3): one publication at most.
class CarrierEmitter final : public SessionCredentialEmitter {
  public:
    explicit CarrierEmitter(Target target) : target_(std::move(target)) {}
    CredentialPublication publish(std::span<const char, 64> token_hex,
                                  const SessionCredentialMetadata &, SessionClockSample) override {
        auto target = std::exchange(target_, {});
        if (!target.replies)
            return CredentialPublication::delivery_unknown;
        std::unique_ptr<auth_reply::SecretReply> reply;
        try {
            reply = std::make_unique<auth_reply::SecretReply>();
        } catch (...) {
            return CredentialPublication::delivery_unknown;
        }
        if (!auth_reply::write_login_result(*reply, token_hex) ||
            !target.replies->deliver(target.ticket, reply))
            return CredentialPublication::delivery_unknown;
        return CredentialPublication::handed_to_emitter;
    }

  private:
    Target target_;
};
} // namespace

struct AuthBridge::Impl final : at::Extension {
    std::weak_ptr<Impl> self;
    bool login_only = false;
    auth::AuthHost *host = nullptr; // Qt owner, bound once
    StartOriginal login, owner_setup;
    std::unique_ptr<QObject> owner; // Qt owner: the receiver of admissions
    std::shared_ptr<LoginRouteDecoder> login_decoder = std::make_shared<LoginRouteDecoder>();
    std::shared_ptr<OwnerSetupRouteDecoder> setup_decoder =
        std::make_shared<OwnerSetupRouteDecoder>();
    Target starting_login; // Qt owner: the sign_in original whose starter call is running
    Target last_setup;     // Qt owner: the initial_owner original admitted last

    // Login (EI A, desktop_sign_in), then owner setup (ET A, public_pre_session), guarded.
    std::vector<at::Route> routes() const override {
        std::vector<at::Route> all{
            {std::string(login_target), AccountTransportPurpose::desktop_sign_in, false}};
        if (!login_only)
            all.push_back({std::string(owner_setup_target),
                           AccountTransportPurpose::public_pre_session, true});
        return all;
    }
    std::optional<session_ingress::AuthHook> hook() override {
        auto port = host ? host->reservation_port() : nullptr;
        if (!port)
            return std::nullopt;
        return session_ingress::AuthHook{login_decoder, std::move(port), setup_decoder};
    }
    bool admit(api_host::Ingress &ingress, const api_host::PeerLease &lease,
               bounded_http::Request &request, session_ingress::Handoff handoff, std::size_t route,
               std::shared_ptr<at::Replies> replies, std::uint64_t ticket) override {
        const auto all = routes();
        if (!owner || !replies || route >= all.size())
            return false;
        auto issued = ingress.auth_peer(lease);
        auto *peer = std::get_if<api_host::AuthPeer>(&issued);
        if (!peer)
            return false;
        auto token = std::make_shared<api_host::AuthPeer>(std::move(*peer));
        auth::attach_foundation_first_read(*token, request); // TB §3, in this IO0 callback
        return QMetaObject::invokeMethod(
            owner.get(),
            [weak = self, token, handoff = std::move(handoff), guarded = all[route].guarded,
             target = Target{replies, ticket}] {
                if (const auto i = weak.lock())
                    i->begin(std::move(*token), handoff, guarded, target);
                else
                    (void)target.replies->refuse(target.ticket);
            },
            Qt::QueuedConnection);
    }
    // Qt owner: AuthHost admission of one original, then its starter; any refusal, and an
    // admitted original that ends without a reply (on_ended), answers the fixed 503.
    void begin(api_host::AuthPeer peer, const session_ingress::Handoff &handoff, bool guarded,
               const Target &target) {
        const auto &start = guarded ? owner_setup : login;
        if (!host || !start) {
            (void)target.replies->refuse(target.ticket);
            return;
        }
        auto admitted =
            guarded ? host->try_begin_guarded(std::move(peer), handoff,
                                              auth::GuardedPurpose::initial_owner)
                    : host->try_begin_auth(std::move(peer), handoff, auth::AuthPurpose::sign_in);
        auto *q = std::get_if<auth::AuthRequestHandle>(&admitted);
        if (!q) {
            (void)target.replies->refuse(target.ticket);
            return;
        }
        q->on_ended([target] { (void)target.replies->refuse(target.ticket); });
        if (guarded) {
            last_setup = target;
            start(std::move(*q));
            return;
        }
        // R1280W-1: a login emitter binds only inside this starter call, also cleared on a throw.
        struct Clear {
            Target &slot;
            ~Clear() { slot = {}; }
        } clear{starting_login};
        starting_login = target;
        start(std::move(*q));
    }
};

namespace {
// IE E5 over the carrier: reserve() binds the initial_owner original admitted last.
class CarrierOutput final : public identity::SecretOutput {
  public:
    explicit CarrierOutput(std::weak_ptr<AuthBridge::Impl> bridge) : bridge_(std::move(bridge)) {}
    bool reserve() override {
        const auto bridge = bridge_.lock();
        if (!bridge || !bridge->last_setup.replies || target_.replies)
            return false;
        target_ = std::exchange(bridge->last_setup, {});
        return true;
    }
    void deliver(std::span<const char> codes) override {
        auto target = std::exchange(target_, {});
        if (!target.replies)
            return;
        try {
            auto reply = std::make_unique<auth_reply::SecretReply>();
            if (auth_reply::write_owner_setup_result(*reply, codes))
                (void)target.replies->deliver(target.ticket, reply);
        } catch (...) {
        }
    }
    void release() override { target_ = {}; }

  private:
    std::weak_ptr<AuthBridge::Impl> bridge_;
    Target target_;
};
} // namespace

AuthBridge::AuthBridge(bool login_only) : impl_(std::make_shared<Impl>()) {
    impl_->self = impl_;
    impl_->login_only = login_only;
}
AuthBridge::~AuthBridge() = default;

void AuthBridge::bind(api_host::auth::AuthHost &host, StartOriginal login,
                      StartOriginal owner_setup) {
    if (impl_->host)
        return;
    impl_->host = &host;
    impl_->login = std::move(login);
    if (!impl_->login_only)
        impl_->owner_setup = std::move(owner_setup);
    impl_->owner = std::make_unique<QObject>();
}

std::shared_ptr<SessionCredentialEmitter> AuthBridge::claim_login_emitter() {
    return std::make_shared<CarrierEmitter>(impl_->starting_login);
}

std::shared_ptr<identity::SecretOutput> AuthBridge::secret_output() {
    return std::make_shared<CarrierOutput>(impl_);
}

api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      Composition composition) {
    if (!composition.auth)
        return api_host::Failure::invalid_options;
    return auth_transport::make_drogon_transport(std::move(options), std::move(observer),
                                                 std::move(composition.base),
                                                 composition.auth->impl());
}

} // namespace subathon::server::auth_routes
