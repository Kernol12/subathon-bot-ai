// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333): the Authorization service of PR #960 §2 and the state contract: guidance,
// application setup and credential changes, begin_authorization and callbacks, start-up load and
// validation, the follow-up queue (validation, refresh, `03` and V11 writes, token cleanup), held
// service units, reconciliation by postimage, disconnect, leasing, the hourly and report_rejected
// validations, the expiry cutoff, the margin refresh, store-unavailable, audit, scope
// registration, health and the API-005 report. No member is partial any more (333.41).
//
// Erasure (333.43, 333.48): every token, code and secret the service holds lives in SecretBytes.
// Request bodies and headers are wiped after each exchange (send), and reply bodies and headers on
// every exit (ReplyWipe); replies are read only through wire::Text. The production HttpPort
// adapter's own buffers are #1118 (333.53).
#include "twitch/wire.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <limits>
#include <map>
#include <sodium.h>
#include <subathon/server/twitch_authorization_records.hpp>
#include <utility>

namespace subathon::server::twitch {
namespace {
constexpr std::string_view token_url = "https://id.twitch.tv/oauth2/token";
constexpr std::string_view validate_url = "https://id.twitch.tv/oauth2/validate";
constexpr std::string_view revoke_url = "https://id.twitch.tv/oauth2/revoke";
constexpr std::string_view authorize_url = "https://id.twitch.tv/oauth2/authorize";
constexpr std::size_t credential_bound = 256, token_bound = 4096;
constexpr std::uint64_t attempt_ttl_ms = 600000;
constexpr std::uint64_t hourly_ms = 3600000; // D3: validate hourly
constexpr std::uint64_t margin_ms = 300000;  // §5: a refresh starts this close to the expiry
constexpr std::uint64_t last_generation = std::numeric_limits<std::uint64_t>::max();
// The only members read from token replies (§4 Probe step 1, §6, §7 step 12).
constexpr std::array<std::string_view, 1> token_fields{"access_token"};
constexpr std::array<std::string_view, 2> pair_fields{"access_token", "refresh_token"};

std::size_t index_of(GrantRole role) { return role == GrantRole::bot ? 1 : 0; }
Slot slot_of(GrantRole role) { return role == GrantRole::bot ? Slot::bot : Slot::broadcaster; }
constexpr std::array<GrantRole, 2> roles{GrantRole::broadcaster, GrantRole::bot};

std::span<const unsigned char> bytes_of(std::string_view text) {
    return {reinterpret_cast<const unsigned char *>(text.data()), text.size()};
}
// Equality of secret bytes in constant time for equal lengths (C333I3-4).
bool same_secret(std::span<const unsigned char> a, std::span<const unsigned char> b) {
    return a.size() == b.size() && (a.empty() || sodium_memcmp(a.data(), b.data(), a.size()) == 0);
}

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

using Reply = std::variant<HttpResponse, TransportFailure>;
// Wipes a reply's body and header values when it goes out of scope.
class ReplyWipe final {
  public:
    explicit ReplyWipe(Reply &reply) : reply_(reply) {}
    ReplyWipe(const ReplyWipe &) = delete;
    ReplyWipe &operator=(const ReplyWipe &) = delete;
    ~ReplyWipe() {
        if (auto *response = std::get_if<HttpResponse>(&reply_)) {
            wire::wipe(response->body);
            for (auto &[name, value] : response->headers)
                wire::wipe(value);
        }
    }

  private:
    Reply &reply_;
};

struct FormField {
    std::string_view name;
    std::span<const unsigned char> value;
};
// A form POST. The body is reserved once, so no secret is left behind in a reallocated buffer.
HttpRequest form_post(std::string_view url, std::initializer_list<FormField> fields) {
    HttpRequest request;
    request.method = "POST";
    request.url = url;
    request.headers = {{"Content-Type", "application/x-www-form-urlencoded"}};
    std::size_t size = 0;
    for (const auto &field : fields)
        size += field.name.size() + 2 + 3 * field.value.size();
    request.form_body.reserve(size);
    for (const auto &field : fields) {
        if (!request.form_body.empty())
            request.form_body += '&';
        request.form_body += field.name;
        request.form_body += '=';
        wire::append_encoded(request.form_body, field.value);
    }
    return request;
}
// The D3 validate request; the token is copied once, into its reserved header.
HttpRequest validate_request(std::span<const unsigned char> token) {
    HttpRequest request;
    request.method = "GET";
    request.url = validate_url;
    request.headers.emplace_back("Authorization", std::string{});
    auto &header = request.headers.back().second;
    header.reserve(6 + token.size());
    header += "OAuth ";
    header.append(reinterpret_cast<const char *>(token.data()), token.size());
    return request;
}

// An exchange or refresh reply's token pair, each admitted as a String of 1-4096 bytes; the body
// is wiped here.
struct TokenPair {
    std::optional<SecretBytes> access, refresh;
};
TokenPair read_pair(HttpResponse &response) {
    TokenPair out;
    if (response.status == 200)
        if (const auto document = wire::read_object(response.body, pair_fields)) {
            const auto take = [&](std::string_view name) -> std::optional<SecretBytes> {
                const auto *value = document->one(name);
                if (!value || value->kind != wire::JsonValue::Kind::string || value->text.empty() ||
                    value->text.size() > token_bound)
                    return std::nullopt;
                return SecretBytes::copy_of(bytes_of(value->text.view()));
            };
            out.access = take("access_token");
            out.refresh = take("refresh_token");
        }
    wire::wipe(response.body);
    return out;
}

// A grant record carrying `from`'s identity (client, user, login) without tokens or scopes.
GrantRecord identity(const GrantRecord &from, GrantRecordState state, RecordReason reason,
                     std::uint64_t generation) {
    GrantRecord out;
    out.role = from.role;
    out.state = state;
    out.reason = reason;
    out.generation = generation;
    out.client_id = from.client_id;
    out.user_id = from.user_id;
    out.login = from.login;
    return out;
}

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

    // Storage view. `loaded` is false until a load of every slot succeeds; `unread` holds the slots
    // whose reconcile reload failed, retried by maintain() (R333I4-2); store-unavailable lasts
    // until restart (state §3).
    bool loaded = false;
    std::vector<Slot> unread;
    bool store_unavailable = false;
    // unknown until a clean committed load has read the application slot (C333-UNLOADED).
    ApplicationState application = ApplicationState::unknown;
    std::string client_id;
    SecretBytes client_secret;
    std::optional<SecretBytes> application_bytes; // the slot's exact stored bytes (unit guards)

