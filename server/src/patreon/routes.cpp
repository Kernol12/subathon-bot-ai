// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/patreon/routes.hpp>

#include <QPointer>
#include <QScopeGuard>
#include <QTimer>
#include <algorithm>
#include <sodium.h>
#include <utility>

namespace subathon::server::patreon {
namespace {
// Independent limits for queued bodies, outstanding states and provider calls.
constexpr unsigned capacity = 32;

void wipe(QByteArray &value) {
    if (value.isDetached())
        sodium_memzero(value.data(), size_t(value.size()));
}
QByteArray own(const QByteArray &bytes) { return QByteArray(bytes.constData(), bytes.size()); }

// Keep a unique input allocation all the way to provider transfer. A queued
// functor that Qt discards on teardown still destroys this owner.
struct CallbackOwner {
    Callback input;
    explicit CallbackOwner(Callback &&value) : input(std::move(value)) {}
    CallbackOwner(CallbackOwner &&) = default;
    ~CallbackOwner() {
        wipe(input.code);
        wipe(input.state);
    }
};

bool hosted(const QUrl &url) {
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty() &&
           url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment() &&
           url.toEncoded().size() <= Routes::field_limit;
}
bool configured(const Installation &site) {
    return site.client_provisioned && !site.client_id.isEmpty() &&
           site.client_id.size() <= Routes::field_limit && hosted(site.callback) &&
           hosted(site.webhook) && site.callback != site.webhook;
}

ConnectorReport report(const Installation &site, ConnectorConsent consent) {
    ConnectorReport out;
    out.installation =
        configured(site) ? ConnectorInstallation::validated : ConnectorInstallation::missing;
    out.account_consent = consent;
    out.connection = ConnectorConnection::disconnected;
    for (const auto feature : {ConnectorFeature::application_registration,
                               ConnectorFeature::webhook_setup, ConnectorFeature::browser_link})
        out.capabilities.features.emplace(feature, ConnectorSupport::supported);
    return out;
}

int status(Result value) {
    switch (value) {
    case Result::linked:
        return 200;
    case Result::invalid_callback:
    case Result::expired:
        return 400;
    case Result::unauthenticated:
        return 401;
    case Result::too_large:
        return 413;
    case Result::stale:
        return 409;
    case Result::denied:
    case Result::revoked:
    case Result::forbidden:
    case Result::unverified_source:
    case Result::insufficient_scope:
        return 403;
    default:
        return 503;
    }
}

void respond(const Response &response, Result value) {
    if (!response.revoked || response.revoked->load() || !response.deliver)
        return;
    try {
        response.deliver({status(value), value});
    } catch (...) {
        // A transport failure cannot change a committed grant or trigger a retry.
    }
}

bool expired(qint64 start, qint64 now) {
    return now < start || quint64(now) - quint64(start) >= Routes::lifetime_ms;
}

Result provider_failure(ProviderFailure failure) {
    switch (failure) {
    case ProviderFailure::denied:
        return Result::denied;
    case ProviderFailure::revoked:
        return Result::revoked;
    default:
        return Result::unavailable;
    }
}
} // namespace

Routes::Routes(Installation site, GrantWriter &grants, Provider &provider, Runtime &runtime)
    : site_(std::move(site)), grants_(grants), provider_(provider), runtime_(runtime) {
    // A typed port may supply raw-backed arrays. Keep no borrowed buffers.
    site_.installation.detach();
    site_.connector.detach();
    site_.client_id.detach();
    site_.webhook_key.detach();
}

Routes::~Routes() {
    discard_attempts();
    wipe(site_.webhook_key);
}

void Routes::discard_attempts(std::optional<qint64> now) {
    for (auto it = attempts_.begin(); it != attempts_.end();) {
        if (!now || expired(it->second.started, *now)) {
            auto node = attempts_.extract(it++);
            wipe(node.key());
        } else {
            ++it;
        }
    }
}

Snapshot Routes::current(const Initiator &who, Operation op) {
    auto snapshot = grants_.read(who, op);
    if (snapshot.attempt) {
        const auto &policy = snapshot.attempt->policy;
        if (site_.installation != policy.installation || site_.connector != policy.connector ||
            site_.revision != policy.setup_revision)
            return {Result::stale, {}, ConnectorConsent::unknown};
    }
    return snapshot;
}

Guidance Routes::setup(const Initiator &who) {
    const auto allowed =
        grants_.authorize_setup(who, site_.installation, site_.connector, site_.revision);
    if (allowed != Result::ready)
        return {allowed, {}, {}};
    // Consent is optional metadata. A missing selection or unreadable slot
    // leaves it unknown and never produces an attempt usable for linking.
    const auto consent = current(who, Operation::health).consent;
    const auto info = report(site_, consent);
    const bool ready = info.installation == ConnectorInstallation::validated;
    ConnectorSetupGuidance guide{info.installation,
                                 info.account_consent,
                                 ConnectorSupport::supported,
                                 ConnectorSupport::unknown,
                                 ConnectorSupport::supported,
                                 {},
                                 ready ? ConnectorLink::available : ConnectorLink::needs_setup};
    if (hosted(site_.callback))
        guide.callback_url = site_.callback.toString(QUrl::FullyEncoded).toStdString();
    return {ready ? Result::ready : Result::setup_required, std::move(guide),
            hosted(site_.webhook) ? site_.webhook : QUrl{}};
}

Link Routes::begin(const Initiator &who) {
    auto snapshot = current(who, Operation::begin);
    if (!snapshot.attempt || snapshot.result != Result::ready)
        return {snapshot.result, {}};
    if (!configured(site_))
        return {Result::setup_required, {}};
    const auto now = runtime_.now_ms();
    discard_attempts(now);
    if (attempts_.size() >= capacity)
        return {Result::unavailable, {}};
    auto state = runtime_.new_state();
    const auto clear_state = qScopeGuard([&] { wipe(state); });
    if (state.isEmpty() || state.size() > field_limit || attempts_.contains(state) ||
        !std::ranges::all_of(state, [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   c == '-' || c == '_';
        }))
        return {Result::unavailable, {}};
    state.detach();
    auto url = authorization_url(site_.client_id, site_.callback, snapshot.attempt->policy.required,
                                 state);
    attempts_.emplace(std::move(state), Pending{std::move(*snapshot.attempt), now});
    return {Result::ready, std::move(url)};
}

Result Routes::disconnect(const Initiator &who) {
    const auto snapshot = current(who, Operation::disconnect);
    if (!snapshot.attempt)
        return snapshot.result;
    const auto result = grants_.disconnect(*snapshot.attempt);
    if (result == Result::disconnected) {
        discard_attempts();
        failure_.reset();
    }
    return result;
}

Health Routes::health(const Initiator &who) {
    const auto snapshot = current(who, Operation::health);
    if (!snapshot.attempt)
        return {snapshot.result, Result::unavailable, {}};
    auto result = snapshot.result;
    if (result == Result::ready) {
        result =
            snapshot.consent == ConnectorConsent::granted ? Result::linked : Result::disconnected;
        if (failure_ && failure_->first.policy == snapshot.attempt->policy &&
            failure_->first.grant_revision == snapshot.attempt->grant_revision)
            result = failure_->second;
    }
    if (!configured(site_))
        result = Result::setup_required;
    return {result, webhook_health_.load(), report(site_, snapshot.consent)};
}

bool Routes::reserve(const Response &response) {
    if (queued_.fetch_add(1) < capacity)
        return true;
    --queued_;
    respond(response, Result::unavailable);
    return false;
}

void Routes::webhook(Webhook input, Response response) {
    if (input.body.size() > body_limit || input.signature.size() > field_limit ||
        input.trigger.size() > field_limit) {
        webhook_health_ = Result::too_large;
        respond(response, Result::too_large);
        return;
    }
    if (!reserve(response))
        return;
    // Only the body and signature participate. Never forward or retain the trigger.
    QMetaObject::invokeMethod(
        this,
        [this, body = own(input.body), signature = own(input.signature),
         response = std::move(response)] {
            --queued_;
            const auto outcome = site_.webhook_key.isEmpty() ? Result::unavailable
                                 : authentic(body, signature, site_.webhook_key)
                                     ? Result::identity_unknown
                                     : Result::unauthenticated;
            webhook_health_ = outcome;
            respond(response, outcome);
        },
        Qt::QueuedConnection);
}

void Routes::callback(Callback request, Response response) {
    CallbackOwner owner(std::move(request));
    auto &input = owner.input;
    if (input.code.size() > field_limit || input.state.size() > field_limit) {
        respond(response, Result::too_large);
        return;
    }
    if (input.destination != site_.callback || input.state.isEmpty()) {
        respond(response, Result::invalid_callback);
        return;
    }
    if (!reserve(response))
        return;
    // detach copies borrowed or shared input only, leaving the caller's
    // storage untouched and preserving an already unique buffer.
    input.state.detach();
    input.code.detach();
    QMetaObject::invokeMethod(
        this,
        [this, owner = std::move(owner), response = std::move(response)]() mutable {
            --queued_;
            receive(owner.input, std::move(response));
        },
        Qt::QueuedConnection);
}

void Routes::receive(Callback &input, Response response) {
    auto entry = attempts_.extract(input.state);
    if (entry.empty())
        return respond(response, Result::invalid_callback);
    wipe(entry.key());
    auto &pending = entry.mapped();
    if (expired(pending.started, runtime_.now_ms()))
        return respond(response, Result::expired);
    if (input.denied != input.code.isEmpty())
        return respond(response, Result::invalid_callback);
    const auto snapshot = current(pending.attempt.initiator, Operation::callback);
    if (!snapshot.attempt || snapshot.result != Result::ready)
        return respond(response, snapshot.result);
    if (*snapshot.attempt != pending.attempt)
        return respond(response, Result::stale);
    if (input.denied) {
        failure_ = {pending.attempt, Result::denied};
        return respond(response, Result::denied);
    }
    if (verifying_ >= capacity)
        return respond(response, Result::unavailable);
    exchange(std::move(pending), input.code, std::move(response));
}

// The reply deadline and provider completion run on the owner thread. Only
// the first may publish a result, but only provider completion frees capacity.
void Routes::exchange(Pending pending, QByteArray &code, Response response) {
    struct InFlight {
        Pending pending;
        Response response;
    };
    auto slot = std::make_shared<std::optional<InFlight>>(
        InFlight{std::move(pending), std::move(response)});
    auto *deadline = new QTimer(this);
    deadline->setSingleShot(true);
    deadline->setTimerType(Qt::PreciseTimer);
    auto finish = [this, guard = QPointer<QTimer>(deadline), slot](Verification verified) {
        auto *evidence = std::get_if<Evidence>(&verified);
        const auto cleanup = qScopeGuard([&] {
            if (evidence)
                wipe(evidence->grant_material);
        });
        if (!guard || !*slot)
            return;
        auto operation = std::move(**slot);
        slot->reset();
        guard->stop();
        guard->deleteLater();
        auto &attempt = operation.pending.attempt;
        Result result;
        if (expired(operation.pending.started, runtime_.now_ms()))
            result = Result::expired;
        else if (!evidence)
            result = provider_failure(std::get<ProviderFailure>(verified));
        else {
            result = verify_evidence(*evidence, attempt.policy);
            if (result == Result::ready)
                result = grants_.install(attempt, *evidence);
        }

        if (result == Result::linked) {
            failure_.reset();
        } else if (result != Result::stale &&
                   current(attempt.initiator, Operation::callback).attempt == attempt) {
            // Provider failures and deadlines may bypass install. Never evict
            // a current failure with an obsolete policy or grant revision.
            failure_ = {std::move(attempt), result};
        }
        respond(operation.response, result);
    };
    connect(deadline, &QTimer::timeout, this, [finish] { finish(ProviderFailure::unavailable); });
    const auto start = (*slot)->pending.started;
    const auto now = runtime_.now_ms();
    if (expired(start, now)) {
        finish(ProviderFailure::unavailable);
        return;
    }
    deadline->start(int(lifetime_ms - (now - start)));
    auto completed = std::make_shared<bool>(false);
    std::function<void(Verification)> complete = [routes = QPointer<Routes>(this), completed,
                                                  finish](Verification result) {
        if (routes && !std::exchange(*completed, true))
            --routes->verifying_;
        finish(std::move(result));
    };
    ++verifying_;
    try {
        provider_.verify({site_.client_id, site_.callback, site_.revision, std::move(code)},
                         std::move(complete));
    } catch (...) {
        // A throw cannot prove that provider work stopped. The reply is
        // bounded even if the port never signals completion.
        finish(ProviderFailure::unavailable);
    }
}
} // namespace subathon::server::patreon
