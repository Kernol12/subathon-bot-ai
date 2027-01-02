// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"
#include "../tip_comparison_rates.hpp"
#include "timer_ports.hpp"
#include "writer_profile.hpp"
#ifdef SUBATHON_TWITCH_OBSERVER
#include "twitch_observer.hpp"
#endif
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
#include "streamelements_observer.hpp"
#endif
#include <QCryptographicHash>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <subathon/core/exact_valuation.hpp>
#include <subathon/server/connector_history_profile.hpp>
#include <subathon/server/sqlite_rate_overrides.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>
#include <subathon/server/twitch_authorization_records.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

namespace subathon::server::program {
namespace ci = connector_intake;
namespace tw = twitch_intake;
namespace se = streamelements_intake;
namespace {
QByteArray blob(const std::string &s) { return QByteArray::fromStdString(s); }
QByteArray frame(const QByteArray &s) {
    auto n = s.size();
    return QByteArray(1, char(n >> 24)) + char(n >> 16) + char(n >> 8) + char(n) + s;
}
QByteArray digest(const QByteArray &s) {
    return QCryptographicHash::hash(s, QCryptographicHash::Sha256).toHex();
}
// The limits of a stored snapshot (docs/contracts/exact-valuation-storage-v1.md).
constexpr core::RateSnapshotLimits snapshot_limits{.currency_bytes = 64,
                                                   .reference_bytes = 256,
                                                   .raw_time_bytes = 512,
                                                   .reason_bytes = 4096,
                                                   .observations = 16,
                                                   .quotes_per_observation = 4096,
                                                   .total_quotes = 16384,
                                                   .overrides = 1024,
                                                   .constraints = 4096,
                                                   .currencies = 256,
                                                   .items = 32768,
                                                   .owned_bytes = 24576,
                                                   .potential_component_bits = 4096};
// The whole snapshot as the input of the valuation factory, with every original spelling.
core::EffectiveRateSnapshotInput whole(const core::EffectiveRateSnapshotData &s) {
    core::EffectiveRateSnapshotInput input{
        s.snapshot_ref, s.parent_snapshot_ref, s.constructed_at_utc_ms, {}, {}, s.constraints, {}};
    for (const auto &source : s.sources) {
        auto &copy = input.sources.emplace_back();
        copy.context = source.data().context;
        for (const auto &q : source.data().quotes)
            copy.quotes.push_back({q.from_currency, q.to_currency, q.rate.original()});
    }
    for (const auto &o : s.overrides)
        input.overrides.push_back({o.override_ref, o.kind, o.from_currency, o.to_currency,
                                   o.rate.original(), o.decision_ref, o.actor_ref, o.reason,
                                   o.recorded_at_utc_ms});
    for (const auto &component : s.components) {
        auto &copy = input.components.emplace_back();
        for (const auto &member : component.members)
            copy.members.push_back({member.currency,
                                    boost::multiprecision::numerator(member.weight).str(),
                                    boost::multiprecision::denominator(member.weight).str()});
    }
    return input;
}
} // namespace
RecordedValue value_at(const core::EffectiveRateSnapshot &rates, const core::ReceiptMoney &money,
                       const std::string &currency) {
    using enum RecordedValue::State;
    try {
        auto input = whole(rates.data());
        const auto pair =
            core::quote_effective_rate(input, money.currency, currency, snapshot_limits);
        if (pair.data().kind == core::RatePairKind::missing)
            return {missing};
        const auto &rate = pair.data().rate.value();
        const auto ref = input.snapshot_ref;
        return {valued,
                {core::PlanValuationState::resolved,
                 {},
                 core::make_exact_retained_valuation(
                     {ref, money, currency, boost::multiprecision::numerator(rate).str(),
                      boost::multiprecision::denominator(rate).str(),
                      core::SnapshotValuationInput{std::move(input)}})}};
    } catch (const core::ExactValuationFailure &failure) {
        if (failure.code() == core::ExactValuationError::allocation_failure)
            throw;
    } catch (const core::RateSnapshotFailure &) {
    }
    return {refused};
}
void bind_arrival(const Program &program, core::ReceiptArrival &arrival) {
    if (const auto *live = program.live_rules()) {
        arrival.configuration_ref = live->file.configuration_ref;
        arrival.modifier_context_ref = live->context_ref;
    }
}
namespace {
// #1577: values a new tip in another currency with the rates in force, read once in the transaction
// of its receipt. Rates that cannot be used hold the tip as unresolved, a pair that they do not
// have as a missing rate. An exception of SQL or memory undoes the receipt.
void convert(const SqliteWorkSession &s, const ci::Item &item, ci::CapturedSupport &support,
             const std::string &currency) {
    const auto &money = item.facts.money;
    auto &conditions = support.conditions.valuation;
    if (!money || money->currency == currency)
        return;
    const auto head = SqliteRateOverrideUnit(s).head();
    if (const auto *rates = std::get_if<core::EffectiveRateSnapshot>(&head)) {
        auto value = value_at(*rates, *money, currency);
        if (value.state == RecordedValue::State::missing)
            return;
        if (value.state == RecordedValue::State::valued) {
            support.valuation = std::move(value.valuation);
            conditions.resolution_ref = rates->data().snapshot_ref;
        }
    }
    conditions.missing_rate = false; // Resolved, or held as unresolved without a reference.
}
// #1957: whether an enabled rule compares the amount of a tip with one in another currency.
bool foreign_amount(const core::RuleConfiguration &rules, const std::string &currency) {
    using Amount = core::RuleComparison<core::RuleMoney, core::RuleOrder>;
    const auto foreign = [&](const core::RuleConditionNode &node) {
        const auto *predicate = std::get_if<core::RulePredicate>(&node);
        const auto *amount = predicate ? std::get_if<Amount>(predicate) : nullptr;
        return amount && amount->operand.field == core::RuleMoneyField::source_amount &&
               amount->operand.value.currency != currency;
    };
    return std::ranges::any_of(rules.data().rules, [&](const auto &rule) {
        return rule.enabled && std::ranges::any_of(rule.triggers, [&](const auto &trigger) {
                   return trigger.kind == core::RuleTriggerKind::payment_received &&
                          std::ranges::any_of(trigger.condition, foreign);
               });
    });
}
// #1957: freezes the rates in force for such a comparison of a new tip in the file currency, read
// once in the transaction of its receipt. The tip keeps its amount and the rate 1. Rates that
// cannot be used, or that do not fit the writer limits, leave only the comparison unknown.
void compare(const SqliteWorkSession &s, const core::RuleConfiguration &rules,
             const std::string &currency, ci::CapturedSupport &support) {
    auto &kept = support.valuation.historical;
    if (!kept || kept->original_money.currency != currency || !foreign_amount(rules, currency))
        return;
    const auto head = detail::comparison_head(s, detail::comparison_reserve);
    const auto *rates = std::get_if<core::EffectiveRateSnapshot>(&head);
    if (!rates || rates->data().components.empty())
        return;
    std::string document;
    try {
        document = core::encode_valuation_snapshot(*rates).document;
    } catch (const core::ExactValuationFailure &failure) {
        if (failure.code() == core::ExactValuationError::allocation_failure)
            throw;
        return;
    }
    const auto key = detail::comparison_key(document);
    // Another document under this key keeps the old identity. The store would undo the receipt.
    const auto known =
        s.execute({"SELECT typeof(document)='blob' AND document=? AND configuration_ref IS NULL "
                   "FROM main.subathon_retained_contexts WHERE reference=?",
                   {blob(document), blob(key)}});
    if (known.empty())
        (void)SqliteRetainedContextStore(s).retain(
            {{RetainedKind::arrival_context, key}, blob(document), {}});
    else if (known.front().front().toInt() != 1)
        return;
    kept->snapshot_ref = key;
}
// Both the writer and the sessionless reader check the same snapshot in one statement. The settings
// version of the provisioning is not compared, because a saved section or an edited file changes it
// before the first Start.
SqlStatement evidence(const IntakePolicy &policy, const ServerFileConfiguration &file) {
    return {R"(SELECT h.owner_ref,a.revision_ref,h.revision,p.operation_ref
 FROM main.subathon_permission_head h
 JOIN main.subathon_accounts a USING(installation_ref)
 JOIN main.subathon_identity_enrollment_control c USING(installation_ref)
 JOIN main.subathon_identity_security_audit e USING(installation_ref)
 JOIN main.subathon_identity_security_audit p USING(installation_ref)
 WHERE h.installation_ref=? AND h.owner_ref=a.account_ref AND a.application_access_enabled=1
 AND length(a.revision_ref) BETWEEN 1 AND 4096 AND length(h.owner_ref) BETWEEN 1 AND 256
 AND c.bootstrap=1 AND c.code_digest IS NULL AND c.code_issued_utc_ms IS NULL AND c.code_expires_utc_ms IS NULL
 AND e.category='initial_owner_enrolled' AND e.target_ref=h.owner_ref
 AND p.category='owner_permissions_provisioned' AND p.target_ref=h.owner_ref
 AND p.actor_ref=h.owner_ref AND e.ordinal<p.ordinal
 AND (SELECT count(*) FROM main.subathon_identity_security_audit x WHERE x.installation_ref=h.installation_ref
      AND x.category IN ('initial_owner_enrolled','owner_permissions_provisioned'))=2
 AND EXISTS(SELECT 1 FROM main.subathon_retained_configurations WHERE reference=? AND document=?)
 AND EXISTS(SELECT 1 FROM main.subathon_retained_configurations WHERE reference=? AND document=?)
 LIMIT 2)",
            {blob(policy.installation), blob(file.configuration_ref), file.rules_document,
             blob(file.file_ref), file.file_document}};
}
QList<ci::Scope> selected(const IntakePolicy &p, const ServerFileConfiguration &file) {
    QList<ci::Scope> scopes;
    std::optional<IntakePolicy::Automatic> automatic;
    if (!file.twitch_installation_callback_url && p.automatic)
        automatic = p.automatic();
    if (automatic && !automatic->registered)
        return {};
    if (automatic ? automatic->needs("twitch")
                  : file.twitch_installation_callback_url.has_value()) {
        auto user = automatic ? automatic->user : p.broadcaster ? p.broadcaster() : std::nullopt;
        if (!user || user->empty())
            return {};
        scopes.append(tw::scope(blob(p.installation), blob(*user)));
    }
    if (file.streamelements_channel_id)
        scopes.append(se::scope(blob(p.installation), blob(*file.streamelements_channel_id)));
    return scopes;
}
// The pair of the activated event as it is stored, in the order of selected(). It needs no Twitch
// link (#1936). Empty without such a pair for this file. `rows`: head, provider and account.
QList<ci::Scope> stored_pair(const IntakePolicy &p, const ServerFileConfiguration &file,
                             const SqlRows &rows) {
    const auto set = p.automatic ? p.automatic().registered : std::nullopt;
    if (p.enrollment || rows.size() != 2 || rows[0][0].toLongLong() < 2 ||
        rows[0][1].toByteArray() != "twitch" || rows[1][1].toByteArray() != "streamelements" ||
        !file.streamelements_channel_id ||
        rows[1][2].toByteArray() != blob(*file.streamelements_channel_id) ||
        !(file.twitch_installation_callback_url || (set && set->size() == 2)))
        return {};
    return {tw::scope(blob(p.installation), rows[0][2].toByteArray()),
            se::scope(blob(p.installation), rows[1][2].toByteArray())};
}
bool matches(const ci::StartupConfiguration &cfg, const QList<ci::Scope> &scopes) {
    return !scopes.empty() && cfg.installation == scopes.front().installation &&
           cfg.lanes.size() == scopes.size() && std::ranges::all_of(scopes, [&](const auto &scope) {
               return std::ranges::any_of(cfg.lanes, [&](const auto &l) {
                   return l.member.scope == scope && l.member.primary &&
                          l.member.award_class == "individual";
               });
           });
}
ci::StartupConfiguration configure(const QList<ci::Scope> &scopes, const QByteArray &owner) {
    ci::StartupConfiguration cfg{scopes.front().installation, "providers.v1", owner, {}};
    for (auto &scope : scopes) {
        auto lane = scope.provider + "." + scope.stream;
        auto profile = lane + ".v1", cursor = lane + ".positionless.v1";
        ci::PolicyMember member{
            scope, "individual", "main",
            lane,  true,         frame(lane) + frame(owner) + frame(profile) + frame(cursor)};
        cfg.lanes.append({member, lane, lane + ".pending", lane + ".live", profile, cursor, true});
    }
    return cfg;
}

// The join of Twitch to StreamElements (#1924), for lanes in the order of selected().
ci::JoinRequest join_request(const ci::StartupConfiguration &cfg) {
    const auto &twitch = cfg.lanes[0], &astro = cfg.lanes[1];
    return {cfg.revision, astro.member.scope, twitch.member.scope, astro.lane_ref + ".activation",
            twitch.lane_ref + ".join"};
}

class LaneRegistry final : public ci::StartupProfileRegistry {
    std::optional<tw::History> twitch;
    std::optional<se::History> astro;
    tw::Live twitchLive;
    se::Live astroLive;
    std::vector<ci::HistoryProfile> profiles;
    std::vector<std::pair<ci::Scope, ci::DisjointnessValidator>> proofs;