    // A token obtained but not installed, revoked only after a clean load shows that no stored
    // record holds it (§3 "Token cleanup").
    struct Cleanup {
        std::string client_id;
        SecretBytes token;
    };
    // A service unit on one grant slot (§3): a queued write (V11, `03`) or a refresh result. It
    // is held after not_started or rolled_back and re-staged on each maintain turn.
    struct Unit {
        Unit(SecretBytes guard_bytes, SecretBytes write_bytes, std::optional<Cleanup> drop = {},
             bool retry_on_commit = false)
            : guard(std::move(guard_bytes)), write(std::move(write_bytes)),
              on_drop(std::move(drop)), retry(retry_on_commit) {}
        SecretBytes guard, write;
        std::optional<Cleanup> on_drop; // a new token, cleaned up when the candidate is dropped
        bool held = false;
        bool retry = false; // a not_sent clear: its commit queues the refresh again (I333-RETRY)
        // A new token cleaned up once this unit commits, or when it is dropped as stale; a held
        // unit carries it, so the cleanup never runs before the record that replaces it (V333I4-2).
        std::optional<Cleanup> on_commit;
        // A refresh result's confirmed expiry (§1 step 5) and the elapsed time of that validation
        // request (R333I5-4), installed with the record.
        std::optional<std::uint64_t> expires, validated_at;
    };
    // The role's queued follow-up flow (§5 l.209): at most one per role, coalesced.
    // validate: a start-up validation (or its retry); report: a counted report_rejected (§5).
    enum class Next : std::uint8_t { none, validate, report, refresh };
    // Which §5 table column a validation's result follows.
    enum class Check : std::uint8_t { startup, hourly, report };
    struct Grant {
        GrantState state = GrantState::absent;
        std::optional<ReauthorizationReason> reason;
        std::optional<std::string> user_id, login;
        ScopeSet granted;
        std::uint64_t generation = 0;
        bool unreadable = false;           // C333-UNREAD: a slot #270 or TWA1 could not read
        std::optional<SecretBytes> stored; // the slot's exact bytes (nullopt: missing)
        Next next = Next::none;
        std::optional<Unit> unit;
        // The confirmed expiry of g from this process's last valid validation (§2 item 3; the
        // stored expires_utc_ms is never read for leasing, C333-EXP), and the elapsed time of the
        // last validation request (333.53 I5b).
        std::optional<std::uint64_t> expiry, validated_at;
        bool cut_off = false; // ended by the expiry cutoff; recovery waits for a known clock
    };
    std::array<Grant, 2> grants{};
    // §2: the highest ended generation per role, kept for the process lifetime (0: none), and
    // the generations whose refresh this process sent without proof of not_sent (§6 no resend).
    std::array<std::uint64_t, 2> ended_at{};
    std::array<std::vector<std::uint64_t>, 2> refreshed{};
    std::deque<Cleanup> cleanups;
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
        bool console = false; // #977: begun under the console authority, not `binding`
        // Step 7 and #1657: an unknown elapsed time expires the attempt.
        [[nodiscard]] bool expired(std::optional<std::uint64_t> now) const {
            return !now || !started_ms || *now < *started_ms ||
                   *now - *started_ms >= attempt_ttl_ms;
        }
    };
    std::array<std::optional<Attempt>, 2> attempts{};
    // #977 (state §3 "Console authority"): set for the length of a console overload's call, which
    // runs the session overload with the invocation's entitlement in place of the binding.
    bool console_call = false;
    // #963 C2 (management-audit §4 "Authorization builds the context"): the context of a
    // management unit: the session's UnitAuthority, or a ConsoleUnit for a console caller, with
    // the recorded intent of a link (absent otherwise).
    static ManagementContext management_context(const SessionBinding &b, Operation op,
                                                std::optional<GrantRole> role, bool fresh,
                                                bool console,
                                                std::optional<AuthorizationIntent> intent = {}) {
        if (console)
            return {ConsoleUnit{op, role}, intent};
        return {UnitAuthority{b, op, role, fresh}, intent};
    }

    Grant &grant(GrantRole role) { return grants[index_of(role)]; }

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
    // #963 C2: every management unit (setup and change, link or replace, disconnect) stages
    // through this call, never stage().
    StageOutcome stage_management(std::span<const SlotGuard> guards,
                                  std::span<const SlotWrite> writes,
                                  const ManagementContext &context) {
        try {
            return store.stage_management(guards, writes, context);
        } catch (...) {
            return {StageResult::writer_terminal, std::nullopt};
        }
    }

    // --- grant state ---------------------------------------------------------------------------

    // §2: every exit from leasable emits ended(g), once; the role becomes uncertain.
    void leave(GrantRole role) {
        auto &g = grant(role);
        if (g.state != GrantState::healthy && g.state != GrantState::unverified)
            return;
        g.state = GrantState::uncertain;
        auto &mark = ended_at[index_of(role)];
        mark = std::max(mark, g.generation);
        observer.ended(role, g.generation);
    }
    [[nodiscard]] bool held() const {
        return std::ranges::any_of(grants, [](const Grant &g) { return g.unit && g.unit->held; });
    }
    // Every slot read cleanly and the store available.
    [[nodiscard]] bool settled() const { return loaded && unread.empty() && !store_unavailable; }
    // Single-flow admission (state §4): calls are synchronous, so no other flow is in flight; a
    // held service unit, a slot not read cleanly or store-unavailable refuse.
    [[nodiscard]] bool admitted() const { return settled() && !held(); }
    // §2 leasable at the current generation: healthy or unverified, not ended, the current UTC
    // known and before the confirmed expiry, and the store available. Scopes are checked per lease.
    // One clock observation shared by every check of one decision (333.56 condition 1): per role
    // per maintain() turn (cutoff, leasable, margin_due, hourly_due) and per lease call. The
    // scheduling and lease predicates take it as a parameter and never read the clock themselves.
    struct Now {
        std::optional<std::uint64_t> utc, elapsed;
    };
    [[nodiscard]] Now observe_clock() { return {clock.utc_ms(), clock.elapsed_ms()}; }
    // §2 leasable at the current generation for the observed UTC `now`.
    [[nodiscard]] bool leasable(GrantRole role, std::optional<std::uint64_t> now) const {
        const auto &g = grants[index_of(role)];
        if (store_unavailable ||
            (g.state != GrantState::healthy && g.state != GrantState::unverified) ||
            g.generation <= ended_at[index_of(role)] || !g.expiry)
            return false;
        return now && *now < *g.expiry;
    }
    // A lease call's answer (lease_current, acquire_user_token) from one UTC observation, used
    // for both the cutoff and the decision (V333I5-4): an observed cutoff ends g at once and is
    // final for g (V333I5-2). A false answer comes with a recorded end only when the refusal is
    // caused by a cutoff; a stale g or missing scopes refuse without ending g (V333I5-7).
    bool observe(GrantRole role) {
        const auto now = clock.utc_ms();
        end_if_cut_off(role, now);
        return leasable(role, now);
    }
    // Records a valid validation of g: its confirmed expiry.
    void confirmed(GrantRole role, std::uint64_t expires_utc_ms) {
        grant(role).expiry = expires_utc_ms;
    }
    [[nodiscard]] bool sent(GrantRole role, std::uint64_t generation) const {
        return std::ranges::find(refreshed[index_of(role)], generation) !=
               refreshed[index_of(role)].end();
    }

    // State §3 store-unavailable: every leasable role ends and is uncertain; attempts, queued
    // flows, held units and tokens awaiting cleanup are dropped (erased, never revoked).
    void enter_store_unavailable() {
        store_unavailable = true;
        for (const auto role : roles) {
            leave(role);
            grant(role).next = Next::none;
            grant(role).unit.reset();
        }
        attempts = {};
        cleanups.clear();
    }

    void classify_application(const SlotValue &value) {
        application = ApplicationState::absent;
        client_id.clear();
        client_secret = SecretBytes{};
        application_bytes.reset();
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
        application_bytes = SecretBytes::copy_of(bytes->bytes());
    }

