// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333): the Authorization service of PR #960 §2 and the state contract, I3 base:
// guidance, application setup, begin_authorization, callback steps 1-8, start-up load and
// classification, store-unavailable, audit, scope registration, health and the API-005 report.
//
// Partial in I3 (advisor 333.41): every path marked "I4:" or "I5:" below refuses
// Refusal::invalid_input (or answers its neutral default) before any provider or store I/O and
// writes nothing. I4 and I5 replace each of them.
#include "twitch/wire.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <subathon/server/twitch_authorization_records.hpp>

namespace subathon::server::twitch {
namespace {
constexpr std::string_view token_url = "https://id.twitch.tv/oauth2/token";
constexpr std::string_view validate_url = "https://id.twitch.tv/oauth2/validate";
constexpr std::string_view authorize_url = "https://id.twitch.tv/oauth2/authorize";
constexpr std::size_t credential_bound = 256, token_bound = 4096;
constexpr std::uint64_t attempt_ttl_ms = 600000;
// The only member read from a token reply (§4 Probe step 1); other names are never stored.
constexpr std::array<std::string_view, 1> token_fields{"access_token"};

std::size_t index_of(GrantRole role) { return role == GrantRole::bot ? 1 : 0; }
Slot slot_of(GrantRole role) { return role == GrantRole::bot ? Slot::bot : Slot::broadcaster; }
constexpr std::array<GrantRole, 2> roles{GrantRole::broadcaster, GrantRole::bot};

std::optional<ReauthorizationReason> reason_of(RecordReason reason) {
    switch (reason) {
    case RecordReason::rejected:
        return ReauthorizationReason::rejected;
    case RecordReason::application_changed:
        return ReauthorizationReason::application_changed;
    case RecordReason::refresh_uncertain:
        return ReauthorizationReason::refresh_uncertain;
    case RecordReason::none:
        break;
    }
    return std::nullopt;
}

// Wipes the strings registered with it when it goes out of scope, on every exit including
// exceptions. A fixed capacity, so registering never allocates or throws.
class WipeOnExit final {
  public:
    WipeOnExit() = default;
    WipeOnExit(const WipeOnExit &) = delete;
    WipeOnExit &operator=(const WipeOnExit &) = delete;
    ~WipeOnExit() {
        for (std::size_t i = 0; i < count_; ++i)
            wire::wipe(*strings_[i]);
    }
    void add(std::string &text) noexcept {
        if (count_ < strings_.size())
            strings_[count_++] = &text;
    }

  private:
    std::array<std::string *, 4> strings_{};
    std::size_t count_ = 0;
};

ScopeSet normalized(ScopeSet scopes) {
    std::ranges::sort(scopes.values);
    const auto [first, last] = std::ranges::unique(scopes.values);
    scopes.values.erase(first, last);
    return scopes;
}
} // namespace

struct Authorization::State {
    State(HttpPort &http_port, Clock &clock_port, StateSource &state_source, GrantStore &grant_store,
          AuthorityPort &authority_port, GrantObserver &grant_observer, AuditPort &audit_port)
        : http(http_port), clock(clock_port), states(state_source), store(grant_store),
          authority(authority_port), observer(grant_observer), audit(audit_port) {}

    HttpPort &http;
    Clock &clock;
    StateSource &states;
    GrantStore &store;
    AuthorityPort &authority;
    GrantObserver &observer;
    AuditPort &audit;

    // Storage view. `loaded` is false until a load of every slot succeeds, and again after a failed
    // reconcile (reconcile_application); store-unavailable lasts until restart (state §3).
    bool loaded = false;
    bool store_unavailable = false;
    // unknown until a clean committed load has read the application slot (C333-UNLOADED).
    ApplicationState application = ApplicationState::unknown;
    std::string client_id;
    SecretBytes client_secret;

    struct Grant {
        GrantState state = GrantState::absent;
        std::optional<ReauthorizationReason> reason;
        std::optional<std::string> user_id, login;
        ScopeSet granted;
        std::uint64_t generation = 0;
        bool unreadable = false; // C333-UNREAD: a slot #270 or TWA1 could not read
    };
    std::array<Grant, 2> grants{};
    std::array<std::map<std::string, ScopeSet, std::less<>>, 2> registered{};