  public:
    void bind(const ci::StartupLane &lane, const QByteArray &revision) {
        auto &scope = lane.member.scope;
        if (scope.provider == "twitch") {
            tw::Registration reg{scope, revision, lane.profile_revision, lane.cursor_contract,
                                 lane.planned_generation};
            proofs.emplace_back(scope, tw::validator(reg));
            profiles.push_back({*this, tw::profile(reg, twitch.emplace(reg), twitchLive), {}});
        } else {
            se::Registration reg{scope, revision, lane.profile_revision, lane.cursor_contract,
                                 lane.planned_generation};
            proofs.emplace_back(scope, se::validator(reg));
            profiles.push_back({*this, se::profile(reg, astro.emplace(reg), astroLive), {}});
        }
    }
    // The validator of the selection's own lane decides (#1587).
    ci::DisjointnessVerdict prove(const ci::Selection &s, const ci::Item &item) const {
        for (auto &[scope, proof] : proofs)
            if (scope == s.scope)
                return proof(s, item);
        return ci::DisjointnessVerdict::unproved;
    }
    const ci::HistoryProfile *route(const ci::Scope &scope) const {
        for (auto &p : profiles)
            if (p.snapshot->scope == scope)
                return &p;
        return nullptr;
    }
    std::shared_ptr<const ci::StartupProfile> select(const ci::Scope &scope, const QByteArray &name,
                                                     const QByteArray &cursor) override {
        auto p = route(scope);
        if (!p || p->snapshot->profile_revision != name || p->snapshot->cursor_contract != cursor)
            return {};
        return p->snapshot;
    }
};

// Intake requires these ports even for audit and receipt-only commands.
struct NoApplication final : ExecutionAccess,
                             CurrentApplicationPolicy,
                             SegmentedApplicationClock,
                             RequiredApplicationActions,
                             FreshApplicationReferences {
    using View = const ApplicationReferenceReadView &;
    using Command = const OriginalApplicationCommand &;
    AccessDecision check(View, Command) override { return ApplicationAccessDenied{}; }
    bool disclose_application(View, Command, const RecordedApplicationBundle &) override {
        return false;
    }
    bool disclose_holds(View, Command, const ApplicationHoldActiveSet &) override { return false; }
    PolicyResolution resolve(View, Command, const ApplicationBundleInputs &,
                             const AccessDecision &) override {
        return ApplicationUnavailable{"intake"};
    }
    ClockResolution observe(View, Command, const ApplicationBundleInputs &,
                            const BoundApplicationPolicy &) override {
        return ApplicationUnavailable{"intake"};
    }
    ActionResolution prepare(View, Command, const ApplicationBundleInputs &,
                             const BoundApplicationPolicy &,
                             const ApplicationCalculatedProposal &) override {
        return ApplicationUnavailable{"intake"};
    }
    ReferenceResolution issue(ApplicationReferencePurpose,
                              const ApplicationReferenceBinding &) override {
        return ApplicationUnavailable{"intake"};
    }
    ApplicationServicePorts ports{*this, *this, *this, *this, *this};
};
bool committed(const SqliteWorkResult &work) {
    return work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
           work.value;
}
bool acknowledged(const ci::IntakeOutcome &o) {
    auto w = o.completion ? std::get_if<SqliteWorkResult>(&*o.completion) : nullptr;
    return o.admission == StorageError::none && o.result && w && committed(*w);
}
// No value if the read fails. A set that this program did not write is an answer without a set.
std::optional<IntakePolicy::Registered> members(const QString &database,
                                                const std::string &installation) {
    const IntakePolicy::Registered other;
    SqliteReader reader;
    if (reader.open(database) != StorageError::none)
        return {};
    const auto id = blob(installation);
    const auto found = reader.read({R"(SELECT p.head,m.provider FROM (SELECT max(revision) head
 FROM main.subathon_intake_policies WHERE installation=?) p
 LEFT JOIN main.subathon_intake_members m ON m.installation=? AND m.policy_revision=p.head
 LIMIT 3)",
                                    {id, id}},
                                   3);
    if (found.error != StorageError::none)
        return {};
    if (found.rows.empty() || found.rows.size() > 2)
        return other;
    IntakePolicy::Registered set{std::in_place};
    const auto head = found.rows.front()[0].toLongLong();
    for (const auto &row : found.rows) {
        const auto provider = row[1].toByteArray();
        if (row[0].isNull() && row[1].isNull())
            return set;
        if (head < 1 || head > 3 || (provider != "twitch" && provider != "streamelements") ||
            !set->insert(provider).second)
            return other;
    }
    // Only the join of the second provider writes revision 3 (#1924).
    return head == 3 && set->size() != 2 ? other : set;
}
} // namespace