    // The `03`{reason} at g + 1 write of the role's stored record, guarded by its exact bytes;
    // nullopt at the generation ceiling or for a record that cannot be rewritten.
    std::optional<Unit> reauthorization(GrantRole role, RecordReason reason) {
        auto &g = grant(role);
        if (!g.stored || g.generation == last_generation)
            return std::nullopt;
        const auto decoded = decode_record(slot_of(role), g.stored->bytes());
        const auto *from = std::get_if<GrantRecord>(&decoded);
        if (!from)
            return std::nullopt;
        auto write = encode_record(identity(*from, GrantRecordState::reauthorization_required,
                                            reason, g.generation + 1));
        if (write.bytes().empty())
            return std::nullopt;
        return Unit{SecretBytes::copy_of(g.stored->bytes()), std::move(write), std::nullopt};
    }
    // §3 reconciliation for an ended `02`: `03`{refresh_uncertain} at g + 1 if this process sent
    // its refresh, otherwise a refresh for g + 1. A `02` that has not ended keeps its state.
    void recover(GrantRole role) {
        auto &g = grant(role);
        if (!g.stored || g.generation > ended_at[index_of(role)])
            return;
        if (!sent(role, g.generation))
            g.next = Next::refresh;
        else if (auto unit = reauthorization(role, RecordReason::refresh_uncertain))
            g.unit = std::move(unit);
    }

    // Classifies a loaded grant slot (state §5 at start-up, §3 postimages after `stale`) and
    // queues its follow-up: a `02` is validated, or recovered at or below the ended watermark;
    // a `04` gets its V11 rewrite (C333-V11Q).
    void adopt(GrantRole role, const SlotValue &value) {
        leave(role);
        auto &g = grant(role);
        g = Grant{};
        if (std::holds_alternative<SlotUnreadable>(value)) {
            g.state = GrantState::uncertain;
            g.unreadable = true;
            return;
        }
        const auto *bytes = std::get_if<SecretBytes>(&value);
        if (!bytes)
            return; // missing: absent
        auto decoded = decode_record(slot_of(role), bytes->bytes());
        const auto *record = std::get_if<GrantRecord>(&decoded);
        if (!record) {
            g.state = GrantState::uncertain; // C333-UNREAD (1)
            g.unreadable = true;
            return;
        }
        g.stored = SecretBytes::copy_of(bytes->bytes());
        g.generation = record->generation;
        if (!record->user_id.empty())
            g.user_id = record->user_id;
        if (!record->login.empty())
            g.login = record->login;
        switch (record->state) {
        case GrantRecordState::absent:
            break;
        case GrantRecordState::reauthorization_required:
            g.state = GrantState::reauthorization_required;
            g.reason = reason_of(record->reason);
            break;
        case GrantRecordState::refresh_in_flight: // never sent (records V10/V11)
            g.state = GrantState::uncertain;
            g.unit = reauthorization(role, RecordReason::refresh_uncertain);
            break;
        case GrantRecordState::active:
            // C333-CID: classification only, no rewrite, no provider request.
            if (application == ApplicationState::validated && record->client_id != client_id) {
                g.state = GrantState::reauthorization_required;
                g.reason = ReauthorizationReason::application_changed;
                break;
            }
            g.state = GrantState::uncertain;
            g.granted = record->scopes;
            if (g.generation > ended_at[index_of(role)])
                g.next = Next::validate;
            else
                recover(role);
            break;
        }
    }

    // Applies a committed write of the role's slot. A newer generation, or any non-`02` record,
    // ends g first; a `02` at a newer generation is healthy, and one at an ended g (a not_sent
    // clear) stays uncertain. A queued follow-up belongs to the generation it was queued for, so a
    // newer generation drops it (R333I4-1); a queued unit keeps its guard and goes stale.
    void install(GrantRole role, SecretBytes bytes) {
        auto &g = grant(role);
        auto decoded = decode_record(slot_of(role), bytes.bytes());
        const auto *record = std::get_if<GrantRecord>(&decoded);
        if (!record)
            return;
        const bool newer = record->generation > g.generation;
        if (newer || record->state != GrantRecordState::active)
            leave(role);
        if (newer) {
            g.next = Next::none;
            g.expiry.reset();
            g.validated_at.reset();
        }
        g.generation = record->generation;
        g.user_id = record->user_id.empty() ? std::nullopt : std::optional(record->user_id);
        g.login = record->login.empty() ? std::nullopt : std::optional(record->login);
        g.reason = reason_of(record->reason);
        g.unreadable = false;
        switch (record->state) {
        case GrantRecordState::absent:
            g.state = GrantState::absent;
            g.granted = {};
            break;
        case GrantRecordState::reauthorization_required:
            g.state = GrantState::reauthorization_required;
            g.granted = {};
            break;
        case GrantRecordState::active:
            g.granted = record->scopes;
            if (newer)
                g.state = GrantState::healthy;
            else if (g.generation <= ended_at[index_of(role)])
                g.state = GrantState::uncertain;
            break;
        case GrantRecordState::refresh_in_flight:
            break;
        }
        g.stored = std::move(bytes);
    }

    // The start-up load (state §5). load_failed leaves every role uncertain and is retried by
    // maintain(); writer_unavailable and writer_terminal mean store-unavailable.
    void load_all() {
        constexpr std::array<Slot, 3> slots{Slot::application, Slot::broadcaster, Slot::bot};
        auto result = load(slots);
        if (const auto *failure = std::get_if<LoadFailure>(&result)) {
            // A slot that was not read is never shown as absent (R333I3-1); leasable roles end
            // first (R333I3-7).
            if (*failure != LoadFailure::load_failed)
                enter_store_unavailable();
            for (const auto role : roles) {
                leave(role);
                grant(role).state = GrantState::uncertain;
            }
            return;
        }
        auto &loaded_slots = std::get<std::vector<LoadedSlot>>(result);
        for (const auto &slot : loaded_slots)
            if (slot.slot == Slot::application)
                classify_application(slot.value);
        for (const auto &slot : loaded_slots)
            if (slot.slot != Slot::application)
                adopt(slot.slot == Slot::bot ? GrantRole::bot : GrantRole::broadcaster, slot.value);
        loaded = true;
    }

    // §3 reconciliation after `stale`: reload the guarded slots and classify each postimage. A
    // leasable grant whose bytes did not change is not affected. load_failed leaves the affected
    // roles uncertain (ended if leasable, R333I3-7), and maintain() retries those slots only
    // (R333I4-2), so a role outside the unit is not touched.
    void reconcile(std::span<const Slot> slots) {
        auto result = load(slots);
        if (const auto *failure = std::get_if<LoadFailure>(&result)) {
            for (const auto slot : slots) {
                if (slot == Slot::application) {
                    application = ApplicationState::unknown; // C333-UNLOADED
                    continue;
                }
                const auto role = slot == Slot::bot ? GrantRole::bot : GrantRole::broadcaster;
                leave(role);
                grant(role) = Grant{};
                grant(role).state = GrantState::uncertain;
            }
            for (const auto slot : slots)
                if (std::ranges::find(unread, slot) == unread.end())
                    unread.push_back(slot);
            if (*failure != LoadFailure::load_failed)
                enter_store_unavailable();
            return;
        }
        for (const auto &slot : std::get<std::vector<LoadedSlot>>(result)) {
            if (slot.slot == Slot::application) {
                classify_application(slot.value);
                continue;
            }
            const auto role = slot.slot == Slot::bot ? GrantRole::bot : GrantRole::broadcaster;
            const auto &g = grant(role);
            const auto *bytes = std::get_if<SecretBytes>(&slot.value);
            if ((g.state == GrantState::healthy || g.state == GrantState::unverified) && bytes &&
                g.stored && same_secret(g.stored->bytes(), bytes->bytes()))
                continue;
            adopt(role, slot.value);
        }
    }
    void reconcile(GrantRole role) {
        const std::array<Slot, 1> slots{slot_of(role)};
        reconcile(slots);
    }

    [[nodiscard]] ScopeSet registered_scopes(GrantRole role) const {
        ScopeSet out;
        for (const auto &[consumer, scopes] : registered[index_of(role)])
            out.values.insert(out.values.end(), scopes.values.begin(), scopes.values.end());
        return normalized(std::move(out));
    }

