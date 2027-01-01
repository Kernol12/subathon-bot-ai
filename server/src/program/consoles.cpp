// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"
#include "management_authority.hpp"
#include "provider_status.hpp"
#include "review_routes.hpp"
#include "setup_sections.hpp"
#include "streamelements_audit.hpp"
#include "streamelements_console.hpp"
#include "streamelements_setup.hpp"
#include "twitch_console.hpp"
#include "twitch_setup.hpp"
#include "writer_profile.hpp"
#include <QDir>
#include <QPointer>
#include <QScopeGuard>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <sodium.h>
#include <stdexcept>
#include <subathon/server/detail/twitch_sqlite_grant_store.hpp>
#include <subathon/server/session_clock.hpp>
#include <type_traits>
#include <unistd.h>

namespace subathon::server::program {
namespace tc = twitch_console;
namespace sc = streamelements_console;
namespace {
constexpr auto broadcaster = twitch::GrantRole::broadcaster;
constexpr auto twitchPath = "twitch.sock";
constexpr auto astroPath = "streamelements.sock";

// The elapsed time, if it is known. Safe on every thread: it only reads a running clock.
std::optional<std::uint64_t> elapsed(const ProviderIO &io) {
    const auto now = io.now().elapsed_ms;
    if (now < 0)
        return {};
    return now;
}

// All methods run on the authorization thread. GrantStore alone crosses to Qt.
struct AuthorizationWorker final : QObject,
                                   twitch::Clock,
                                   twitch::StateSource,
                                   twitch::GrantObserver,
                                   twitch::AuditPort {
    ProviderIO io;
    ConnectorSetupContext context;
    // Without setup facts, those reported last stay.
    std::function<void(std::optional<IntakePolicy::Broadcaster>, bool, provider::Grant,
                       std::optional<twitch_setup::State>)>
        changed;
    std::function<void(std::uint64_t)> endedCallback;
    // Set if the server made the callback address: after each stored link of the broadcaster.
    std::function<void()> linked;
    std::optional<std::string> user;
    bool absent = false;
    QTimer maintenance;
    twitch::Authorization auth;
    std::unique_ptr<tc::Console> console;
    // Of the attempt that a client began last, while it waits.
    std::shared_ptr<const twitch_setup::Address> address;

    AuthorizationWorker(ProviderIO ports, twitch::GrantStore &store,
                        twitch::AuthorityPort &authority, tc::Options options,
                        decltype(changed) notify)
        : io(std::move(ports)), context(options.context), changed(std::move(notify)),
          auth(io.http, *this, *this, store, authority, *this, *this),
          console(std::make_unique<tc::Console>(auth, options)) {}
    std::optional<std::uint64_t> utc_ms() override {
        auto now = io.now().utc_ms;
        if (!now || *now < 0)
            return {};
        return *now;
    }
    std::optional<std::uint64_t> elapsed_ms() override { return elapsed(io); }
    std::array<unsigned char, 32> next() override {
        std::array<unsigned char, 32> value;
        randombytes_buf(value.data(), value.size());
        return value;
    }
    void ended(twitch::GrantRole role, std::uint64_t generation) override {
        if (role != broadcaster)
            return;
        // Counts as the last report, so that the next refresh sees a renewed sign-in as a change.
        user.reset();
        absent = false;
        // Revoke the cross-thread identity before any queued writer decision.
        changed(std::nullopt, true, {}, {});
        if (endedCallback)
            endedCallback(generation);
        QTimer::singleShot(0, this, [this] { refresh(); });
    }
    void record(const twitch::AuditFact &fact) override {
        if (linked && fact.operation == twitch::Operation::link_grant && fact.role == broadcaster)
            linked();
        // The management unit already persisted its audit. Refresh after the call returns.
        QTimer::singleShot(0, this, [this] { refresh(); });
    }
    // Asks for a rebuild only if the user or the absence differs from the last report. A healthy
    // sign-in changes its generation only through ended().
    void refresh() {
        auto health = auth.health(broadcaster);
        auto value = health.state == twitch::GrantState::healthy ? health.user_id : std::nullopt;
        const bool none = linked && health.state == twitch::GrantState::absent;
        const bool rebuild = user != value || absent != none;
        user = value;
        std::optional<IntakePolicy::Broadcaster> healthy;
        if (value)
            healthy.emplace(*value, health.generation);
        absent = none;
        auto facts = auth.report(broadcaster);
        // Session declarations apply even before the driver has a connection.
        auto session = twitch_eventsub_session::Session{}.report(facts);
        facts.capabilities.features.merge(session.capabilities.features);
        const auto &missing = health.missing.values;
        changed(std::move(healthy), rebuild,
                {facts.account_consent, facts.installation,
                 std::ranges::find(missing, "bits:read") != missing.end(),
                 std::ranges::find(missing, "channel:read:subscriptions") != missing.end(),
                 facts.capabilities.features},
                setup());
    }
    // The facts of the state read; Qt keeps its own revision and last command.
    twitch_setup::State setup() {
        auto health = auth.health(broadcaster);
        const auto attempt = auth.attempt(broadcaster);
        if (attempt != twitch::AttemptState::waiting)
            address.reset();
        return {.application = auth.guidance(context).state,
                .link = health.state,
                .reason = health.reason,
                .login = std::move(health.login),
                .attempt = attempt,
                .address = address};
    }
    // One command of a client. Whatever happens, it has a result.
    std::optional<twitch::Refusal> run(const twitch::SessionBinding &session,
                                       const twitch_setup::Request &request) {
        try {
            return std::visit([&](const auto &command) { return call(session, command); }, request);
        } catch (...) {
            return twitch::Refusal::store_failed;
        }
    }
    template <class T>
    static std::optional<twitch::Refusal> refusal(const twitch::Outcome<T> &done) {
        const auto *refused = std::get_if<twitch::Refusal>(&done);
        return refused ? std::optional(*refused) : std::nullopt;
    }
    std::optional<twitch::Refusal> call(const twitch::SessionBinding &session,
                                        const twitch_setup::Application &pair) {
        return refusal(auth.submit_application(
            session, {reinterpret_cast<const char *>(pair.client_id.data()), pair.client_id_size},
            std::span(pair.client_secret).first(pair.client_secret_size), context));
    }
    std::optional<twitch::Refusal> call(const twitch::SessionBinding &session,
                                        const twitch_setup::Start &start) {
        // Made first, so that no failure can leave a new attempt with the old address.
        auto next = std::make_shared<twitch_setup::Address>();
        next->session = session;
        next->started_ms = elapsed_ms();
        auto done = auth.begin_authorization(session, broadcaster,
                                             start.replace_account
                                                 ? twitch::AuthorizationIntent::replace_account
                                                 : twitch::AuthorizationIntent::link,
                                             context);
        if (auto *text = std::get_if<std::string>(&done)) {
            next->text = std::move(*text);
            address = std::move(next);
        }
        return refusal(done);
    }
    std::optional<twitch::Refusal> call(const twitch::SessionBinding &session,
                                        const twitch_setup::Complete &pasted) {
        const std::string_view text(reinterpret_cast<const char *>(pasted.address.data()),
                                    pasted.address_size);
        // As on the console: from the first `?` (the body check found one) to the next `#`.
        const auto from = text.find('?') + 1;
        twitch::CallbackQuery query{std::string(text.substr(from, text.find('#', from) - from))};
        const auto wipe =
            qScopeGuard([&raw = query.raw_query] { sodium_memzero(raw.data(), raw.size()); });
        return refusal(auth.complete_callback(session, query));
    }
    bool listen() {
        auth.register_required_scopes(broadcaster, "EventSub",
                                      {{"bits:read", "channel:read:subscriptions"}});
        auth.start();
        if (!console->listen()) {
            console.reset();
            return false;
        }
        refresh();
        connect(&maintenance, &QTimer::timeout, this, [this] {
            auth.maintain();
            refresh();
        });
        maintenance.start(1000);
        return true;
    }
    BroadcasterGrant grant() {
        return {[this](auto scopes) {
                    auth.register_required_scopes(broadcaster, "EventSub", std::move(scopes));
                },
                [this](auto &scopes) -> twitch::Outcome<TwitchLease> {
                    auto lease = auth.acquire_user_token(broadcaster, scopes);
                    if (auto refusal = std::get_if<twitch::Refusal>(&lease))
                        return *refusal;
                    auto client = auth.guidance(context);
                    if (client.state != twitch::ApplicationState::validated || !client.client_id)
                        return twitch::Refusal::application_missing;
                    return TwitchLease{std::get<twitch::TokenLease>(std::move(lease)),
                                       *client.client_id};
                },
                [this](auto g) { return auth.lease_current(broadcaster, g); },
                [this](auto g) { auth.report_rejected(broadcaster, g); },
                [this](auto cb) { endedCallback = std::move(cb); },
                [this] { return auth.report(broadcaster); }};
    }
};
} // namespace

struct ProviderConsoles::State : QObject {
    Program::Bound bound;
    ProviderIO io;
    std::optional<chain_state::ChainStoreLimits> limits;
    ConsoleReport report;
    std::optional<CredentialKey> key;
    std::optional<CredentialValue> jwt;
    std::unique_ptr<sc::Console> stream;
    session_clock::Monitor clock{session_clock::linux_observations()}; // Qt only
    ManagementAuthority authority;
    std::unique_ptr<twitch::SqliteGrantStore> store;
    QThread thread;
    QObject worker;
    std::unique_ptr<AuthorizationWorker> authorization;
    std::unique_ptr<Intake> intake;
    // The worker invalidates the old grant before notifying Qt. A queued snapshot
    // from an earlier generation can never restore a revoked link.
    std::atomic<std::uint64_t> generation{};
    std::atomic<std::uint64_t> published{};
    provider::Snapshot snapshot;
    // The word that ended the attempts, and its channel. While it stands, intake gets no token.
    std::optional<std::pair<streamelements_astro_session::Refusal, std::string>> ended;
    // Qt only. The random first revision refuses a command from before a restart.
    twitch_setup::State twitchSetup{.revision = first_revision()};
    // Its revision counts the staged writes of clients only and is not the one of Twitch.
    using Token = streamelements_setup::Token;
    streamelements_setup::State tokenSetup{.configured = true, .revision = first_revision()};
    // The result of a command whose message to Qt failed: 1 for success, 2 and up for the refusal.
    std::atomic<int> unposted{};
    std::mutex identityMutex;
    // The user and the generation of the healthy grant, always of the same refresh.
    std::optional<IntakePolicy::Broadcaster> broadcaster;
    // The callback address in use. If the server made it, `registered` and the link decide which
    // services take part (IntakePolicy::Automatic). `registered` is Qt only.
    const std::optional<std::string> callback;
    const bool automatic;
    IntakePolicy::Registered registered;
    bool absent{}; // under identityMutex
    // Qt only (#1924). `fresh`: Twitch joined, and the next intake is the first with it. `fenced`:
    // nobody knows whether the join is stored, so nothing starts before the next server start.
    bool fresh{}, fenced{};
    bool listening{}, stopping{}, changing{}, reload{}, restart{}, grantChanged{};
    IntakeHooks hooks;
    std::vector<Intake::Drained> drained;
    State(const Program::Bound &b, ProviderIO i, decltype(limits) l, std::optional<std::string> c)
        : bound(b), io(std::move(i)), limits(l), authority(b.writer, clock),
          callback(c ? std::move(c) : b.configuration.twitch_installation_callback_url),
          automatic(callback && !b.configuration.twitch_installation_callback_url) {}