    // At most one pending attempt per role, in memory only (state §7).
    struct Attempt {
        std::string state;
        SessionBinding binding;
        AuthorizationIntent intent{AuthorizationIntent::link};
        ScopeSet scopes;
        std::string redirect_uri;
        std::string client_id;
        std::optional<std::uint64_t> started_ms;
    };
    std::array<std::optional<Attempt>, 2> attempts{};

    // --- store access; an exception from the port is writer_terminal (C333I2-1) ---------------

    LoadResult load(std::span<const Slot> slots) {
        try {
            return store.load(slots);
        } catch (...) {
            return LoadFailure::writer_terminal;
        }
    }
    StageOutcome stage(std::span<const SlotGuard> guards, std::span<const SlotWrite> writes,
                       const std::optional<UnitAuthority> &unit) {
        try {
            return store.stage(guards, writes, unit);
        } catch (...) {
            return {StageResult::writer_terminal, std::nullopt};
        }
    }

    // State §3 store-unavailable: every leasable role ends and is uncertain, attempts are
    // dropped, and nothing more is staged, loaded or sent until restart.
    void enter_store_unavailable() {
        store_unavailable = true;
        for (const auto role : roles) {
            auto &grant = grants[index_of(role)];
            if (grant.state == GrantState::healthy || grant.state == GrantState::unverified) {
                grant.state = GrantState::uncertain;
                observer.ended(role, grant.generation);
            }
        }
        attempts = {};
    }

    void classify_application(const SlotValue &value) {
        application = ApplicationState::absent;
        client_id.clear();
        client_secret = SecretBytes{};
        if (std::holds_alternative<SlotUnreadable>(value)) {
            application = ApplicationState::unreadable; // C333-UNREAD (2)
            return;
        }
        const auto *bytes = std::get_if<SecretBytes>(&value);
        if (!bytes)
            return; // missing: absent
        auto decoded = decode_record(Slot::application, bytes->bytes());
        auto *record = std::get_if<ApplicationRecord>(&decoded);
        if (!record) {
            application = ApplicationState::unreadable; // C333-UNREAD (1)
            return;
        }
        application = ApplicationState::validated;
        client_id = record->client_id;
        client_secret = std::move(record->client_secret);
    }

    // State §5 at start-up. I4: a stored `02` is validated and a stored `04` gets its V11
    // rewrite; until then both stay uncertain (never leased) and nothing is sent or staged.
    void classify_grant(GrantRole role, const SlotValue &value) {
        Grant grant;
        if (std::holds_alternative<SlotUnreadable>(value)) {
            grant.state = GrantState::uncertain;
            grant.unreadable = true;
        } else if (const auto *bytes = std::get_if<SecretBytes>(&value)) {
            auto decoded = decode_record(slot_of(role), bytes->bytes());
            if (const auto *record = std::get_if<GrantRecord>(&decoded)) {
                grant.generation = record->generation;
                if (!record->user_id.empty())
                    grant.user_id = record->user_id;
                if (!record->login.empty())
                    grant.login = record->login;
                switch (record->state) {
                case GrantRecordState::absent:
                    break;
                case GrantRecordState::reauthorization_required:
                    grant.state = GrantState::reauthorization_required;
                    grant.reason = reason_of(record->reason);
                    break;
                case GrantRecordState::active:
                    // C333-CID: classification only, no rewrite, no provider request.
                    if (application == ApplicationState::validated &&
                        record->client_id != client_id) {
                        grant.state = GrantState::reauthorization_required;
                        grant.reason = ReauthorizationReason::application_changed;
                    } else {
                        grant.state = GrantState::uncertain;
                        grant.granted = record->scopes;
                    }
                    break;
                case GrantRecordState::refresh_in_flight:
                    grant.state = GrantState::uncertain;
                    break;
                }
            } else {
                grant.state = GrantState::uncertain; // C333-UNREAD (1)
                grant.unreadable = true;
            }
        }
        grants[index_of(role)] = std::move(grant);
    }