    // --- provider requests ----------------------------------------------------------------------

    // One exchange; the request's form body and header values are wiped when it returns.
    Reply send(HttpRequest &request) {
        struct Wipe {
            HttpRequest &request;
            ~Wipe() {
                wire::wipe(request.form_body);
                for (auto &[name, value] : request.headers)
                    wire::wipe(value);
            }
        } wipe{request};
        return http.exchange(request);
    }
    wire::Validation validate(std::span<const unsigned char> token,
                              const wire::Expectation &expected) {
        auto request = validate_request(token);
        auto reply = send(request);
        ReplyWipe wipe(reply);
        return wire::classify(reply, expected, clock.utc_ms());
    }
    // §1 for a stored grant: the application's client, the stored user and the exact scopes.
    [[nodiscard]] wire::Expectation expectation(const GrantRecord &record) const {
        wire::Expectation out;
        out.client_id = client_id;
        out.identity = wire::Expectation::Identity::stored;
        out.stored_user_id = record.user_id;
        out.scopes = record.scopes;
        return out;
    }
    // D5 revoke; 200 confirmed, 400 token_invalid, 404 client_unknown, otherwise unconfirmed.
    RevokeResult revoke(std::string_view client, std::span<const unsigned char> token) {
        auto request = form_post(revoke_url, {{"client_id", bytes_of(client)}, {"token", token}});
        auto reply = send(request);
        ReplyWipe wipe(reply);
        const auto *response = std::get_if<HttpResponse>(&reply);
        if (!response)
            return RevokeResult::unconfirmed;
        switch (response->status) {
        case 200:
            return RevokeResult::confirmed;
        case 400:
            return RevokeResult::token_invalid;
        case 404:
            return RevokeResult::client_unknown;
        default:
            return RevokeResult::unconfirmed;
        }
    }
    void clean_up(std::optional<Cleanup> item) {
        if (item && !store_unavailable)
            cleanups.push_back(std::move(*item));
    }

    // --- follow-up flows (maintain) ---------------------------------------------------------

    // One service unit (no authority) on the role's slot (§3 "Service units"): committed installs
    // the write; not_started or rolled_back holds it, the role uncertain and ended if leasable;
    // stale drops it, cleans up its new token and reconciles; writer_unavailable and
    // writer_terminal mean store-unavailable. An empty encoding is never staged (R333I1-2).
    void run_unit(GrantRole role, Unit unit) {
        if (unit.write.bytes().empty()) {
            leave(role);
            return;
        }
        const std::array<SlotGuard, 1> guards{SlotGuard{slot_of(role), unit.guard.bytes()}};
        const std::array<SlotWrite, 1> writes{SlotWrite{slot_of(role), unit.write.bytes()}};
        switch (stage(guards, writes, std::nullopt).result) {
        case StageResult::committed:
            install(role, std::move(unit.write));
            if (unit.expires) {
                confirmed(role, *unit.expires);
                grant(role).validated_at = unit.validated_at;
            }
            clean_up(std::move(unit.on_commit));
            // I333-RETRY (advisor 333.50): a not_sent clear that commits and leaves the role
            // uncertain queues the refresh again for a later turn, as §5 retries `unavailable`
            // and §6 step 1 its marker. Decided from this unit's result only: a held, stale or
            // terminal clear (store-unavailable wins) queues nothing.
            if (unit.retry && grant(role).state == GrantState::uncertain)
                grant(role).next = Next::refresh;
            return;
        case StageResult::not_started:
        case StageResult::rolled_back:
            leave(role);
            unit.held = true;
            grant(role).unit = std::move(unit);
            return;
        case StageResult::stale:
            clean_up(std::move(unit.on_drop));
            clean_up(std::move(unit.on_commit));
            reconcile(role);
            return;
        case StageResult::denied:
            return; // a service unit has no authority check
        case StageResult::writer_unavailable:
        case StageResult::writer_terminal:
            enter_store_unavailable();
            return;
        }
    }

    // Validation of a stored `02` (state §5), by its table column:
    // - start-up: valid → healthy; invalid → a refresh (401 trigger); mismatch → `03`{rejected}
    //   at g + 1; unavailable → uncertain, retried on the next turn;
    // - hourly: valid → healthy; invalid → ended, uncertain, refresh; mismatch → ended,
    //   `03`{rejected} at g + 1, then the old token's revoke (cleanup); unavailable → unverified;
    // - report: as hourly, but valid leaves the grant unchanged and unavailable ends g and
    //   refreshes.
    void validate_flow(GrantRole role, Check check) {
        auto &g = grant(role);
        g.next = Next::none;
        const auto decoded = decode_record(slot_of(role), g.stored->bytes());
        const auto *record = std::get_if<GrantRecord>(&decoded);
        if (!record)
            return;
        g.validated_at = clock.elapsed_ms();
        const auto checked = validate(record->access_token.bytes(), expectation(*record));
        const bool leased = check != Check::startup;
        switch (checked.kind) {
        case wire::Validation::Kind::valid:
            if (check == Check::report)
                return; // unchanged
            confirmed(role, checked.expires_utc_ms);
            if (g.generation > ended_at[index_of(role)])
                g.state = GrantState::healthy;
            return;
        case wire::Validation::Kind::invalid:
            if (leased)
                leave(role);
            g.next = Next::refresh;
            return;
        case wire::Validation::Kind::mismatch:
            if (leased)
                leave(role);
            g.unit = reauthorization(role, RecordReason::rejected);
            if (leased && g.unit) // the old token's revoke follows the `03` commit (cleanup)
                g.unit->on_commit = Cleanup{record->client_id,
                                            SecretBytes::copy_of(record->access_token.bytes())};
            return;
        case wire::Validation::Kind::unavailable:
            if (check == Check::startup) {
                g.next = Next::validate;
            } else if (check == Check::hourly) {
                if (g.state == GrantState::healthy)
                    g.state = GrantState::unverified; // leasable until the confirmed expiry
            } else {
                leave(role);
                g.next = Next::refresh;
            }
            return;
        }
    }
    // Ends a healthy or unverified g whose confirmed expiry the known UTC has reached, or whose
    // UTC is unknown. Also run when a caller observes g (lease_current, acquire_user_token), so an
    // observed cutoff is final for g even if the UTC returns before the next turn (V333I5-2).
    void end_if_cut_off(GrantRole role, std::optional<std::uint64_t> now) {
        auto &g = grant(role);
        if ((g.state == GrantState::healthy || g.state == GrantState::unverified) &&
            (!now || !g.expiry || *now >= *g.expiry)) {
            leave(role);
            g.cut_off = true;
            g.next = Next::none;
        }
    }
    // §2 expiry cutoff (333.53 I5c): a healthy or unverified g ends when the known UTC reaches
    // its confirmed expiry or the UTC becomes unknown; the role is uncertain. Once the UTC is
    // known, the §3 recovery for an ended `02` applies (a refresh for g + 1). A flow queued for g (a
    // marker retry, a report) ends with g and is not run (V333I5-1); recovery replaces it.
    void cutoff(GrantRole role, std::optional<std::uint64_t> now) {
        auto &g = grant(role);
        end_if_cut_off(role, now);
        if (g.cut_off && now && g.state == GrantState::uncertain && g.next == Next::none &&
            !g.unit) {
            g.cut_off = false;
            recover(role);
        }
    }
    // §5: a margin refresh is due once the confirmed expiry is within margin_ms of the known UTC;
    // g stays leasable until the refresh result commits.
    [[nodiscard]] bool margin_due(const Grant &g, std::optional<std::uint64_t> now) const {
        return now && g.expiry && *now < *g.expiry && *g.expiry - *now <= margin_ms;
    }
    // 333.53 I5b: an hourly validation is due one hour of elapsed time after the last validation
    // request, or at once when either elapsed time is unknown (fail closed).
    [[nodiscard]] bool hourly_due(const Grant &g, std::optional<std::uint64_t> now) const {
        return !now || !g.validated_at || *now < *g.validated_at ||
               *now - *g.validated_at >= hourly_ms;
    }