IntakePolicy::Registered registered_members(const QString &database,
                                            const std::string &installation) {
    return members(database, installation).value_or(IntakePolicy::Registered{});
}
void read_members(QObject *owner, const QString &database, const std::string &installation,
                  const IntakeHooks &hooks, std::function<bool()> over,
                  std::function<void(std::optional<IntakePolicy::Registered>)> done) {
    std::optional<IntakePolicy::Registered> found;
    if (!hooks.fails())
        found = members(database, installation);
    if (found || over())
        return done(std::move(found));
    QTimer::singleShot(1000, owner, [=, &hooks] {
        if (over())
            return done({});
        read_members(owner, database, installation, hooks, over, done);
    });
}

struct IntakeAuthority::State {
    QString database;
    IntakePolicy policy;
    ServerFileConfiguration file;
    ci::StartupConfiguration config;
    std::function<IntakePolicy::Automatic()> joins;
    QThread *thread = QThread::currentThread();
    QList<ci::Scope> pair;
    bool bound(const ci::Scope &scope) const {
        auto scopes = pair.empty() ? selected(policy, file) : pair;
        return scopes.contains(scope) && matches(config, scopes);
    }
};
IntakeAuthority::IntakeAuthority(QString db, IntakePolicy policy, ServerFileConfiguration file,
                                 const LaneSet &lanes,
                                 std::function<IntakePolicy::Automatic()> joins)
    : state_(std::make_unique<State>(std::move(db), std::move(policy), std::move(file),
                                     lanes.configuration, std::move(joins))) {}
IntakeAuthority::~IntakeAuthority() = default;
void IntakeAuthority::keep(QList<ci::Scope> pair) { state_->pair = std::move(pair); }
ci::StartupDecision IntakeAuthority::resolve(const SqliteWorkSession &s,
                                             const ci::StartupAuthorityRequest &q) {
    auto &a = *state_;
    auto binding = std::get_if<ci::StartupExecutionAccount>(&q.binding);
    if (QThread::currentThread() != a.thread || !binding ||
        binding->installation != a.config.installation ||
        binding->account != a.config.execution_principal || !a.bound(q.scope) ||
        (q.action != ci::StartupAction::register_first &&
         q.action != ci::StartupAction::activate_first && q.action != ci::StartupAction::inspect &&
         (q.action != ci::StartupAction::enroll_source || !a.joins || q.policy_revision != 3)))
        return ci::StartupDenied{};
    if (a.joins && q.action == ci::StartupAction::inspect &&
        (q.policy_revision != 3 || a.joins().user != a.policy.automatic().user))
        return ci::StartupDenied{};
    auto rows = s.execute(evidence(a.policy, a.file));
    if (rows.size() != 1 || rows.front()[0].toByteArray() != binding->account)
        return ci::StartupDenied{};
    auto &r = rows.front();
    auto decision = frame(q.scope.installation) + frame(q.scope.provider) + frame(q.scope.account) +
                    frame(q.scope.stream) + frame(blob(a.file.file_ref)) +
                    frame(r[3].toByteArray()) + char(q.action);
    return ci::StartupPermit{
        q.action,           q.scope,          binding->account, r[1].toByteArray(),
        r[2].toByteArray(), binding->account, digest(decision), q.policy_revision};
}
std::variant<Inert, ci::Authorization> IntakeAuthority::current(ci::Action action,
                                                                const ci::Scope &scope) const {
    auto &a = *state_;
    using Auth = ci::Authorization;
    if (QThread::currentThread() != a.thread ||
        (action != ci::Action::live && action != ci::Action::resume &&
         action != ci::Action::inspect) ||
        !a.bound(scope))
        return Auth::denied;
    SqliteReader reader;
    if (reader.open(a.database) != StorageError::none)
        return Auth::unavailable;
    auto result = reader.read(evidence(a.policy, a.file), 2);
    if (result.error != StorageError::none)
        return Auth::unavailable;
    return result.rows.size() == 1 &&
                   result.rows.front()[0].toByteArray() == a.config.execution_principal
               ? Auth::allowed
               : Auth::denied;
}