    std::optional<IntakePolicy::Broadcaster> healthy() {
        std::lock_guard lock(identityMutex);
        return broadcaster;
    }
    // The same, if Qt has handled its change (#1936). On any thread.
    std::optional<IntakePolicy::Broadcaster> announced() {
        auto link = healthy();
        return link && link->change == published ? link : std::nullopt;
    }
    // The next intake starts with another Twitch link or with another set.
    void renew() {
        snapshot.twitch = {};
        snapshot.astro = {};
        snapshot.item_gaps = 0;
        snapshot.astro_restart = false;
        snapshot.refusal.reset();
        snapshot.reported_channel.clear();
        grantChanged = true;
        update();
    }
    // The end of a join of Twitch (#1924), also during a stop.
    void joinEnded(IntakePolicy::JoinEnd end) {
        using enum IntakePolicy::JoinEnd;
        if (end == refused) {
            if (!stopping)
                qWarning("Twitch not included yet");
            return;
        }
        registered = {}; // start() reads the stored set again
        if (end == unknown) {
            fenced = true;
            return;
        }
        if (end == joined) {
            fresh = true;
            qInfo("Twitch included in this event");
        }
        if (!stopping)
            renew();
    }

    // A start that a stop overtakes ends with the drain, without `done` (#2099).
    void listen(const QStringList &args, std::function<void(ConsoleReport)> done) {
        if (stopping)
            return;
        auto i = args.indexOf("--credential-key");
        report.state = IntakeState::refused;
        report.reason = IntakeReason::key;
        if (i < 0 || i + 1 >= args.size() || args.count("--credential-key") != 1 || key)
            return done(report);
        auto path = QFile::encodeName(args[i + 1]);
        auto provisioned =
            provision({std::string_view(path.constData(), static_cast<std::size_t>(path.size()))});
        auto value = std::get_if<CredentialKey>(&provisioned);
        if (!value)
            return done(report);
        key.emplace(std::move(*value));
        if (!provider_limits_qualified(bound.writer, limits)) {
            report.reason = IntakeReason::limits;
            return done(report);
        }
        report.reason = IntakeReason::storage;
        if (automatic) {
            registered = registered_members(bound.database, bound.installation);
            if (!registered)
                return done(report);
        }
        QDir dir(bound.runtime_directory);
        if (bound.configuration.streamelements_channel_id) {
            sc::Options options{dir.filePath(astroPath), geteuid(), bound.installation, &*key};
            // Without a synchronized clock there is no sample, and std::get throws. With a saved
            // channel the token is entered only together with one (#1817).
            options.audit = [this](const SqliteWorkSession &session, bool replaced) {
                const auto saved = read_saved_sections(session, bound.installation);
                if (!saved || saved->streamelements.revision != 0)
                    throw std::runtime_error("a channel is saved");
                const auto time = std::get<SessionClockSample>(clock.sample_current());
                streamelements_audit::record(session, bound.installation, {}, replaced,
                                             time.now_utc_ms);
            };
            stream = std::make_unique<sc::Console>(bound.writer, options, [this] { replaced(); });
            if (!stream->listen())
                return done(report);
            reload = true;
        }
        auto ready = [this, done](bool ok) {
            listening = false;
            if (!ok)
                stream.reset();
            if (ok && !stopping) {
                report.state = IntakeState::admitted;
                report.reason = IntakeReason::none;
                update();
            }
            if (stopping)
                update();
            if (ok && stopping)
                return; // not a failure
            done(report);
        };
        if (!callback)
            return ready(bool(stream));
        listening = true;
        store = std::make_unique<twitch::SqliteGrantStore>(bound.writer, *key, bound.installation,
                                                           "twitch", authority);
        worker.moveToThread(&thread);
        thread.start();
        tc::Options options{dir.filePath(twitchPath), geteuid(), {callback}};
        QMetaObject::invokeMethod(
            &worker,
            [this, options, ready] {
                authorization = std::make_unique<AuthorizationWorker>(
                    io, *store, authority, options,
                    [this](auto id, bool rebuild, auto grant, auto setup) {
                        {
                            std::lock_guard lock(identityMutex);
                            if (rebuild)
                                ++generation;
                            broadcaster = std::move(id);
                            if (broadcaster)
                                broadcaster->change = generation;
                            if (rebuild)
                                absent = setup && setup->link == twitch::GrantState::absent;
                        }
                        QMetaObject::invokeMethod(
                            this,
                            [this, version = generation.load(), rebuild, grant = std::move(grant),
                             setup = std::move(setup)]() mutable {
                                if (stopping)
                                    return;
                                if (setup)
                                    keep(std::move(*setup));
                                published = version;
                                snapshot.grant = grant;
                                // A link counts only with its own report, not with an older one.
                                const bool linked = announced().has_value();
                                if (rebuild && hooks.before_healthy_update && linked)
                                    hooks.before_healthy_update();
                                // An event with both services keeps its intake (#1936).
                                if (rebuild && intake && intake->relink())
                                    snapshot.twitch = {};
                                // An event without Twitch changes only for a healthy link,
                                // which then joins it (#1924).
                                else if (rebuild && (linked || !registered || registered->empty() ||
                                                     registered->contains("twitch")))
                                    renew();
                            },
                            Qt::QueuedConnection);
                    });
                if (automatic)
                    authorization->linked = [this] {
                        std::lock_guard lock(identityMutex);
                        // The refresh comes later. Until then an event without a registered set
                        // waits for the identity.
                        absent = false;
                    };
                bool ok = authorization->listen();
                QMetaObject::invokeMethod(this, [ready, ok] { ready(ok); }, Qt::QueuedConnection);
            },
            Qt::QueuedConnection);
    }
    static std::uint64_t first_revision() {
        std::uint64_t value;
        randombytes_buf(&value, sizeof value);
        return value % (std::uint64_t{1} << 62) + 1;
    }
    // Only moves, so that on Qt nothing can throw between the delivery of a result and `settle`.
    static_assert(std::is_nothrow_move_constructible_v<twitch_setup::State> &&
                  std::is_nothrow_move_assignable_v<twitch_setup::State>);
    void keep(twitch_setup::State &&facts) noexcept {
        facts.revision = twitchSetup.revision;
        facts.command = twitchSetup.command;
        twitchSetup = std::move(facts);
    }
    bool setupReady() const { return !stopping && store && report.state == IntakeState::admitted; }
    void settle(std::optional<twitch::Refusal> refusal) {
        twitchSetup.command->running = false;
        twitchSetup.command->refusal = refusal;
    }
    // Before every state read and every command.
    void settleUnposted() {
        if (const int result = unposted.exchange(0))
            settle(result > 1 ? std::optional(twitch::Refusal(result - 2)) : std::nullopt);
    }
    // Authorization thread: brings the result and the facts read after it to Qt in one message.
    // Without the facts the former ones stay until the next refresh.
    void report_result(std::optional<twitch::Refusal> refusal) noexcept {
        bool posted = false;
        try {
            std::optional<twitch_setup::State> facts;
            try {
                facts = authorization->setup();
            } catch (...) {
            }
            posted = QMetaObject::invokeMethod(
                this,
                [this, refusal, facts = std::move(facts)]() mutable {
                    if (facts)
                        keep(std::move(*facts));
                    settle(refusal);
                },
                Qt::QueuedConnection);
        } catch (...) {
        }
        if (!posted)
            unposted = refusal ? int(*refusal) + 2 : 1;
    }
    // Accepts one command at a time (http-api-twitch-setup-v1 §2).
    std::variant<std::uint64_t, twitch_setup::Refused>
    enter(twitch::SessionBinding session, std::shared_ptr<twitch_setup::Request> request) {
        settleUnposted();
        if (!setupReady())
            return twitch_setup::Refused::unavailable;
        auto &command = twitchSetup.command;
        const auto expected =
            std::visit([](const auto &r) { return r.expected_revision; }, *request);
        if ((command && command->running) || expected != twitchSetup.revision)
            return twitch_setup::Refused::conflict;
        const auto kind = twitch_setup::Kind(request->index());
        const bool posted = QMetaObject::invokeMethod(
            &worker,
            [this, session = std::move(session), request = std::move(request)] {
                report_result(authorization->run(session, *request));
            },
            Qt::QueuedConnection);
        if (!posted)
            return twitch_setup::Refused::unavailable;
        command = {kind, true, {}};
        return ++twitchSetup.revision;
    }
    std::optional<twitch_setup::State> read(const twitch::SessionBinding &who) {
        settleUnposted();
        if (!setupReady())
            return {};
        // The authorization thread may be busy with Twitch and report late, so the attempt also
        // ends here. Its address is never copied for a reader after that.
        if (const auto &address = twitchSetup.address;
            address && twitch::attempt_expired(address->started_ms, elapsed(io))) {
            twitchSetup.attempt = twitch::AttemptState::expired;
            twitchSetup.address.reset();
        }
        auto state = twitchSetup;
        if (state.address && state.address->session != who)
            state.address.reset();
        return state;
    }
    // The four errors of a stored record that this key cannot open.
    static bool unreadable(CredentialError e) {
        using enum CredentialError;
        return e == authentication_failed || e == invalid_record || e == resource_limit ||
               e == key_unavailable;
    }
    bool tokenReady() const { return !stopping && key && report.state == IntakeState::admitted; }
    // Inside the unit of the authorized owner (http-api-streamelements-setup-v1 §2 and §6).
    streamelements_setup::Entry stage(const SqliteWorkSession &session,
                                      const streamelements_setup::Request &request,
                                      const std::string &account, std::int64_t utc_ms,
                                      std::unique_ptr<const ServerFileConfiguration> &next) {
        using streamelements_setup::Entry;
        const auto &settings = *bound.program.configuration();
        const auto &current = settings.streamelements_channel_id;
        const auto confirmed = request.confirmed();
        const bool save = !confirmed.empty();
        if (!tokenReady() || (!save && !current))
            return Entry::unavailable;
        if (request.expected_revision != tokenSetup.revision)
            return Entry::conflict;
        const auto revisions = revisions_in_force(session, bound.installation, settings);
        if (!revisions)
            return Entry::unavailable;
        if (!save && revisions->streamelements != 0)
            return Entry::conflict;
        const CredentialRepository credentials(session, *key);
        const auto scope = sc::streamelements_credential_scope(bound.installation);
        std::optional<ChannelRow> row;
        if (save && SqliteApplicationBundleStore(session).read_state()) {
            if (!current || std::holds_alternative<CredentialMissing>(credentials.load(scope)))
                return Entry::first_after_start;
            if (*current != confirmed)
                return Entry::different_after_start;
        } else if (save && !(row = next_channel(settings, revisions->streamelements, confirmed))) {
            return Entry::unavailable;
        }
        const auto put =
            credentials.stage_put(scope, std::span(request.token).first(request.token_size));
        if (const auto *error = std::get_if<CredentialError>(&put)) {
            if (!unreadable(*error))
                return Entry::unavailable;
            tokenSetup.token = Token::unreadable;
            return Entry::conflict;
        }
        streamelements_audit::record(session, bound.installation, account,
                                     std::get<CredentialStaged>(put).replaced, utc_ms);
        if (row && row->settings) {
            append_channel(session, bound.installation, *row, account, utc_ms);
            next = std::move(row->settings);
        }
        ++tokenSetup.revision;
        return Entry::staged;
    }
    // After the committed replacement of the token by the console or a client. The facts come
    // first: nothing before them can throw.
    void replaced() {
        tokenSetup.token = Token::stored;
        ended.reset();
        ++report.replacements;
        snapshot.token.reset();
        snapshot.astro.connection = ConnectorConnection::unknown;
        snapshot.refusal.reset();
        snapshot.reported_channel.clear();
        if (intake)
            intake->credential({});
        reload = true;
        update();
    }
    static Token found(const std::optional<CredentialLoadResult> &slot,
                       const SqliteWorkResult &work) {
        if (!slot || work.transaction != TransactionOutcome::committed ||
            work.error != WorkError::none || !work.value)
            return Token::unknown;
        if (const auto *error = std::get_if<CredentialError>(&*slot))
            return unreadable(*error) ? Token::unreadable : Token::unknown;
        return std::holds_alternative<CredentialMissing>(*slot) ? Token::none : Token::stored;
    }
    // Before a rebuild, from the driver itself: the published copy can be older.
    void keepWord() {
        const auto astro = intake ? intake->status().astro : std::nullopt;
        if (astro && astro->refusal && ends_attempts(*astro->refusal))
            ended.emplace(*astro->refusal, intake->reported_channel());
        if (!ended)
            return;
        snapshot.astro.connection = ConnectorConnection::disconnected;
        snapshot.refusal = ended->first;
        snapshot.reported_channel = ended->second;
    }
    // Serialize replacements with the drain. Never let the old session borrow a new key.
    void update() {
        if (grantChanged)
            keepWord();
        restart = true;
        if (changing || listening || (!stopping && report.state != IntakeState::admitted))
            return;
        changing = true;
        restart = false;
        const bool rebuild = std::exchange(grantChanged, false) && !fenced;
        if (intake && (stopping || rebuild))
            return intake->stop([this] {
                intake.reset();
                hooks.at(IntakeHooks::Step::retired);
                prepare();
            });
        prepare();
    }
    void prepare() {
        if (stopping)
            return retire();
        if (!std::exchange(reload, false))
            return start();
        jwt.reset();
        auto slot = std::make_shared<std::optional<CredentialLoadResult>>();
        auto error = bound.program.enqueue(
            [this, slot](auto ctx) -> QVariant {
                auto s = ctx.begin();
                slot->emplace(CredentialRepository(s, *key).load(
                    sc::streamelements_credential_scope(bound.installation)));
                s.commit();
                return true;
            },
            [this, slot](auto work) {
                ++report.loads;
                const auto token = found(*slot, work);
                jwt = finish_credential_load(std::move(*slot), work);
                if (!stopping && !reload) {
                    tokenSetup.token = token;
                    if (jwt || token == Token::none)
                        snapshot.token = jwt.has_value();
                }
                start();
            });
        if (error != StorageError::none) {
            report.reason = IntakeReason::storage;
            // A stop or a rebuild that waits is not lost with the token.
            if (restart || !intake)
                return start();
            changing = false;
        }
    }
    template <class Reason, class Report>
    static void collect(provider::Driver<Reason> &driver, const Report &source) {
        driver.connection = source.connector.connection;
        driver.gap = source.connector.gap;
        driver.features = source.connector.capabilities.features;
        driver.records.clear();
        driver.dropped = source.dropped;
        for (const auto &gap : source.gaps)
            driver.records.push_back({gap.reason, gap.start_utc_ms, gap.end_utc_ms, gap.open});
    }
    void publishDrivers() {
        if (!intake || stopping || changing || grantChanged)
            return;
        const auto current = intake->status();
        if (current.twitch && published == generation.load())
            collect(snapshot.twitch, *current.twitch);
        if (current.astro && snapshot.token == true) {
            const auto &astro = *current.astro;
            collect(snapshot.astro, astro);
            snapshot.item_gaps = astro.item_gaps;
            snapshot.refusal = astro.refusal;
            snapshot.reported_channel = intake->reported_channel();
            // The first interval can be evicted before the first GET.
            if (!astro.gaps.empty() &&
                astro.gaps.front().reason == streamelements_astro_session::GapReason::restart)
                snapshot.astro_restart = true;
        }
    }
    void start(bool asked = false) {
        changing = false;
        if (stopping || restart)
            return update();
        if (!intake && fenced)
            return;
        // After a join the stored set decides first (#1924). `changing` stays set until the answer,
        // so a stop or another change ends the wait.
        if (!intake && automatic && !registered && !asked) {
            changing = true;
            return read_members(
                this, bound.database, bound.installation, hooks,
                [this] { return stopping || restart; },
                [this](auto set) {
                    registered = std::move(set).value_or(IntakePolicy::Registered{});
                    start(true);
                });
        }
        auto current = [this] {
            const auto link = healthy();
            return link ? std::optional(link->user) : std::nullopt;
        };
        IntakePolicy policy{bound.installation, current, &*key, limits, {}, {}};
        policy.hooks = &hooks;
        policy.link = [this] { return announced(); };
        if (jwt && !ended)
            policy.with_jwt = [this](auto use) {
                if (jwt)
                    use(jwt->bytes());
            };
        if (intake) {
            intake->credential(std::move(policy.with_jwt));
            return publishDrivers();
        }
        if (automatic) {
            policy.automatic = [this] {
                std::lock_guard lock(identityMutex);
                return IntakePolicy::Automatic{
                    registered, broadcaster ? std::optional(broadcaster->user) : std::nullopt,
                    absent};
            };
            policy.registered = [this](auto set) { registered = std::move(set); };
            policy.joining = {policy.link, [this](auto end) { joinEnded(end); },
                              std::exchange(fresh, false)};
        }
        // Intake queues its Twitch report from start, socket and timer callbacks.
        // Queue observation behind that publication, never from a GET. Astro runs
        // on Qt and reschedules after every transition, including its first ack.
        auto publish = [self = QPointer(this)] {
            if (self)
                QMetaObject::invokeMethod(self, &State::publishDrivers, Qt::QueuedConnection);
        };
        if (store)
            policy.on_authorization_thread = [this, publish](auto call) {
                QMetaObject::invokeMethod(
                    &worker,
                    [this, call, publish] {
                        call(authorization->grant());
                        publish();
                    },
                    Qt::QueuedConnection);
            };
        auto ports = io;
        ports.socket = [this, publish](auto sink) {
            if (QThread::currentThread() != &thread)
                return io.socket(std::move(sink));
            return io.socket([sink = std::move(sink), publish](auto event) {
                sink(std::move(event));
                publish();
            });
        };
        ports.schedule = [this, publish](auto at, auto wake) {
            if (QThread::currentThread() != &thread) {
                publishDrivers();
                return io.schedule(at, std::move(wake));
            }
            io.schedule(at, [wake = std::move(wake), publish] {
                wake();
                publish();
            });
        };
        intake = std::make_unique<Intake>(bound.program, std::move(ports), std::move(policy));
        intake->enroll();
    }
    void stop(Intake::Drained done) {
        if (report.state == IntakeState::stopped)
            return done();
        drained.push_back(std::move(done));
        if (stopping)
            return;
        stopping = true;
        snapshot = {};
        stream.reset();
        if (store)
            QMetaObject::invokeMethod(
                &worker,
                [this] {
                    if (authorization) {
                        authorization->maintenance.stop();
                        authorization->console.reset();
                    }
                },
                Qt::QueuedConnection);
        update();
    }
    void retire() {
        if (!store)
            return finish();
        QMetaObject::invokeMethod(
            &worker,
            [this] {
                authorization.reset();
                worker.moveToThread(this->QObject::thread());
                QMetaObject::invokeMethod(
                    this,
                    [this] {
                        thread.quit();
                        thread.wait();
                        store.reset();
                        finish();
                    },
                    Qt::QueuedConnection);
            },
            Qt::QueuedConnection);
    }
    void finish() {
        // An accepted console write may still borrow the key after the socket closes.
        auto probe = bound.writer.run_idle_owner_work([](auto ctx) -> QVariant {
            auto s = ctx.begin();
            s.rollback();
            return {};
        });
        if (probe.error == WorkError::busy)
            return QTimer::singleShot(1, this, [this] { finish(); });
        jwt.reset();
        key.reset();
        report.state = IntakeState::stopped;
        for (auto &done : std::exchange(drained, {}))
            done();
    }
};
ProviderConsoles::ProviderConsoles(const Program::Bound &b, ProviderIO io,
                                   std::optional<chain_state::ChainStoreLimits> limits,
                                   std::optional<std::string> callback)
    : state_(std::make_unique<State>(b, std::move(io), limits, std::move(callback))) {}
ProviderConsoles::~ProviderConsoles() = default;
void ProviderConsoles::listen(const QStringList &args, std::function<void(ConsoleReport)> done) {
    state_->listen(args, std::move(done));
}
ConsoleReport ProviderConsoles::status() const { return state_->report; }
provider::Snapshot ProviderConsoles::providers() const {
    const auto &s = *state_;
    if (s.stopping || s.report.state != IntakeState::admitted)
        return {};
    auto current = s.snapshot;
    // A refused write found the record unreadable. The connection with the old token goes on, so
    // only the link is unknown and publishDrivers still follows it.
    if (s.tokenSetup.token == streamelements_setup::Token::unreadable)
        current.token.reset();
    if (s.published != s.generation.load()) {
        current.grant = {};
        current.twitch = {};
    }
    return current;
}
IntakeResult ProviderConsoles::intake() const {
    return state_->intake ? state_->intake->status() : IntakeResult{};
}
twitch_setup::Ports ProviderConsoles::setup() {
    return {[s = state_.get()](const auto &who) { return s->read(who); },
            [s = state_.get()](auto session, auto request) {
                return s->enter(std::move(session), std::move(request));
            }};
}
streamelements_setup::Ports ProviderConsoles::token_setup() {
    return {[s = state_.get()] {
                return s->tokenReady() ? std::optional(s->tokenSetup) : std::nullopt;
            },
            [s = state_.get()](const auto &session, const auto &request, const auto &account,
                               auto utc_ms, auto &next) {
                return s->stage(session, request, account, utc_ms, next);
            },
            [s = state_.get()] { s->replaced(); }};
}
api_negotiation::Reply ProviderConsoles::review(const review::Call &call) {
    return review::answer(call, [s = state_.get()] {
        return s->intake && !s->stopping && !s->changing ? s->intake->idle_rules() : nullptr;
    });
}
void ProviderConsoles::stop(Intake::Drained done) { state_->stop(std::move(done)); }
IntakeHooks &ProviderConsoles::hooks() { return state_->hooks; }
void ProviderConsoles::on_authorization_thread(std::function<void(twitch::Authorization &)> call) {
    QMetaObject::invokeMethod(
        &state_->worker,
        [s = state_.get(), call = std::move(call)] { call(s->authorization->auth); },
        Qt::QueuedConnection);
}

std::variant<Inert, std::optional<int>> provider_client(const QStringList &args, int fd,
                                                        std::ostream &out) {
    using Command = tc::Command;
    if (args.size() != 3 || args[1] != "--runtime-directory" || args[2].isEmpty() ||
        args[2].contains(QChar::Null))
        return std::optional<int>{};
    QDir dir(args[2]);
    if (args[0] == "streamelements-jwt")
        return std::optional{sc::run_client(dir.filePath(astroPath), fd, out)};
    for (auto [name, command] : {std::pair{"twitch-application", Command::application},
                                 {"twitch-link", Command::link},
                                 {"twitch-complete", Command::complete},
                                 {"twitch-status", Command::status}})
        if (args[0] == name)
            return std::optional{tc::run_client(dir.filePath(twitchPath), command, fd, out)};
    return std::optional<int>{};
}
} // namespace subathon::server::program