    // State §6: the `04` marker at g, guarded by the exact `02`; then one send of the refresh
    // token; then the result unit, guarded by the marker.
    void refresh_flow(GrantRole role) {
        auto &g = grant(role);
        g.next = Next::none;
        const auto decoded = decode_record(slot_of(role), g.stored->bytes());
        const auto *record = std::get_if<GrantRecord>(&decoded);
        if (!record || record->state != GrantRecordState::active ||
            record->generation == last_generation)
            return;
        if (sent(role, record->generation)) { // no resend (§6)
            if (auto unit = reauthorization(role, RecordReason::refresh_uncertain))
                run_unit(role, std::move(*unit));
            return;
        }
        auto marker = identity(*record, GrantRecordState::refresh_in_flight, RecordReason::none,
                               record->generation);
        marker.access_token = SecretBytes::copy_of(record->access_token.bytes());
        marker.refresh_token = SecretBytes::copy_of(record->refresh_token.bytes());
        marker.expires_utc_ms = record->expires_utc_ms; // C333-EXP: unchanged
        marker.scopes = record->scopes;
        auto marker_bytes = encode_record(marker);
        if (marker_bytes.bytes().empty())
            return;
        auto original = SecretBytes::copy_of(g.stored->bytes());
        const std::array<SlotGuard, 1> guards{SlotGuard{slot_of(role), original.bytes()}};
        const std::array<SlotWrite, 1> writes{SlotWrite{slot_of(role), marker_bytes.bytes()}};
        switch (stage(guards, writes, std::nullopt).result) {
        case StageResult::committed:
            break;
        case StageResult::not_started:
        case StageResult::rolled_back:
            g.next = Next::refresh; // g unchanged; retried (§6 step 1)
            return;
        case StageResult::stale:
            reconcile(role);
            return;
        case StageResult::denied:
            return;
        case StageResult::writer_unavailable:
        case StageResult::writer_terminal:
            enter_store_unavailable();
            return;
        }
        g.stored = SecretBytes::copy_of(marker_bytes.bytes());

        auto request = form_post(token_url, {{"client_id", bytes_of(client_id)},
                                             {"client_secret", client_secret.bytes()},
                                             {"grant_type", bytes_of("refresh_token")},
                                             {"refresh_token", record->refresh_token.bytes()}});
        auto reply = send(request);
        ReplyWipe wipe(reply);
        const auto *failure = std::get_if<TransportFailure>(&reply);
        if (failure && *failure == TransportFailure::not_sent) { // clear: `02` at g
            run_unit(role,
                     Unit{std::move(marker_bytes), std::move(original), std::nullopt, true});
            return;
        }
        refreshed[index_of(role)].push_back(record->generation);
        auto *response = std::get_if<HttpResponse>(&reply);
        auto reason = RecordReason::refresh_uncertain; // 333.5: any other result
        std::optional<Cleanup> fresh;
        if (response && response->status == 401) {
            reason = RecordReason::rejected;
        } else if (response && response->status == 200) {
            auto pair = read_pair(*response);
            if (pair.access && pair.refresh) {
                const auto requested = clock.elapsed_ms(); // the hourly timer's start (I5b)
                const auto checked = validate(pair.access->bytes(), expectation(*record));
                fresh = Cleanup{record->client_id, SecretBytes::copy_of(pair.access->bytes())};
                if (checked.kind == wire::Validation::Kind::valid) {
                    auto next = identity(*record, GrantRecordState::active, RecordReason::none,
                                         record->generation + 1);
                    next.access_token = std::move(*pair.access);
                    next.refresh_token = std::move(*pair.refresh);
                    next.expires_utc_ms = checked.expires_utc_ms; // C333-EXP
                    next.scopes = record->scopes;
                    Unit unit{std::move(marker_bytes), encode_record(next), std::move(fresh)};
                    unit.expires = checked.expires_utc_ms;
                    unit.validated_at = requested;
                    run_unit(role, std::move(unit));
                    return;
                }
            }
        }
        // §6 "then cleanup": the new token is cleaned up once the `03` unit commits.
        if (auto unit = reauthorization(role, reason)) {
            unit->on_commit = std::move(fresh);
            run_unit(role, std::move(*unit));
        } else {
            clean_up(std::move(fresh));
        }
    }

    // One queued token cleanup (§3): a clean load of both grant slots, then a revoke unless a
    // stored record holds the token. Any failed or unreadable load erases it without a revoke.
    void cleanup_flow() {
        if (cleanups.empty())
            return;
        auto item = std::move(cleanups.front());
        cleanups.pop_front();
        constexpr std::array<Slot, 2> slots{Slot::broadcaster, Slot::bot};
        auto result = load(slots);
        if (const auto *failure = std::get_if<LoadFailure>(&result)) {
            if (*failure != LoadFailure::load_failed)
                enter_store_unavailable();
            return;
        }
        for (const auto &slot : std::get<std::vector<LoadedSlot>>(result)) {
            if (std::holds_alternative<SlotMissing>(slot.value))
                continue;
            const auto *bytes = std::get_if<SecretBytes>(&slot.value);
            if (!bytes)
                return;
            const auto decoded = decode_record(slot.slot, bytes->bytes());
            const auto *record = std::get_if<GrantRecord>(&decoded);
            if (!record || same_secret(record->access_token.bytes(), item.token.bytes()) ||
                same_secret(record->refresh_token.bytes(), item.token.bytes()))
                return;
        }
        revoke(item.client_id, item.token.bytes());
    }

    // One maintain turn for the role: its held or queued unit, else its queued flow.
    void turn(GrantRole role, const Now &now) {
        auto &g = grant(role);
        if (g.unit) {
            auto unit = std::move(*g.unit);
            g.unit.reset();
            run_unit(role, std::move(unit));
        } else if (g.next == Next::validate && g.stored) {
            validate_flow(role, Check::startup);
        } else if (g.next == Next::report && g.stored) {
            validate_flow(role, Check::report); // the earliest turn (333.53 I5a)
        } else if (g.next == Next::refresh && g.stored) {
            refresh_flow(role);
        } else if (leasable(role, now.utc) && margin_due(g, now.utc)) {
            // §5 l.208 is unconditional: a due margin refresh is never displaced by an hourly
            // check (R333I5-1); the refresh validates the new token anyway.
            refresh_flow(role);
        } else if (leasable(role, now.utc) && hourly_due(g, now.elapsed)) {
            validate_flow(role, Check::hourly);
        }
    }