struct Intake::State : QObject {
    Program &program;
    ProviderIO io;
    IntakePolicy policy;
    IntakeResult result;
    LaneSet lanes;
    LaneRegistry registry;
    NoApplication unavailable;
    ci::HandoffValidators handoff{[](auto &) { return std::nullopt; },
                                  [](auto &) { return std::nullopt; },
                                  [](auto &, auto &) { return std::nullopt; }};
    std::unique_ptr<IntakeAuthority> authority;
    std::unique_ptr<ci::StartupOwner> startup;
    std::unique_ptr<RulePorts> rules;
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
    StreamElementsObserver observer{file().currency};
#elif defined(SUBATHON_TWITCH_OBSERVER)
    TwitchObserver observer;
#endif
    std::unique_ptr<AstroDriver> astro;
    // Accessed on the authorization thread only, including destruction.
    std::unique_ptr<TwitchDriver> twitch;
    std::unique_ptr<QObject> session;
    std::string twitchPolicy;
    bool joined{}; // the stored set has the join of #1924
    // #1924: nothing connects before connectDrivers. After a join that is or may be stored these
    // lanes are over: this intake neither connects nor runs a turn again.
    bool open{}, over{};
    // #1936: set once both services take part. Then no change of the Twitch link replaces this
    // intake. The Twitch driver runs with the link `bound`, and is `retiring` until it has ended.
    QList<ci::Scope> pair;
    std::optional<Broadcaster> bound;
    bool retiring{};
    // The next try of follow(), and the pause before it.
    QTimer retry;
    std::chrono::milliseconds pause{};
    bool scheduled{}, busy{}, again{}, stopping{}, started{}, resumed{}, threadStarted{}, blocked{};
    int deliveries{};
    std::vector<Completion> waiting;
    std::vector<Drained> drains;