    // The start-up load (state §5). load_failed leaves every role uncertain and is retried by
    // maintain(); writer_unavailable and writer_terminal mean store-unavailable.
    void load_all() {
        constexpr std::array<Slot, 3> slots{Slot::application, Slot::broadcaster, Slot::bot};
        auto result = load(slots);
        if (const auto *failure = std::get_if<LoadFailure>(&result)) {
            // A slot that was not read is never shown as absent (R333I3-1): every role is
            // uncertain after any failed load. Leasable roles end first (store-unavailable).
            if (*failure != LoadFailure::load_failed)
                enter_store_unavailable();
            for (auto &grant : grants)
                grant.state = GrantState::uncertain;
            return;
        }
        auto &loaded_slots = std::get<std::vector<LoadedSlot>>(result);
        for (const auto &slot : loaded_slots)
            if (slot.slot == Slot::application)
                classify_application(slot.value);
        for (const auto &slot : loaded_slots)
            if (slot.slot != Slot::application)
                classify_grant(slot.slot == Slot::bot ? GrantRole::bot : GrantRole::broadcaster,
                               slot.value);
        loaded = true;
    }

    // After a `stale` management unit, the application slot is reloaded (state §3).
    void reconcile_application() {
        constexpr std::array<Slot, 1> slots{Slot::application};
        auto result = load(slots);
        if (const auto *failure = std::get_if<LoadFailure>(&result)) {
            // The slot changed under a guard and could not be read again: it is not known any
            // more (C333-UNLOADED). maintain() repeats the whole load after load_failed.
            application = ApplicationState::unknown;
            loaded = false;
            if (*failure != LoadFailure::load_failed)
                enter_store_unavailable();
            return;
        }
        for (const auto &slot : std::get<std::vector<LoadedSlot>>(result))
            classify_application(slot.value);
    }

    [[nodiscard]] ScopeSet registered_scopes(GrantRole role) const {
        ScopeSet out;
        for (const auto &[consumer, scopes] : registered[index_of(role)])
            out.values.insert(out.values.end(), scopes.values.begin(), scopes.values.end());
        return normalized(std::move(out));
    }

    // Single-flow admission (state §4): no unit is ever held in I3, so only the store state
    // applies.
    [[nodiscard]] bool admitted() const { return loaded && !store_unavailable; }