    // State §4 Probe with the submitted pair; nullopt when the pair is confirmed.
    // Erasure (V333I3-1, V333I3-3): every buffer that holds the secret or the token belongs to a
    // request or reply and is wiped on every exit, including exceptions. Each reply is
    // direct-initialized from exchange(), so no moved-from temporary is left behind, and each
    // WipeOnExit or ReplyWipe is declared after the object it wipes, so it is destroyed first; a
    // ReplyWipe also wipes the reply's header values (333.53 I5d). The token is copied once,
    // straight into the validate request's own header string.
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
            ReplyWipe reply_wipe(reply); // body and header values (333.53 I5d)
            wire::wipe(request.form_body);
            auto *response = std::get_if<HttpResponse>(&reply);
            if (!response)
                return Refusal::transport;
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
        // The validate reply may echo the token in its body or a header (333.53 I5d).
        ReplyWipe checked_wipe(checked);
        for (auto &[name, value] : validate.headers)
            wire::wipe(value);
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
    if (!s.console_call &&
        !s.authority.current(binding, Operation::configure_application, std::nullopt, true))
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
        same = s.client_id == client_id && same_secret(s.client_secret.bytes(), secret);
        if (same)
            break;
        // A credential change (state §4, 333.22): admission first (R333I3-6), then the slots it
        // guards must be readable (C333-UNREAD (3)) and every write below the ceiling.
        if (!s.admitted())
            return Refusal::store_failed;
        for (const auto &g : s.grants) {
            if (g.unreadable)
                return Refusal::credential_unreadable;
            if (g.stored && g.state != GrantState::absent && g.generation == last_generation)
                return Refusal::store_failed;
        }
        break;
    }
    if (!s.admitted())
        return Refusal::store_failed;
    if (const auto refused = s.probe(client_id, secret))
        return *refused;
    if (same)
        return guidance(context); // the stored pair: nothing written, nothing audited (§4)

    ApplicationRecord record{std::string(client_id), SecretBytes::copy_of(secret)};
    auto encoded = encode_record(record);
    if (encoded.bytes().empty())
        return Refusal::invalid_input; // never stage an empty encoding (R333I1-2)
    // First setup guards the application slot as missing. A change guards it and both grant
    // slots at their exact bytes, ends each leasable grant after the probe (§4 step 1) and
    // writes every `02`, `03` or `04` as `03`{application_changed} at g + 1 (step 2).
    const bool change = s.application == ApplicationState::validated;
    std::vector<SlotGuard> guards{
        {Slot::application,
         change ? std::optional(s.application_bytes->bytes()) : std::nullopt}};
    std::vector<SlotWrite> writes{{Slot::application, encoded.bytes()}};
    std::array<std::optional<SecretBytes>, 2> grant_writes;
    if (change) {
        // Every write is built before any grant ends, so a refusal here ends nothing (R333I4-4).
        for (const auto role : roles) {
            auto &g = s.grant(role);
            guards.push_back({slot_of(role), g.stored ? std::optional(g.stored->bytes())
                                                      : std::nullopt});
            if (!g.stored || g.state == GrantState::absent)
                continue;
            auto unit = s.reauthorization(role, RecordReason::application_changed);
            if (!unit)
                return Refusal::store_failed;
            grant_writes[index_of(role)] = std::move(unit->write);
            writes.push_back({slot_of(role), grant_writes[index_of(role)]->bytes()});
        }
        for (const auto role : roles)
            s.leave(role);
    }
    const auto outcome =
        s.stage_management(guards, writes,
                           State::management_context(binding, Operation::configure_application,
                                                     std::nullopt, true, s.console_call));
    switch (outcome.result) {
    case StageResult::committed:
        if (!s.console_call && !outcome.decision) { // C333-STAGE: a protocol-error completion
            s.enter_store_unavailable();
            return Refusal::store_failed;
        }
        s.application = ApplicationState::validated;
        s.client_id = record.client_id;
        s.client_secret = std::move(record.client_secret);
        s.application_bytes = std::move(encoded);
        for (const auto role : roles)
            if (auto &write = grant_writes[index_of(role)]) {
                // A queued V11 unit stays queued; its guard now fails and it reconciles (§4).
                s.install(role, std::move(*write));
            }
        s.audit.record({Operation::configure_application,
                        s.console_call ? std::string(console_principal_ref) : binding.account_ref,
                        s.console_call ? std::string(console_decision_ref)
                                       : outcome.decision->decision_ref,
                        std::nullopt, AuditOutcome::application_configured});
        return guidance(context);
    case StageResult::stale:
        if (change) {
            constexpr std::array<Slot, 3> slots{Slot::application, Slot::broadcaster, Slot::bot};
            s.reconcile(slots);
        } else {
            constexpr std::array<Slot, 1> slots{Slot::application};
            s.reconcile(slots);
        }
        return Refusal::store_failed;
    case StageResult::denied:
    case StageResult::not_started:
    case StageResult::rolled_back:
        for (const auto role : roles) // roles that ended on entry stay ended (§3)
            s.recover(role);
        return outcome.result == StageResult::denied ? Refusal::denied : Refusal::store_failed;
    case StageResult::writer_unavailable:
    case StageResult::writer_terminal:
        break;
    }
    s.enter_store_unavailable();
    return Refusal::store_failed;
}

Outcome<std::string> Authorization::begin_authorization(const SessionBinding &binding,
                                                        GrantRole role,
                                                        AuthorizationIntent intent,
                                                        const ConnectorSetupContext &context) {
    auto &s = *state_;
    if (!s.console_call && !s.authority.current(binding, Operation::link_grant, role, false))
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
    attempt.console = s.console_call;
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
    return complete(query, nullptr);
}
Outcome<GrantHealth> Authorization::complete_callback(const SessionBinding &caller,
                                                      const CallbackQuery &query) {
    return complete(query, &caller);
}
AttemptState Authorization::attempt(GrantRole role) const {
    const auto &attempt = state_->attempts[index_of(role)];
    if (!attempt || attempt->console)
        return AttemptState::none;
    return attempt->expired(state_->clock.elapsed_ms()) ? AttemptState::expired
                                                        : AttemptState::waiting;
}