    State(Program &p, ProviderIO i, IntakePolicy a)
        : program(p), io(std::move(i)), policy(std::move(a)) {
        result.state = IntakeState::waiting;
        retry.setSingleShot(true);
        retry.callOnTimeout(this, [this] { follow(); });
    }
    // The settings in force now. Every use asks again (#1716).
    const ServerFileConfiguration &file() const { return *program.configuration(); }
    IntakeResult snapshot() const {
        auto out = result;
        if (astro)
            out.astro = std::get<AstroReport>(astro->report());
        return out;
    }
    void wake(Completion done = {}) {
        if (done)
            waiting.push_back(std::move(done));
        if (busy) {
            again = true;
            return;
        }
        if (scheduled)
            return;
        scheduled = true;
        QTimer::singleShot(0, this, [this] {
            scheduled = false;
            run();
        });
    }
#if defined(SUBATHON_STREAMELEMENTS_OBSERVER) || defined(SUBATHON_TWITCH_OBSERVER)
    // Whether the observed service goes on. Directly after its join Twitch is new.
    bool mode() const {
#ifdef SUBATHON_TWITCH_OBSERVER
        return resumed && !policy.joining.fresh;
#else
        return resumed;
#endif
    }
#endif
    void finish(IntakeState state, IntakeReason reason = IntakeReason::none) {
        busy = false;
        result.state = stopping ? IntakeState::stopped : state;
        result.reason = reason;
#if defined(SUBATHON_STREAMELEMENTS_OBSERVER) || defined(SUBATHON_TWITCH_OBSERVER)
        if (!stopping)
            observer.activation(state, reason, started ? std::optional(mode()) : std::nullopt);
#endif
        if (!stopping && std::exchange(again, false) && state != IntakeState::unknown)
            return wake();
        auto out = snapshot();
        auto callbacks = std::exchange(waiting, {});
        if (stopping)
            drain();
        for (auto &cb : callbacks)
            cb(out);
    }
    void keep(QList<ci::Scope> scopes) { authority->keep(pair = std::move(scopes)); }
    // The healthy link, if it is of the account that takes part.
    std::optional<Broadcaster> link() const {
        std::optional<Broadcaster> now;
        if (policy.link)
            now = policy.link();
        else if (const auto user = policy.broadcaster ? policy.broadcaster() : std::nullopt)
            now.emplace(*user, 0);
        const bool ours =
            now && lanes.twitch && blob(now->user) == lanes.twitch->active.scope.account;
        return ours ? now : std::nullopt;
    }
    // Whether new support of this source may count. For Twitch only with the link that it came on.
    bool live(const ci::Scope &scope, const std::optional<Broadcaster> &from) const {
        return scope.provider != "twitch" || (from && from == link());
    }
    void failed() { finish(IntakeState::refused, IntakeReason::storage); }
    void unknown() { finish(IntakeState::unknown, IntakeReason::storage); }
    void run() {
        if (stopping)
            return finish(IntakeState::stopped);
        if (over)
            return finish(result.state, result.reason);
        if (!program.providers().is_open())
            return finish(IntakeState::waiting);
        if (!provider_limits_qualified(program.writer_, policy.limits))
            return finish(IntakeState::refused, IntakeReason::limits);
        if (deliveries || program.unavailable() == detail::LiveUnavailable::entering) {
            scheduled = true;
            QTimer::singleShot(1, this, [this] {
                scheduled = false;
                run();
            });
            return;
        }
        if (program.unavailable() || policy.installation != program.installation_)
            return finish(IntakeState::refused, IntakeReason::authority);
        auto scopes = pair.empty() ? selected(policy, file()) : pair;
        if (startup && scopes.empty())
            return finish(IntakeState::waiting, IntakeReason::missing_identity);
        busy = true;
        blocked = false;
        if (startup) {
            if (!matches(lanes.configuration, scopes))
                return finish(IntakeState::refused, IntakeReason::source_changed);
            if (!allowed())
                return finish(IntakeState::refused, IntakeReason::authority);
            if (started)
                return advance();
            return inspect();
        }
        auto owner = std::make_shared<QByteArray>();
        auto stored = std::make_shared<QList<ci::Scope>>();
        auto error = program.enqueue(
            [this, owner, stored](auto context) -> QVariant {
                auto s = context.begin();
                auto rows = s.execute(evidence(policy, file()));
                if (rows.size() == 1)
                    *owner = rows.front()[0].toByteArray();
                const auto id = blob(policy.installation);
                const auto set = s.execute({R"(SELECT p.head,m.provider,m.account FROM
 (SELECT max(revision) head FROM main.subathon_intake_policies WHERE installation=?) p
 LEFT JOIN main.subathon_intake_members m ON m.installation=? AND m.policy_revision=p.head
 ORDER BY m.provider DESC LIMIT 3)",
                                            {id, id}});
                joined = set[0][0].toLongLong() > 2;
                *stored = stored_pair(policy, file(), set);
                s.commit();
                return true;
            },
            [this, scopes, owner, stored](auto work) mutable {
                if (!committed(work))
                    return unknown();
                if (!stored->empty())
                    scopes = *stored;
                if (!stopping && scopes.empty())
                    return finish(IntakeState::waiting, IntakeReason::missing_identity);
                if (stopping || owner->isEmpty())
                    return finish(IntakeState::refused, IntakeReason::authority);
                auto &cfg = lanes.configuration;
                cfg = policy.enrollment ? policy.enrollment->configuration
                                        : configure(scopes, *owner);
                if (cfg.execution_principal != *owner || !matches(cfg, scopes) ||
                    (joined && (policy.enrollment || cfg.lanes.size() != 2)))
                    return finish(IntakeState::refused, IntakeReason::source_changed);
                for (auto &lane : cfg.lanes)
                    registry.bind(lane, policy.enrollment ? policy.enrollment->registry_revision
                                                          : QByteArray("providers.v1"));
                authority =
                    std::make_unique<IntakeAuthority>(program.database_, policy, file(), lanes);
                startup = std::make_unique<ci::StartupOwner>(
                    program.writer_, cfg, registry, *authority,
                    ci::StartupExecutionAccount{cfg.installation, *owner});
                if (!stored->empty())
                    keep(*stored);
                inspect();
            });
        if (error != StorageError::none)
            failed();
    }
    bool allowed() const {
        return std::ranges::all_of(lanes.configuration.lanes, [&](const auto &lane) {
            return std::get<ci::Authorization>(authority->current(
                       ci::Action::resume, lane.member.scope)) == ci::Authorization::allowed;
        });
    }
    ci::ActivateRequest activation() const {
        auto &cfg = lanes.configuration;
        ci::ActivateRequest req{1, cfg.revision, cfg.mode, {}};
        for (auto &lane : cfg.lanes) {
            auto key = policy.enrollment ? policy.enrollment->activation_ref
                                         : lane.lane_ref + ".activation";
            req.sources.append({lane.member.scope,
                                {1, 1, 1, lane.enrollment_generation},
                                lane.planned_generation,
                                key,
                                {}});
        }
        return req;
    }
    // The active projection supersedes the pending projection. Inspect it first.
    void inspect() {
        ci::StartupSelector stored{activation()};
        if (joined)
            stored.transition = join_request(lanes.configuration);
        auto error = ci::inspect_startup(*startup, std::move(stored), [this](auto out) {
            if (!out.work || !committed(*out.work) || !out.result)
                return unknown();
            if (stopping)
                return failed();
            if (out.result->readback == ci::StartupReadback::applied)
                return activated(*out.result, true);
            // A stored pair that is not exactly this event is never registered again.
            if (out.result->status == ci::IntakeStatus::conflict ||
                (!pair.empty() && !joined && out.result->status == ci::IntakeStatus::stale))
                return finish(IntakeState::refused, IntakeReason::source_changed);
            if (joined || out.result->status != ci::IntakeStatus::stale)
                return failed();
            registerLanes();
        });
        if (error != StorageError::none)
            failed();
    }
    void registerLanes() {
        auto &cfg = lanes.configuration;
        ci::RegisterRequest req{cfg.installation, cfg.revision, {}, {}, {}, {}};
        for (auto &lane : cfg.lanes) {
            req.cohort.append(lane.member.scope);
            req.enrollment.append({lane.member.scope, lane.enrollment_generation});
            req.members.append(lane.member);
        }
        if (ci::register_first(*startup, req, [this](auto out) {
                const bool known = out.work && committed(*out.work) && out.result;
                // First of all: after a stop the next intake must know the set too.
                if (policy.registered && (!known || out.result->projection)) {
                    IntakePolicy::Registered set;
                    if (known)
                        for (set.emplace(); const auto &member : out.result->projection->members)
                            set->insert(member.scope.provider);
                    policy.registered(std::move(set));
                }
                if (!known)
                    return unknown();
                if (out.result->status == ci::IntakeStatus::stale ||
                    out.result->status == ci::IntakeStatus::conflict)
                    return finish(IntakeState::refused, IntakeReason::source_changed);
                if (stopping || !out.result->projection)
                    return failed();
                if (ci::activate_first(*startup, activation(), [this](auto active) {
                        if (!active.work || !committed(*active.work) || !active.result)
                            return unknown();
                        activated(*active.result,
                                  active.result->status == ci::IntakeStatus::exact_replay);
                    }) != StorageError::none)
                    failed();
            }) != StorageError::none)
            failed();
    }
    void activated(const ci::StartupResult &r, bool restart) {
        if (stopping || !r.projection || r.projection->policy_head != (joined ? 3 : 2))
            return failed();
        lanes.activation = *r.projection;
        resumed = restart;
        const auto &active = lanes.configuration.lanes;
        if (active.size() == 2 && !policy.enrollment)
            keep({active[0].member.scope, active[1].member.scope});
        auto error = program.enqueue(
            [this](auto context) -> QVariant {
                auto s = context.begin();
                SqliteRetainedContextStore store(s);
                auto retain = [&](RetainedDocument doc) {
                    auto status = store.retain(doc);
                    return status == RetainDisposition::inserted ||
                           status == RetainDisposition::already_present;
                };
                auto modifiers = "empty-" + digest(blob(file().configuration_ref)).toStdString();
                if (!retain({{RetainedKind::arrival_context, modifiers},
                             "empty.v1",
                             ConfigurationReference{file().configuration_ref}}))
                    return false;
                for (auto &source : lanes.activation.sources) {
                    auto &scope = source.scope;
                    auto profile = registry.route(scope)->snapshot;
                    ci::Selection selection{scope, source.fence, profile->profile_revision};
                    auto document = "provider.v1" + frame(blob(file().currency)) +
                                    frame("identity-rate:1") + frame(scope.installation) +
                                    frame(blob(file().configuration_ref)) + frame(scope.provider) +
                                    frame(scope.account) + frame(scope.stream) +
                                    frame(selection.profile) + frame("primary") +
                                    frame("require_evidence_review");
                    auto ref = "source-" + digest(document).toStdString();
                    if (!retain({{RetainedKind::configuration, ref}, document, {}}))
                        return false;
                    if (scope.provider == "twitch") {
                        twitchPolicy = ref;
                        lanes.twitch = TwitchBinding{selection, resumed && !policy.joining.fresh,
                                                     file().configuration_ref, modifiers};
                    } else {
                        namespace a = streamelements_astro;
                        auto value = resolve_source_settlement(
                            s, file(), {scope.provider.toStdString(), scope.account.toStdString()});
                        std::optional<a::SettlementSetting> setting;
                        if (auto v = std::get_if<SourceSettlementSetting>(&value))
                            setting = a::SettlementSetting{v->policy, v->policy_ref};
                        lanes.astro =
                            se::DeliveryContext{selection,
                                                {0, {}, file().configuration_ref, modifiers},
                                                core::EvidencePolicy::require_evidence_review,
                                                ref,
                                                a::SourceAuthority::authoritative,
                                                setting};
                    }
                }
                s.commit();
                return true;
            },
            [this](auto work) {
                if (!committed(work))
                    return unknown();
                if (stopping || !allowed())
                    return failed();
                rules = std::make_unique<RulePorts>(
                    program, policy.installation,
                    lanes.configuration.execution_principal.toStdString(), ProgramMilestones{},
                    *policy.limits);
                rules->start([this](auto entry) {
                    if (stopping || entry.status != chain_state::ChainRefusal::none)
                        return failed();
                    started = true;
                    // #1783: the end of the pause wakes only for receipts that it stopped.
                    clock(program).on_resumed([self = QPointer(this)] {
                        if (self && !self->stopping && self->rules->has_paused())
                            self->wake();
                    });
                    // #1847: queued, so the port stays idle until the reply is complete.
                    rules->on_credit_resumed([this] {
                        QMetaObject::invokeMethod(
                            this,
                            [self = QPointer(this)] {
                                if (self && !self->stopping)
                                    self->wake();
                            },
                            Qt::QueuedConnection);
                    });
#if defined(SUBATHON_STREAMELEMENTS_OBSERVER) || defined(SUBATHON_TWITCH_OBSERVER)
                    observer.activation(IntakeState::committed, IntakeReason::none, mode());
#endif
                    result.lanes = lanes;
                    if (policy.hooks->before_recovery)
                        return policy.hooks->before_recovery([this] { advance(); });
                    advance();
                });
            });
        if (error != StorageError::none)
            failed();
    }
    ci::OwnerInputs inputs(const ci::Scope &scope, se::ItemCapture capture,
                           std::optional<Broadcaster> from = {}) {
        return {[this, from = std::move(from)](auto action, const auto &source) {
                    if (action == ci::Action::live && !live(source, from))
                        return ci::Authorization::denied;
                    const auto answer =
                        std::get<ci::Authorization>(authority->current(action, source));
                    if (answer == ci::Authorization::allowed && action == ci::Action::live &&
                        source.provider == "twitch" && policy.hooks->live_passed)
                        policy.hooks->live_passed();
                    return answer;
                },
                registry.route(scope)->snapshot->history,
                std::move(capture),
                {},
                [this](auto &selection, auto &item) { return registry.prove(selection, item); },
                se::recorded_form,
                [&program = program](auto &arrival) { bind_arrival(program, arrival); }};
    }
    // The pause and the author of a new receipt, sampled in its transaction. None refuses it.
    rule_intake::Capture ruleCut(const ci::Scope &scope, std::optional<Broadcaster> from = {}) {
        return [this, scope, from = std::move(from)](
                   const SqliteWorkSession &s) -> std::optional<rule_intake::Cut> {
            if (!live(scope, from))
                return {};
            auto check =
                authority->resolve(s, {ci::StartupAction::inspect, startup->binding, scope, true});
            if (!std::holds_alternative<ci::StartupPermit>(check))
                return {};
            auto head = SqliteApplicationBundleStore(s).read_state();
            if (!head || head->configuration_ref != file().configuration_ref)
                return {};
            auto value = program.project(*head);
            if (auto live = std::get_if<detail::LiveCut>(&value))
                return rule_intake::Cut{live->paused,
                                        lanes.configuration.execution_principal.toStdString()};
            return {};
        };
    }
    // The same for a tip of the live connection, which also takes the rates in force.
    rule_intake::Capture tipCut(const ci::Scope &scope) {
        return [this, cut = ruleCut(scope)](const SqliteWorkSession &s) {
            auto taken = cut(s);
            if (taken)
                taken->valuation = [this](auto &work, auto &item, auto &support) {
                    convert(work, item, support, file().currency);
                    // The rules that bind_arrival gave this receipt in the same transaction.
                    const auto *live = program.live_rules();
                    compare(work, (live ? live->file : file()).rules, file().currency, support);
                };
            return taken;
        };
    }
    ci::IntakeOwner owner(const ci::OwnerInputs &in) {
        return {program.writer_,
                *startup,
                in,
                [this](auto &scope) { return registry.route(scope); },
                {},
                {},
                {},
                handoff,
                unavailable.ports,
                {ApplicationPrincipalKind::automation, policy.installation,
                 lanes.configuration.execution_principal.toStdString()}};
    }
    void advance() {
        if (stopping)
            return finish(IntakeState::stopped);
        auto in = std::make_shared<ci::OwnerInputs>(
            inputs(lanes.configuration.lanes.front().member.scope, {}));
        auto service = owner(*in);
        if (rule_intake::advance(service, [this, in](ci::IntakeOutcome out) {
                if (!acknowledged(out))
                    return unknown();
                auto &r = *out.result;
                if (r.attempt) {
                    if (r.status == ci::IntakeStatus::pending_review)
                        blocked = true;
                    return QTimer::singleShot(0, this, [this] { advance(); });
                }
                if (r.status != ci::IntakeStatus::committed) {
                    if (r.status != ci::IntakeStatus::denied &&
                        r.status != ci::IntakeStatus::stale &&
                        r.status != ci::IntakeStatus::conflict)
                        return failed();
                    blocked = true;
                }
                turn();
            }) != StorageError::none)
            failed();
    }
    void turn() {
        if (stopping)
            return finish(IntakeState::stopped);
        if (!allowed())
            return finish(IntakeState::refused, IntakeReason::authority);
        rules->drive_one([this](RuleTurn t) {
            result.turn = t;
            using O = chain_state::TurnOutcome;
            auto outcome = std::get<chain_state::Turn>(t).outcome;
            if (outcome == O::stopped)
                return unknown();
            if (outcome != O::idle)
                return turn();
            result.review = rules->held();
            if (!result.review->held)
                return failed();
            const auto idle = blocked || !result.review->held->empty() ? IntakeState::held
                                                                       : IntakeState::committed;
            // Recover committed custody before admitting new provider traffic. Afterwards this
            // follows the Twitch link.
            if (!stopping) {
                if (!open && policy.hooks->before_first_idle)
                    policy.hooks->before_first_idle();
                if (const auto healthy = open ? std::nullopt : incoming())
                    return join(*healthy, idle);
                connectDrivers();
            }
            finish(idle);
        });
    }
    // The link that joins now: the active set is StreamElements alone.
    std::optional<Broadcaster> incoming() const {
        if (!policy.joining.healthy || !lanes.astro || lanes.twitch ||
            lanes.activation.policy_head != 2)
            return {};
        return policy.joining.healthy();
    }
    // The drive stays busy, so that a stop waits for the end.
    void join(const Broadcaster &healthy, IntakeState idle) {
        policy.hooks->at(IntakeHooks::Step::joining);
        const auto error = Intake::join(
            program, policy, lanes, healthy,
            [this, idle](const auto &out) { joinEnded(out, idle); }, policy.hooks->join);
        if (error != StorageError::none)
            joinEnded({error, {}, {}}, idle);
    }
    void joinEnded(const ci::StartupOutcome &out, IntakeState idle) {
        using enum IntakePolicy::JoinEnd;
        if (out.result && out.result->projection)
            return joinEnded(out.result->status == ci::IntakeStatus::committed ? joined : known,
                             idle);
        const bool unwritten =
            out.result || out.admission != StorageError::none ||
            (out.work && (out.work->transaction == TransactionOutcome::rolled_back ||
                          out.work->transaction == TransactionOutcome::not_started));
        if (!unwritten)
            return joinEnded(unknown, idle);
        // The refusal is certain. StreamElements opens when the stored set confirms it, and the
        // drive stays busy until then. Only a stop or a rebuild ends that without an answer.
        read_members(
            this, program.database_, policy.installation, *policy.hooks,
            [this] { return stopping; },
            [this, idle](const auto &set) {
                const bool alone = !set || *set == std::set<QByteArray>{"streamelements"};
                joinEnded(alone ? refused : unknown, idle);
            });
    }
    void joinEnded(IntakePolicy::JoinEnd end, IntakeState idle) {
        using enum IntakePolicy::JoinEnd;
        over = end != refused;
        policy.joining.ended(end);
        if (end == unknown)
            return this->unknown();
        if (!over && !stopping)
            connectDrivers();
        finish(idle);
    }

    ci::CapturedSupport valuation(const ci::Item &item) const {
        ci::CapturedSupport support{};
        auto &money = item.facts.money;
        if (!money || money->currency != file().currency) {
            support.conditions.valuation.missing_rate = true;
            return support;
        }
        // Identity conversion needs no provider observation.
        auto &ref = lanes.astro->evidence_policy_ref;
        support.conditions.valuation.resolution_ref = ref;
        support.valuation = {
            core::PlanValuationState::resolved,
            core::HistoricalValuation{ref, *money, file().currency, "1", {}, ref, {}, {}, {}, {}},
            {}};
        return support;
    }
    // Goes on at once. Only the hook of a test holds a delivery, which a stop then discards.
    void delivery(bool checked, std::function<void()> next) {
        const auto &hold = policy.hooks->before_delivery;
        if (!hold)
            return next();
        hold(checked, [self = QPointer(this), next = std::move(next)] {
            if (self && !self->stopping)
                next();
        });
    }
    void receive(ci::Selection source, ci::Item item, core::ReceiptArrival arrival, Completion done,
                 std::optional<Broadcaster> from, [[maybe_unused]] std::uint64_t number = 0) {
        if (stopping || !started || program.unavailable() || !lanes.twitch ||
            source.scope != lanes.twitch->active.scope ||
            arrival.configuration_ref != file().configuration_ref ||
            arrival.modifier_context_ref != lanes.twitch->modifier_context || !allowed() ||
            !live(source.scope, from)) {
            result.state = IntakeState::refused;
            result.reason = IntakeReason::authority;
            result.intake.reset();
#ifdef SUBATHON_TWITCH_OBSERVER
            observer.refused(number);
#endif
            auto out = snapshot();
            if (done)
                done(out);
            return;
        }
        auto capture = [this, arrival](auto &) {
            ci::CapturedSupport support{};
            support.arrival = arrival;
            support.conditions.valuation.monetary = false;
            support.conditions.review = core::ContributionReview::not_required;
            support.conditions.settlement = core::SettlementGate::clear;
            support.conditions.evidence_admission = {
                core::EvidencePolicy::require_evidence_review, twitchPolicy, {}};
            support.valuation.state = core::PlanValuationState::not_applicable;
            return support;
        };
        auto in = std::make_shared<ci::OwnerInputs>(inputs(source.scope, std::move(capture), from));
        delivery(true, [this, in, source, item = std::move(item), done, from, number] {
            write(in, source, item, done, from, number);
        });
    }
    void write(const std::shared_ptr<ci::OwnerInputs> &in, const ci::Selection &source,
               const ci::Item &item, const Completion &done, const std::optional<Broadcaster> &from,
               [[maybe_unused]] std::uint64_t number) {
        auto service = owner(*in);
        ++deliveries;
#ifdef SUBATHON_TWITCH_OBSERVER
        auto complete = [this, in, done, source, number](ci::IntakeOutcome o) {
            observer.complete(number, o, acknowledged(o));
#else
        auto complete = [this, in, done, source](ci::IntakeOutcome o) {
#endif
            --deliveries;
            result.reason = IntakeReason::none;
            result.lane = source;
            result.intake = o;
            auto out = snapshot();
            out.state = IntakeState::refused;
            if (o.admission == StorageError::none && !o.result)
                out.state = IntakeState::unknown;
            if (acknowledged(o)) {
                switch (o.result->status) {
                case ci::IntakeStatus::committed:
                case ci::IntakeStatus::exact_replay:
                case ci::IntakeStatus::record_only:
                    out.state = IntakeState::committed;
                    break;
                case ci::IntakeStatus::held:
                case ci::IntakeStatus::pending_review:
                    out.state = IntakeState::held;
                    break;
                default:
                    break;
                }
            }
            result.state = out.state;
            if (stopping)
                drain();
            else if (acknowledged(o) && o.result->status == ci::IntakeStatus::committed)
                wake();
            if (done)
                done(out);
        };
        auto error =
            rule_intake::receive(service, source, item, ruleCut(source.scope, from), complete);
        if (error != StorageError::none)
            complete({error});
    }
    void startAstro() {
        if (!open || !lanes.astro || !policy.with_jwt || stopping || !started ||
            program.unavailable() || !allowed())
            return;
        if (!astro) {
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
            StreamElementsObserver::Scope scope(&observer);
#endif
            astro = std::make_unique<AstroDriver>(
                io, *lanes.astro, resumed, policy.with_jwt,
                [this](auto context, auto frame, auto generation, auto &route, auto &journal,
                       auto done) -> se::DeliveryAdmission {
                    if (stopping)
                        return StorageError::shutting_down;
                    if (program.unavailable())
                        return StorageError::invalid_work;
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
                    auto capture = [this, call = observer.arrival()](auto &item) {
                        StreamElementsObserver::valuation(call, item.facts.source_timestamp_utc_ms);
                        return valuation(item);
                    };
                    auto in = inputs(context.source.scope, std::move(capture));
#else
                    auto in = inputs(context.source.scope,
                                     [this](auto &item) { return valuation(item); });
#endif
                    auto service = owner(in);
                    auto admission =
                        se::deliver_live(service, context, frame, generation, route, journal,
                                         tipCut(context.source.scope), [this, done](auto out) {
                                             const bool custody = acknowledged(out.intake) &&
                                                                  out.intake.result->custody;
                                             --deliveries;
                                             done(std::move(out));
                                             policy.hooks->at(IntakeHooks::Step::delivered);
                                             if (stopping)
                                                 drain();
                                             else if (custody)
                                                 wake();
                                         });
                    if (admission == se::DeliveryAdmission{StorageError::none})
                        ++deliveries;
                    return admission;
                });
        }
        astro->start();
    }
    // After the first opening only this starts Twitch, for a changed link and without waiting for
    // other support or the rules. Each start needs the program and the owner's right. Without them
    // the change stays, and this tries again by itself.
    void follow() {
        using namespace std::chrono_literals;
        retry.stop();
        if (!open || stopping || retiring)
            return;
        const auto now = link();
        if (now && now != bound && !threadStarted && (program.unavailable() || !allowed())) {
            pause = std::clamp(2 * pause, 100ms, 10000ms);
            return retry.start(pause);
        }
        pause = 0ms;
        startTwitch();
    }
    void connectDrivers() {
        const bool first = !std::exchange(open, true);
        if (!astro)
            startAstro();
        first ? startTwitch() : follow();
    }
    // Twitch runs only with the current link. Another link ends this driver and starts the next,
    // and nothing else changes (#1936).
    void startTwitch() {
        const auto now = link();
        if (!now && lanes.twitch)
            lanes.twitch->resumed = true; // it connects later than the event
        if (stopping || retiring || now == bound)
            return;
        if (threadStarted)
            return retireTwitch();
        if (lanes.twitch && policy.on_authorization_thread) {
            threadStarted = true;
            bound = now;
            policy.on_authorization_thread([this, binding = *lanes.twitch,
                                            from = *now](auto grant) {
                // On this thread the link can change before Qt hears of it. The driver asks this
                // for every lease that it got, before the use, and for every delivery.
                if (policy.link)
                    grant.current = [from, link = policy.link,
                                     current = std::move(grant.current)](auto generation) {
                        return generation == from.generation && link() == from &&
                               current(generation);
                    };
                auto ports = io;
                session = std::make_unique<QObject>();
                // Without its link the driver gets nothing more until Qt ends it: a retry or a
                // reconnect message would open a socket.
                const auto alive = [this, from, own = QPointer(session.get())] {
                    return own && (!policy.link || link() == from);
                };
                ports.socket = [this, alive](auto sink) {
                    return io.socket([this, alive, sink](auto e) {
                        if (!alive())
                            return;
                        sink(std::move(e));
                        publish();
                    });
                };
                ports.schedule = [this, alive](auto at, auto wake) {
                    io.schedule(at, [this, alive, wake] {
                        if (!alive())
                            return;
                        wake();
                        publish();
                    });
                };
#ifdef SUBATHON_TWITCH_OBSERVER
                std::optional<TwitchObserver::Scope> scope(std::in_place, &observer);
#endif
                twitch = std::make_unique<TwitchDriver>(
                    ports, std::move(grant), binding, [this, from](auto s, auto i, auto a) {
                        QMetaObject::invokeMethod(
                            this,
#ifdef SUBATHON_TWITCH_OBSERVER
                            [this, from, s = std::move(s), i = std::move(i), a = std::move(a),
                             number = observer.arrival()] {
                                delivery(false, [=, this] { receive(s, i, a, {}, from, number); });
                            },
#else
                            [this, from, s = std::move(s), i = std::move(i), a = std::move(a)] {
                                delivery(false, [=, this] { receive(s, i, a, {}, from); });
                            },
#endif
                            Qt::QueuedConnection);
                    });
#ifdef SUBATHON_TWITCH_OBSERVER
                scope.reset();
#endif
                twitch->start();
                publish();
            });
        }
    }
    // The authorization thread ends the driver. A drain waits for it.
    void retireTwitch() {
        retiring = true;
        lanes.twitch->resumed = true;
        policy.on_authorization_thread([this](auto) {
            session.reset();
            twitch.reset();
            QMetaObject::invokeMethod(
                this,
                [this] {
                    threadStarted = retiring = false;
                    bound.reset();
                    stopping ? drain() : follow();
                },
                Qt::QueuedConnection);
        });
    }
    // A report counts only while its link does.
    void publish() {
        if (twitch)
            QMetaObject::invokeMethod(
                this,
                [this, r = std::get<TwitchReport>(twitch->report())] {
                    if (!retiring && bound && bound == link())
                        result.twitch = r;
                },
                Qt::QueuedConnection);
    }
    void stop(Drained done) {
        drains.push_back(std::move(done));
        if (!stopping) {
            stopping = true;
            if (astro)
                astro->stop();
            if (threadStarted && !retiring)
                retireTwitch();
        }
        drain();
    }
    void drain() {
        if (threadStarted || deliveries || busy || scheduled)
            return;
#if defined(SUBATHON_STREAMELEMENTS_OBSERVER) || defined(SUBATHON_TWITCH_OBSERVER)
        observer.end();
#endif
        result.state = IntakeState::stopped;
        for (auto &done : std::exchange(drains, {}))
            QTimer::singleShot(0, this, std::move(done));
    }
};