    // State §4 Probe with the submitted pair; nullopt when the pair is confirmed.
    // Erasure (V333I3-1, V333I3-3): every buffer that holds the secret or the token belongs to a
    // request or reply and is wiped on every exit, including exceptions. Each reply is
    // direct-initialized from exchange(), so no moved-from temporary is left behind, and each
    // WipeOnExit is declared after the object it wipes, so it is destroyed first. The token is
    // copied once, straight into the validate request's own header string.
    std::optional<Refusal> probe(std::string_view id, std::span<const unsigned char> secret) {
        HttpRequest validate;
        WipeOnExit validate_wipe; // the token header, also if the token request fails midway
        {
            HttpRequest request;
            WipeOnExit request_wipe;
            request.method = "POST";
            request.url = token_url;
            request.headers = {{"Content-Type", "application/x-www-form-urlencoded"}};
            request_wipe.add(request.form_body);
            // Reserved once, so the secret is never left behind in a reallocated buffer.
            request.form_body.reserve(64 + 3 * (id.size() + secret.size()));
            request.form_body = "client_id=";
            wire::append_encoded(request.form_body, id);
            request.form_body += "&client_secret=";
            wire::append_encoded(request.form_body, secret);
            request.form_body += "&grant_type=client_credentials";
            auto reply = http.exchange(request);
            WipeOnExit reply_wipe;
            wire::wipe(request.form_body);
            auto *response = std::get_if<HttpResponse>(&reply);
            if (!response)
                return Refusal::transport;
            reply_wipe.add(response->body);
            const auto document =
                response->status == 200 ? wire::read_object(response->body, token_fields)
                                        : std::nullopt;
            wire::wipe(response->body);
            if (!document)
                return Refusal::provider_unclassified;
            // An admissible token is one String of 1-4096 bytes; a repeated member is not
            // (C333-DUP). Then there is no validate request.
            const auto *value = document->one("access_token");
            if (!value || value->kind != wire::JsonValue::Kind::string || value->text.empty() ||
                value->text.size() > token_bound)
                return Refusal::provider_unclassified;
            validate.method = "GET";
            validate.url = validate_url;
            validate.headers.emplace_back("Authorization", std::string{});
            auto &header = validate.headers.back().second;
            validate_wipe.add(header);
            header.reserve(6 + value->text.size());
            header += "OAuth ";
            header += value->text.view();
        } // the reply, its decoded token and the form body are wiped here
        auto checked = http.exchange(validate);
        WipeOnExit checked_wipe; // the validate reply may echo the token in an error body
        for (auto &[name, value] : validate.headers)
            wire::wipe(value);
        if (auto *body = std::get_if<HttpResponse>(&checked))
            checked_wipe.add(body->body);
        wire::Expectation expected;
        expected.client_id = std::string(id);
        expected.identity = wire::Expectation::Identity::null;
        expected.any_scopes = true;
        const auto result = wire::classify(checked, expected, clock.utc_ms());
        // The token is discarded: never stored, leased or revoked (§4 Probe step 3).
        switch (result.kind) {
        case wire::Validation::Kind::valid:
            return std::nullopt;
        case wire::Validation::Kind::invalid:
            return Refusal::provider_unclassified;
        case wire::Validation::Kind::unavailable:
            return result.unavailable == wire::Validation::Unavailable::transport ? Refusal::transport
                   : result.unavailable == wire::Validation::Unavailable::clock
                       ? Refusal::clock_unavailable
                       : Refusal::provider_unclassified;
        case wire::Validation::Kind::mismatch:
            return result.field == wire::Field::client_id ? Refusal::client_mismatch
                                                          : Refusal::provider_unclassified;
        }
        return Refusal::provider_unclassified;
    }
};

Authorization::Authorization(HttpPort &http, Clock &clock, StateSource &states, GrantStore &store,
                             AuthorityPort &authority, GrantObserver &observer, AuditPort &audit)
    : state_(std::make_unique<State>(http, clock, states, store, authority, observer, audit)) {}

Authorization::~Authorization() = default;

ApplicationGuidance Authorization::guidance(const ConnectorSetupContext &context) const {
    const auto &s = *state_;
    ApplicationGuidance out;
    out.state = s.application;
    if (s.application == ApplicationState::validated)
        out.client_id = s.client_id;
    out.callback_url = context.installation_callback_url;
    out.store_available = !s.store_unavailable;
    return out;
}

Outcome<ApplicationGuidance> Authorization::submit_application(
    const SessionBinding &binding, std::string_view client_id,
    std::span<const unsigned char> secret, const ConnectorSetupContext &context) {
    auto &s = *state_;
    // PR #960 §4 precedence; the pre-check comes before admission (C333-5) and is not I/O.
    if (!s.authority.current(binding, Operation::configure_application, std::nullopt, true))
        return Refusal::denied;
    if (client_id.size() > credential_bound || secret.size() > credential_bound)
        return Refusal::resource_limit;
    if (client_id.empty() || secret.empty())
        return Refusal::invalid_input;
    // C333-CB, C333P2A-2: the callback from this call's context, before the probe.
    if (!context.installation_callback_url)
        return Refusal::callback_unconfigured;
    bool same = false;
    switch (s.application) {
    case ApplicationState::unknown:
        return Refusal::store_failed; // C333-UNLOADED (3): not read yet, before any I/O
    case ApplicationState::unreadable:
        return Refusal::credential_unreadable; // C333-UNREAD (2), before any I/O
    case ApplicationState::absent:
        break; // first setup
    case ApplicationState::validated:
        same = s.client_id == client_id && std::ranges::equal(s.client_secret.bytes(), secret);
        // Admission first (state §4 l.151-152), so store-unavailable refuses store_failed; I4's
        // credential-change flow keeps this order (R333I3-6).
        if (!same && !s.admitted())
            return Refusal::store_failed;
        if (!same)
            return Refusal::invalid_input; // I4: a credential change (state §4, 333.22)
        break;
    }
    if (!s.admitted())
        return Refusal::store_failed;
    if (const auto refused = s.probe(client_id, secret))
        return *refused;
    if (same)
        return guidance(context); // the stored pair: nothing written, nothing audited (§4)

    // First setup: one unit guards the application slot as missing and writes `01`.
    ApplicationRecord record{std::string(client_id), SecretBytes::copy_of(secret)};
    const auto encoded = encode_record(record);
    if (encoded.bytes().empty())
        return Refusal::invalid_input; // never stage an empty encoding (R333I1-2)
    const std::array<SlotGuard, 1> guards{SlotGuard{Slot::application, std::nullopt}};
    const std::array<SlotWrite, 1> writes{SlotWrite{Slot::application, encoded.bytes()}};
    const auto outcome = s.stage(guards, writes,
                                 UnitAuthority{binding, Operation::configure_application,
                                               std::nullopt, true});
    switch (outcome.result) {
    case StageResult::committed:
        if (!outcome.decision) { // C333-STAGE: a protocol-error completion
            s.enter_store_unavailable();
            return Refusal::store_failed;
        }
        s.application = ApplicationState::validated;
        s.client_id = record.client_id;
        s.client_secret = std::move(record.client_secret);
        s.audit.record({Operation::configure_application, binding.account_ref,
                        outcome.decision->decision_ref, std::nullopt,
                        AuditOutcome::application_configured});
        return guidance(context);
    case StageResult::denied:
        return Refusal::denied;
    case StageResult::stale:
        s.reconcile_application();
        return Refusal::store_failed;
    case StageResult::not_started:
    case StageResult::rolled_back:
        return Refusal::store_failed;
    case StageResult::writer_unavailable:
    case StageResult::writer_terminal:
        s.enter_store_unavailable();
        return Refusal::store_failed;
    }
    s.enter_store_unavailable();
    return Refusal::store_failed;
}

Outcome<std::string> Authorization::begin_authorization(const SessionBinding &binding,
                                                        GrantRole role,
                                                        AuthorizationIntent intent,
                                                        const ConnectorSetupContext &context) {
    auto &s = *state_;
    if (!s.authority.current(binding, Operation::link_grant, role, false))
        return Refusal::denied;
    if (!context.installation_callback_url)
        return Refusal::callback_unconfigured;
    switch (s.application) {
    case ApplicationState::unknown:
        return Refusal::store_failed; // C333-UNLOADED (3): never application_missing
    case ApplicationState::unreadable:
        return Refusal::credential_unreadable; // C333-UNREAD (2)
    case ApplicationState::absent:
        return Refusal::application_missing;
    case ApplicationState::validated:
        break;
    }
    if (s.grants[index_of(role)].unreadable)
        return Refusal::credential_unreadable; // ex. 36
    if (!s.admitted())
        return Refusal::store_failed;

    State::Attempt attempt;
    attempt.state = wire::state_text(s.states.next()); // C333-STATE
    attempt.binding = binding;
    attempt.intent = intent;
    attempt.scopes = s.registered_scopes(role);
    attempt.redirect_uri = *context.installation_callback_url;
    attempt.client_id = s.client_id;
    attempt.started_ms = s.clock.elapsed_ms();

    // D2: exactly client_id, force_verify, redirect_uri, response_type, scope and state.
    std::string scope;
    for (const auto &value : attempt.scopes.values)
        scope += (scope.empty() ? "" : " ") + value;
    std::string url(authorize_url);
    url += "?client_id=";
    wire::append_encoded(url, attempt.client_id);
    url += "&force_verify=true&redirect_uri=";
    wire::append_encoded(url, attempt.redirect_uri);
    url += "&response_type=code&scope=";
    wire::append_encoded(url, scope);
    url += "&state=";
    url += attempt.state;
    s.attempts[index_of(role)] = std::move(attempt); // supersedes an older attempt for the role
    return url;
}

Outcome<GrantHealth> Authorization::complete_callback(const CallbackQuery &query) {
    auto &s = *state_;
    // Steps 1-2: bounds, then shape.
    auto parsed = wire::parse_query(query.raw_query);
    if (const auto *refused = std::get_if<Refusal>(&parsed))
        return *refused;
    const auto &params = std::get<wire::Params>(parsed);
    // Step 3: store-unavailable, before the state lookup.
    if (s.store_unavailable)
        return Refusal::store_failed;
    // Step 4: the exact recorded state (C333-STATE); nothing is consumed on a miss.
    const auto *state = wire::param(params, "state");
    std::optional<std::size_t> found;
    for (std::size_t i = 0; state && i < s.attempts.size(); ++i)
        if (s.attempts[i] && s.attempts[i]->state == state->view())
            found = i;
    if (!found)
        return Refusal::unknown_state;
    // Step 5: busy admission. No flow or service unit is ever held in I3.
    // Step 6: consume the attempt (in memory only; the store is untouched).
    auto attempt = std::move(*s.attempts[*found]);
    s.attempts[*found].reset();
    // Step 7: TTL by elapsed time; an unknown elapsed time expires the attempt.
    const auto now = s.clock.elapsed_ms();
    if (!now || !attempt.started_ms || *now < *attempt.started_ms ||
        *now - *attempt.started_ms >= attempt_ttl_ms)
        return Refusal::attempt_expired;
    // Step 8: a denial redirect or a missing code is not interpreted.
    if (wire::param(params, "error") || !wire::param(params, "code"))
        return Refusal::authorization_not_completed;
    // I4: steps 9-17 (exchange, validation, identity checks and the link unit). Nothing has been
    // sent or written at this point.
    return Refusal::invalid_input;
}

void Authorization::register_required_scopes(GrantRole role, std::string_view consumer,
                                             ScopeSet scopes) {
    // C333-REG: a consumer's call replaces its own set; a role's set is the union.
    state_->registered[index_of(role)][std::string(consumer)] = normalized(std::move(scopes));
}

Outcome<TokenLease> Authorization::acquire_user_token(GrantRole, const ScopeSet &) {
    return Refusal::invalid_input; // I5: leasing (state §2)
}

bool Authorization::lease_current(GrantRole, std::uint64_t) const {
    return false; // I5: no generation is leasable before leasing exists
}

void Authorization::report_rejected(GrantRole, std::uint64_t) {
    // I5: report_rejected validation (state §5). Ignored until then.
}

void Authorization::start() { state_->load_all(); }

void Authorization::maintain() {
    auto &s = *state_;
    // Repeats the load of every slot after a start-up load or a reconcile that was load_failed.
    // I4/I5: follow-up flows, held units, hourly validation, margin refresh and expiry.
    if (!s.loaded && !s.store_unavailable)
        s.load_all();
}

Outcome<DisconnectReport> Authorization::disconnect(const SessionBinding &, GrantRole) {
    return Refusal::invalid_input; // I4: disconnect (state §8)
}

GrantHealth Authorization::health(GrantRole role) const {
    const auto &s = *state_;
    const auto &grant = s.grants[index_of(role)];
    GrantHealth out;
    out.role = role;
    out.state = grant.state;
    out.reason = grant.reason;
    out.user_id = grant.user_id;
    out.login = grant.login;
    out.granted = grant.granted;
    out.generation = grant.generation;
    for (const auto &scope : s.registered_scopes(role).values)
        if (!std::ranges::binary_search(grant.granted.values, scope))
            out.missing.values.push_back(scope);
    return out;
}

ConnectorReport Authorization::report(GrantRole role) const {
    const auto &s = *state_;
    ConnectorReport out;
    // PR #960 §3 projection; an unreadable (C333-UNREAD (2)) or not yet read (C333-UNLOADED (2))
    // application is unknown, as is any state while the store is unavailable.
    switch (s.application) {
    case ApplicationState::validated:
        out.installation = ConnectorInstallation::validated;
        break;
    case ApplicationState::absent:
        out.installation = ConnectorInstallation::missing;
        break;
    case ApplicationState::unreadable:
    case ApplicationState::unknown:
        out.installation = ConnectorInstallation::unknown;
        break;
    }
    if (s.store_unavailable)
        out.installation = ConnectorInstallation::unknown;
    switch (s.grants[index_of(role)].state) {
    case GrantState::healthy:
    case GrantState::unverified:
        out.account_consent = ConnectorConsent::granted;
        break;
    case GrantState::absent:
    case GrantState::reauthorization_required:
        out.account_consent = ConnectorConsent::missing;
        break;
    case GrantState::uncertain:
        out.account_consent = ConnectorConsent::unknown;
        break;
    }
    out.capabilities.features = {{ConnectorFeature::application_registration,
                                  ConnectorSupport::supported},
                                 {ConnectorFeature::browser_link, ConnectorSupport::supported},
                                 {ConnectorFeature::public_client_setup,
                                  ConnectorSupport::unsupported}};
    return out;
}
} // namespace subathon::server::twitch