Outcome<GrantHealth> Authorization::complete(const CallbackQuery &query,
                                             const SessionBinding *caller) {
    auto &s = *state_;
    // Steps 1-2: bounds, then shape (C333-EMPTY: empty values but `scope` are invalid_input).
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
        if (s.attempts[i] && same_secret(bytes_of(s.attempts[i]->state), bytes_of(state->view())))
            found = i;
    if (!found)
        return Refusal::unknown_state;
    // #1657: a caller completes only what exactly this session began.
    if (caller && (s.attempts[*found]->console || s.attempts[*found]->binding != *caller))
        return Refusal::unknown_state;
    // Step 5: busy admission; the attempt is not consumed.
    if (s.held())
        return Refusal::store_failed;
    // Step 6: consume the attempt (in memory only; the store is untouched).
    const auto role = *found == index_of(GrantRole::bot) ? GrantRole::bot : GrantRole::broadcaster;
    const auto other = role == GrantRole::bot ? GrantRole::broadcaster : GrantRole::bot;
    auto attempt = std::move(*s.attempts[*found]);
    s.attempts[*found].reset();
    // Step 7: TTL by elapsed time; an unknown elapsed time expires the attempt.
    if (attempt.expired(s.clock.elapsed_ms()))
        return Refusal::attempt_expired;
    // Step 8: a denial redirect or a missing code is not interpreted.
    const auto *code = wire::param(params, "code");
    if (wire::param(params, "error") || !code)
        return Refusal::authorization_not_completed;
    // Step 9: the recorded client is still the application's. An application not read yet is not
    // known to have changed (C333-UNLOADED, R333I4-5, 333.50).
    if (s.application == ApplicationState::unknown)
        return Refusal::store_failed;
    if (s.application != ApplicationState::validated || s.client_id != attempt.client_id)
        return Refusal::stale_application;
    // Step 10: the pre-check with the recorded binding; a recorded console authority passes (§7).
    if (!attempt.console &&
        !s.authority.current(attempt.binding, Operation::link_grant, role, false))
        return Refusal::denied;
    // C333-UNREAD (3): the unit's slots are read at admission, before the exchange; their exact
    // bytes are the step-16 guards, and their records serve steps 14 and 15.
    constexpr std::array<Slot, 3> slots{Slot::application, Slot::broadcaster, Slot::bot};
    auto loaded = s.load(slots);
    if (const auto *failure = std::get_if<LoadFailure>(&loaded)) {
        if (*failure != LoadFailure::load_failed)
            s.enter_store_unavailable();
        return Refusal::store_failed;
    }
    std::array<const SecretBytes *, 3> read{};
    std::array<std::optional<GrantRecord>, 2> records;
    std::optional<ApplicationRecord> application; // the record read here decides (V333I4-1)
    for (const auto &slot : std::get<std::vector<LoadedSlot>>(loaded)) {
        if (std::holds_alternative<SlotUnreadable>(slot.value))
            return Refusal::credential_unreadable;
        const auto *bytes = std::get_if<SecretBytes>(&slot.value);
        read[static_cast<std::size_t>(slot.slot)] = bytes;
        if (!bytes)
            continue;
        if (slot.slot == Slot::application) {
            auto decoded = decode_record(Slot::application, bytes->bytes());
            auto *record = std::get_if<ApplicationRecord>(&decoded);
            if (!record)
                return Refusal::credential_unreadable; // C333-UNREAD (1)
            application = std::move(*record);
            continue;
        }
        auto decoded = decode_record(slot.slot, bytes->bytes());
        auto *record = std::get_if<GrantRecord>(&decoded);
        if (!record)
            return Refusal::credential_unreadable; // C333-UNREAD (1)
        records[slot.slot == Slot::bot ? 1 : 0] = std::move(*record);
    }
    // Step 9 against the stored application: missing or another client is stale_application.
    if (!application || application->client_id != attempt.client_id)
        return Refusal::stale_application;
    const auto &target = records[index_of(role)];
    const auto &other_record = records[index_of(other)];
    const auto generation = target ? target->generation : 0;
    if (generation == last_generation)
        return Refusal::store_failed;

    // Step 11: the exchange with the recorded redirect_uri (D2) and the secret just read.
    auto request = form_post(token_url, {{"client_id", bytes_of(attempt.client_id)},
                                         {"client_secret", application->client_secret.bytes()},
                                         {"code", bytes_of(code->view())},
                                         {"grant_type", bytes_of("authorization_code")},
                                         {"redirect_uri", bytes_of(attempt.redirect_uri)}});
    auto reply = s.send(request);
    TokenPair pair;
    {
        ReplyWipe wipe(reply);
        auto *response = std::get_if<HttpResponse>(&reply);
        if (!response)
            return Refusal::transport;
        if (response->status != 200)
            return Refusal::provider_unclassified;
        pair = read_pair(*response);
    }
    // Step 12: both tokens, else provider_unclassified; a lone access token is cleaned up.
    if (!pair.access || !pair.refresh) {
        if (pair.access)
            s.clean_up(State::Cleanup{attempt.client_id, std::move(*pair.access)});
        return Refusal::provider_unclassified;
    }
    State::Cleanup cleanup{attempt.client_id, SecretBytes::copy_of(pair.access->bytes())};
    const auto refuse = [&](Refusal refusal) {
        s.clean_up(std::move(cleanup));
        return refusal;
    };
    // Step 13: validate against the recorded scopes, any user.
    wire::Expectation expected;
    expected.client_id = attempt.client_id;
    expected.identity = wire::Expectation::Identity::any;
    expected.scopes = attempt.scopes;
    const auto requested = s.clock.elapsed_ms(); // the hourly timer's start (I5b, V333I5-3)
    const auto checked = s.validate(pair.access->bytes(), expected);
    switch (checked.kind) {
    case wire::Validation::Kind::valid:
        break;
    case wire::Validation::Kind::invalid:
        return refuse(Refusal::provider_unclassified);
    case wire::Validation::Kind::unavailable:
        return refuse(checked.unavailable == wire::Validation::Unavailable::transport
                          ? Refusal::transport
                      : checked.unavailable == wire::Validation::Unavailable::clock
                          ? Refusal::clock_unavailable
                          : Refusal::provider_unclassified);
    case wire::Validation::Kind::mismatch:
        return refuse(checked.field == wire::Field::client_id ? Refusal::client_mismatch
                      : checked.field == wire::Field::scopes  ? Refusal::scope_mismatch
                                                              : Refusal::provider_unclassified);
    }
    // Steps 14-15: identity checks against the stored records (`02`, `03` or `04`).
    if (attempt.intent == AuthorizationIntent::link && target &&
        target->state != GrantRecordState::absent && target->user_id != checked.user_id)
        return refuse(Refusal::account_changed);
    if (other_record && other_record->state != GrantRecordState::absent &&
        other_record->user_id == checked.user_id)
        return refuse(Refusal::bot_is_broadcaster);
    // Step 16: one management unit writing `02` at g + 1.
    GrantRecord linked;
    linked.role = role;
    linked.state = GrantRecordState::active;
    linked.generation = generation + 1;
    linked.client_id = attempt.client_id;
    linked.user_id = checked.user_id;
    linked.login = checked.login;
    linked.access_token = std::move(*pair.access);
    linked.refresh_token = std::move(*pair.refresh);
    linked.expires_utc_ms = checked.expires_utc_ms; // C333-EXP
    linked.scopes = checked.scopes;
    auto encoded = encode_record(linked);
    if (encoded.bytes().empty())
        return refuse(Refusal::invalid_input); // never stage an empty encoding (R333I1-2)
    const auto guard = [&](Slot slot) {
        const auto *bytes = read[static_cast<std::size_t>(slot)];
        return SlotGuard{slot, bytes ? std::optional(bytes->bytes()) : std::nullopt};
    };
    const std::array<SlotGuard, 3> guards{guard(slot_of(role)), guard(slot_of(other)),
                                          guard(Slot::application)};
    const std::array<SlotWrite, 1> writes{SlotWrite{slot_of(role), encoded.bytes()}};
    const auto outcome =
        s.stage_management(guards, writes,
                           State::management_context(attempt.binding, Operation::link_grant, role,
                                                     false, attempt.console, attempt.intent));
    switch (outcome.result) {
    case StageResult::committed:
        if (!attempt.console && !outcome.decision) // C333-STAGE: a protocol-error completion
            break;
        // Step 17: healthy g + 1 (the replaced generation ends), and audit.
        s.install(role, std::move(encoded));
        s.confirmed(role, checked.expires_utc_ms);
        s.grant(role).validated_at = requested;
        s.audit.record({Operation::link_grant,
                        attempt.console ? std::string(console_principal_ref)
                                        : attempt.binding.account_ref,
                        attempt.console ? std::string(console_decision_ref)
                                        : outcome.decision->decision_ref,
                        role,
                        attempt.intent == AuthorizationIntent::replace_account
                            ? AuditOutcome::grant_replaced
                            : AuditOutcome::grant_linked});
        return health(role);
    case StageResult::denied:
        return refuse(Refusal::denied);
    case StageResult::stale:
        s.clean_up(std::move(cleanup));
        s.reconcile(slots);
        return Refusal::store_failed;
    case StageResult::not_started:
    case StageResult::rolled_back:
        return refuse(Refusal::store_failed);
    case StageResult::writer_unavailable:
    case StageResult::writer_terminal:
        break;
    }
    s.enter_store_unavailable(); // no audit and no revoke (§7)
    return Refusal::store_failed;
}