Intake::Intake(Program &p, ProviderIO io, IntakePolicy policy)
    : state_(std::make_unique<State>(p, std::move(io), std::move(policy))) {}
Intake::~Intake() = default;
void Intake::credential(decltype(IntakePolicy::with_jwt) use) {
    if (!use && state_->astro)
        state_->astro->stop();
    state_->policy.with_jwt = std::move(use);
    if (state_->policy.with_jwt)
        state_->startAstro();
}
bool Intake::relink() {
    if (state_->pair.empty() || state_->stopping)
        return false;
    state_->result.twitch.reset();
    state_->follow();
    state_->wake();
    return true;
}
std::string Intake::reported_channel() const {
    return state_->astro ? state_->astro->reported_channel() : std::string{};
}
void Intake::enroll() {
    state_->program.providers().enroll([self = QPointer(state_.get())] {
        if (self && !self->stopping)
            self->wake();
    });
}
void Intake::drive(Completion done) { state_->wake(std::move(done)); }
StorageError Intake::join(Program &program, IntakePolicy policy, LaneSet old, Broadcaster healthy,
                          ci::StartupCompletion done, ci::StartupFaults faults) {
    // Everything that the write borrows, until its completion.
    struct Join {
        Program &program;
        IntakePolicy policy;
        Broadcaster healthy;
        std::function<IntakePolicy::Automatic()> current;
        ServerFileConfiguration file;
        LaneSet lanes;
        LaneRegistry registry;
        std::unique_ptr<IntakeAuthority> authority;
        std::unique_ptr<ci::StartupOwner> startup;

        // Why the event or the grant does not allow the join, read in its transaction.
        std::optional<ci::IntakeStatus> refusal(const SqliteWorkSession &s) const {
            const auto head = SqliteApplicationBundleStore(s).read_state();
            if (!head || head->configuration_ref != file.configuration_ref)
                return ci::IntakeStatus::unavailable;
            const auto loaded = CredentialRepository(s, *policy.key)
                                    .load({policy.installation, ConnectorProvider::twitch, "twitch",
                                           InstallationSubject{}, "twitch.grant.broadcaster"});
            if (std::holds_alternative<CredentialError>(loaded))
                return ci::IntakeStatus::unavailable;
            const auto *stored = std::get_if<CredentialValue>(&loaded);
            const auto record =
                stored ? twitch::decode_record(twitch::Slot::broadcaster, stored->bytes())
                       : twitch::DecodedRecord{twitch::GrantRecord{}};
            const auto *grant = std::get_if<twitch::GrantRecord>(&record);
            if (!grant)
                return ci::IntakeStatus::unavailable;
            if (current().user != healthy.user || grant->user_id != healthy.user ||
                grant->generation != healthy.generation ||
                grant->state != twitch::GrantRecordState::active)
                return ci::IntakeStatus::stale;
            if (!s.execute({"SELECT 1 FROM main.subathon_rule_intake WHERE installation=? "
                            "AND phase IN (0,1) LIMIT 1",
                            {blob(policy.installation)}})
                     .isEmpty())
                return ci::IntakeStatus::busy;
            return {};
        }
    };
    const auto *file = program.configuration();
    if (!done || !file || program.unavailable() || policy.installation != program.installation_ ||
        !policy.key || !policy.automatic || policy.enrollment || healthy.user.empty() ||
        file->twitch_installation_callback_url || !file->streamelements_channel_id)
        return StorageError::invalid_work;
    auto j = std::make_shared<Join>(program, policy, healthy, policy.automatic, *file);
    // The desired pair, whatever the stored set still says. Only this authority sees it. It asks
    // `current` for the user who is healthy at a repeat.
    j->policy.automatic = [user = healthy.user] {
        return IntakePolicy::Automatic{std::set<QByteArray>{"streamelements", "twitch"}, user};
    };
    auto &cfg = j->lanes.configuration;
    const auto &owner = old.configuration.execution_principal;
    cfg = configure(selected(j->policy, j->file), owner);
    for (const auto &lane : cfg.lanes)
        j->registry.bind(lane, cfg.revision);
    j->authority = std::make_unique<IntakeAuthority>(program.database_, j->policy, j->file,
                                                     j->lanes, j->current);
    j->startup =
        std::make_unique<ci::StartupOwner>(program.writer_, cfg, j->registry, *j->authority,
                                           ci::StartupExecutionAccount{cfg.installation, owner});
    auto request = join_request(cfg);
    request.before = std::move(old.activation);
    request.refusal = [j](const auto &s) { return j->refusal(s); };
    return ci::join_source(
        *j->startup, std::move(request),
        [j, done = std::move(done)](auto out) { done(std::move(out)); }, std::move(faults));
}
RulePorts *Intake::idle_rules() const {
    const auto &s = *state_;
    const bool idle = s.started && (s.link() || s.lanes.astro) && !s.busy && !s.scheduled &&
                      !s.stopping && !s.deliveries && s.result.state != IntakeState::unknown &&
                      !s.program.unavailable();
    return idle ? s.rules.get() : nullptr;
}
void Intake::stop(Drained done) { state_->stop(std::move(done)); }
IntakeResult Intake::status() const { return state_->snapshot(); }
void Intake::receive(ci::Selection s, ci::Item i, core::ReceiptArrival a, Completion done) {
    state_->receive(std::move(s), std::move(i), std::move(a), std::move(done), state_->link());
}
std::variant<Inert, ci::DisjointnessVerdict> Intake::validate(const ci::Selection &s,
                                                              const ci::Item &i) const {
    return state_->started ? state_->registry.prove(s, i) : ci::DisjointnessVerdict::unproved;
}
Answer<ci::CapturedSupport> Intake::capture(const se::DeliveryContext &c,
                                            const ci::Item &item) const {
    if (!state_->started || !state_->lanes.astro ||
        c.source.scope != state_->lanes.astro->source.scope ||
        c.evidence_policy_ref != state_->lanes.astro->evidence_policy_ref)
        return std::optional<ci::CapturedSupport>{};
    auto plan = se::bind_capture(c, [this](auto &i) { return state_->valuation(i); });
    return std::optional{plan(item)};
}
} // namespace subathon::server::program