void Authorization::register_required_scopes(GrantRole role, std::string_view consumer,
                                             ScopeSet scopes) {
    // C333-REG: a consumer's call replaces its own set; a role's set is the union.
    state_->registered[index_of(role)][std::string(consumer)] = normalized(std::move(scopes));
}

Outcome<TokenLease> Authorization::acquire_user_token(GrantRole role, const ScopeSet &required) {
    auto &s = *state_;
    // State §2: a lease at g while g is leasable and required ⊆ granted; else grant_unavailable.
    // No I/O. Calls are synchronous, so one made during a flow runs after it and sees its result.
    if (!s.observe(role)) // one UTC observation; an observed cutoff is final (V333I5-2, -4)
        return Refusal::grant_unavailable;
    const auto &g = s.grant(role);
    for (const auto &scope : required.values)
        if (!std::ranges::binary_search(g.granted.values, scope))
            return Refusal::grant_unavailable;
    const auto decoded = decode_record(slot_of(role), g.stored->bytes());
    const auto *record = std::get_if<GrantRecord>(&decoded);
    if (!record || record->state != GrantRecordState::active)
        return Refusal::grant_unavailable;
    TokenLease lease;
    lease.access_token = SecretBytes::copy_of(record->access_token.bytes());
    lease.generation = g.generation;
    lease.user_id = record->user_id;
    lease.scopes = g.granted;
    return lease;
}

bool Authorization::lease_current(GrantRole role, std::uint64_t generation) const {
    // The query observes the clock once: a cutoff it sees ends g at once (V333I5-2, -4). The
    // state is reached through state_, so this const member may record it.
    auto &s = *state_;
    return s.observe(role) && s.grants[index_of(role)].generation == generation;
}

void Authorization::report_rejected(GrantRole role, std::uint64_t generation) {
    auto &s = *state_;
    // State §5: a report counts only for the current, leasable g of a stored `02` with no unit
    // held or queued for the role; it then validates on the role's earliest turn, ahead of a due
    // margin refresh (333.53 I5a). Every other report is ignored.
    auto &g = s.grant(role);
    if (!s.settled() || !s.leasable(role, s.clock.utc_ms()) || g.generation != generation || g.unit)
        return;
    g.next = State::Next::report;
}

void Authorization::start() { state_->load_all(); }

void Authorization::maintain() {
    auto &s = *state_;
    // Repeats a start-up load that was load_failed, or the reload of the slots whose reconcile
    // failed; then the expiry cutoff of each role (§2), one flow per role (§5 l.209: a held or
    // queued unit, a queued validation, report or refresh, else a due hourly validation or margin
    // refresh) and one token cleanup.
    if (s.store_unavailable)
        return;
    if (!s.loaded) {
        s.load_all();
        return;
    }
    if (!s.unread.empty()) {
        const auto slots = std::exchange(s.unread, {});
        s.reconcile(slots);
        return;
    }
    // One clock observation per role for this turn, taken at its cutoff and shared with its
    // scheduling checks (333.56 condition 1, V333I5-6).
    std::array<State::Now, 2> now{};
    for (const auto role : roles)
        if (s.settled()) {
            now[index_of(role)] = s.observe_clock();
            s.cutoff(role, now[index_of(role)].utc);
        }
    for (const auto role : roles)
        if (s.settled())
            s.turn(role, now[index_of(role)]);
    if (s.settled())
        s.cleanup_flow();
}

// #977 (state §3 "Console authority"): the session overloads run with the invocation's
// entitlement in place of a binding, which they then never read; the flag ends with the call.
// Nothing else runs on the authorization thread meanwhile: the store and HTTP ports block on
// condition variables, and observers never call back (header, GrantObserver).
namespace {
struct ConsoleCall {
    explicit ConsoleCall(bool &flag) : set(flag) { set = true; }
    ~ConsoleCall() { set = false; }
    ConsoleCall(const ConsoleCall &) = delete;
    ConsoleCall &operator=(const ConsoleCall &) = delete;
    bool &set;
};
} // namespace
Outcome<ApplicationGuidance> Authorization::submit_application(
    const ConsoleOperator &, std::string_view client_id, std::span<const unsigned char> secret,
    const ConnectorSetupContext &context) {
    const ConsoleCall call(state_->console_call);
    return submit_application(SessionBinding{}, client_id, secret, context);
}
Outcome<std::string> Authorization::begin_authorization(const ConsoleOperator &,
                                                        AuthorizationIntent intent,
                                                        const ConnectorSetupContext &context) {
    const ConsoleCall call(state_->console_call);
    return begin_authorization(SessionBinding{}, GrantRole::broadcaster, intent, context);
}

Outcome<DisconnectReport> Authorization::disconnect(const SessionBinding &binding,
                                                    GrantRole role) {
    auto &s = *state_;
    // State §8: the pre-check, then admission (C333-5).
    if (!s.authority.current(binding, Operation::disconnect_grant, role, false))
        return Refusal::denied;
    if (!s.admitted())
        return Refusal::store_failed;
    auto &g = s.grant(role);
    if (g.unreadable)
        return Refusal::credential_unreadable; // C333-UNREAD (3)
    if (g.generation == last_generation)
        return Refusal::store_failed; // records: a generation never wraps
    // Step 2: a `02`'s access token is held in memory; g ends.
    std::optional<SecretBytes> held_token;
    std::string client;
    if (g.stored) {
        const auto decoded = decode_record(slot_of(role), g.stored->bytes());
        const auto *record = std::get_if<GrantRecord>(&decoded);
        if (record && record->state == GrantRecordState::active) {
            held_token = SecretBytes::copy_of(record->access_token.bytes());
            client = record->client_id;
        }
    }
    s.leave(role);
    // Step 3: `01` at g + 1, guarded by the exact bytes.
    GrantRecord absent;
    absent.role = role;
    absent.state = GrantRecordState::absent;
    absent.generation = g.generation + 1;
    auto encoded = encode_record(absent);
    if (encoded.bytes().empty())
        return Refusal::invalid_input; // never stage an empty encoding (R333I1-2)
    const std::array<SlotGuard, 1> guards{
        SlotGuard{slot_of(role), g.stored ? std::optional(g.stored->bytes()) : std::nullopt}};
    const std::array<SlotWrite, 1> writes{SlotWrite{slot_of(role), encoded.bytes()}};
    const auto outcome = s.stage_management(
        guards, writes,
        State::management_context(binding, Operation::disconnect_grant, role, false, false));
    switch (outcome.result) {
    case StageResult::committed: {
        if (!outcome.decision) // C333-STAGE: a protocol-error completion
            break;
        // Step 4: absent, audit, then the revoke of the held token.
        s.install(role, std::move(encoded));
        s.audit.record({Operation::disconnect_grant, binding.account_ref,
                        outcome.decision->decision_ref, role, AuditOutcome::grant_disconnected});
        DisconnectReport report;
        report.access_token =
            held_token ? s.revoke(client, held_token->bytes()) : RevokeResult::not_attempted;
        report.health = health(role);
        return report;
    }
    case StageResult::stale:
        s.reconcile(role);
        return Refusal::store_failed;
    case StageResult::denied:
    case StageResult::not_started:
    case StageResult::rolled_back:
        s.recover(role); // g stays ended; the unchanged `02` refreshes for g + 1 (§8)
        return outcome.result == StageResult::denied ? Refusal::denied : Refusal::store_failed;
    case StageResult::writer_unavailable:
    case StageResult::writer_terminal:
        break;
    }
    s.enter_store_unavailable(); // no revoke and no audit (§8)
    return Refusal::store_failed;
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
