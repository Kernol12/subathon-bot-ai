// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1469, revision 1. Private to the server program. Synthetic controls replace
// external ports only. Inert distinguishes a tests-stage stub from an owner refusal.
#include "program.hpp"
#include <set>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/connector_intake_start.hpp>
#include <subathon/server/credential_storage.hpp>
#include <subathon/server/financial_refund_application.hpp>
#include <subathon/server/reviewed_credit.hpp>
#include <subathon/server/rule_intake_handover.hpp>
#include <subathon/server/streamelements_astro_session.hpp>
#include <subathon/server/streamelements_hold_owner.hpp>
#include <subathon/server/twitch_eventsub_session.hpp>
#include <subathon/server/websocket_client.hpp>

namespace subathon::server::program {
namespace chain_state = rule_chain_state;
struct Inert {};
template <class T> using Answer = std::variant<Inert, std::optional<T>>;
using Groups = std::vector<chain_state::StagedGroup>;
using OperationReader = std::function<std::optional<Groups>(
    const SqliteWorkSession &, const std::string &, const std::string &)>;

// S7. No group to release and no dispatch. Read all groups of this exact operation
// in queue order, including decided ones. A missing reader holds the chain.
// #1771: stage() records the milestones that the unit reached (sqlite-milestone-target-edits-v1
// revision 3) and returns no group. The damage that step 1 of its application origin names throws
// and fails the work. staged() and uncertified_roots() leave out exactly these released groups
// without actions.
class ProgramMilestones final : public chain_state::MilestonePort {
  public:
    ProgramMilestones();
    explicit ProgramMilestones(OperationReader);
    [[nodiscard]] std::optional<Groups> planned() const;
    Groups stage(const SqliteWorkSession &, const chain_state::chain::EventBinding &) override;
    std::optional<chain_state::GroupState> state(const SqliteWorkSession &,
                                                 const std::string &) override;
    std::optional<Groups> staged(const SqliteWorkSession &, const std::string &,
                                 const std::string &) override;
    // One statement for the whole installation. Only for the program's own reader: any other or a
    // missing one cannot tell, so each chain is then asked through staged().
    std::optional<std::vector<std::string>> uncertified_roots(const SqliteWorkSession &,
                                                              const std::string &) override;
    // Verify the immutable Start R and targets, one score and <=64 targets in the same read.
    // The prefix is the stored history. Only without any does G2 derive it.
    Answer<core::MilestoneProgressionData>
    progress(const SqliteWorkSession &, const ServerFileConfiguration &,
             std::string_view started_configuration_ref) const;

  private:
    OperationReader read_;
    bool own_reader_ = false;
};

// #1577, #1576: a foreign amount in the file currency, exactly, at these verified rates. `missing`:
// they have no such pair. `refused`: they have it, but the value passes a limit of what is stored.
struct RecordedValue {
    enum class State { missing, refused, valued } state;
    core::PlanValuation valuation{};
};
[[nodiscard]] RecordedValue value_at(const core::EffectiveRateSnapshot &,
                                     const core::ReceiptMoney &, const std::string &currency);

// #1944: the arrival takes the configuration and the context of the newest save of a running event.
// Before the first one it stays as it is. For OwnerInputs::bind_arrival.
void bind_arrival(const Program &, core::ReceiptArrival &);
// #1944: the arrivals of the rule host. A new child or release takes the rules in force at its own
// admission, each by `author`. Borrows the program.
[[nodiscard]] rule_intake::Arrivals make_rule_arrivals(Program &, std::string installation,
                                                       std::string author);

struct RuleEntry {
    chain_state::ChainRefusal status;
    // Present only after checking both retained documents and projecting this head.
    std::optional<RuleCreditCut> cut;
    std::string file_ref;
};
struct RuleReview {
    std::optional<std::vector<chain_state::HeldItem>> held;
    std::optional<std::vector<chain_state::Audit>> audits;
    std::optional<std::vector<chain_state::Notice>> notices;
    std::optional<chain_state::ChainRows> rows;
};
using RuleTurn = std::variant<Inert, chain_state::Turn>;
// Qt owner thread. Borrow the program until drained. Defer start through
// clock entry and wait for writer idle before each host call. One turn per
// wake, no retries beyond the host's own policy. Review only between turns.
class RulePorts final {
  public:
    RulePorts(Program &, std::string installation, std::string author, ProgramMilestones = {},
              chain_state::ChainStoreLimits = {});
    ~RulePorts();
    void start(std::function<void(RuleEntry)>);
    // An unpaused turn first releases the receipts that a pause stopped (#1783).
    void drive_one(std::function<void(RuleTurn)>);
    // Whether such receipts wait for the end of the pause.
    [[nodiscard]] bool has_paused() const;
    std::variant<Inert, RuleReview> review(std::optional<chain_state::chain::ChainKey> = {}) const;
    // Only the held work, for every idle turn. The other lists grow with all stored chains (#1622).
    [[nodiscard]] RuleReview held() const;
    Answer<RuleCreditCut> credit_cut(const SqliteWorkSession &, const ApplicationStateSnapshot &);
    [[nodiscard]] reviewed_credit::Preview preview_review(const reviewed_credit::Request &,
                                                          const SessionLookupRequest &,
                                                          reviewed_credit::Reviewer *);
    // #1677: the same for each request in this order, in the caller's read. Each starts from the
    // state that the ready Accepts before it would leave. Nothing is stored. Throws if one of them
    // would be denied or unavailable, and the reviewer then knows why.
    [[nodiscard]] std::vector<reviewed_credit::Preview>
    preview_reviews(const SqliteWorkSession &, std::span<const reviewed_credit::Request>,
                    const SessionLookupRequest &, reviewed_credit::Reviewer *);
    // One final Reject (#1610) or Accept (#1619), or the stored answer of its key. Between turns,
    // like the preview. Only the review service (#1681) passes `credited`. It gets whether a credit
    // was committed, however the call ended. A free key whose pair another key has decided is then
    // conflict, once that record is verified and may be disclosed. Without it: unavailable.
    [[nodiscard]] reviewed_credit::DecisionReply
    decide_review(const reviewed_credit::DecisionRequest &, const SessionLookupRequest &,
                  reviewed_credit::Reviewer *, bool *credited = nullptr);
    // The open first attempt of one held contribution and its Resume (#1611). Between turns too.
    [[nodiscard]] reviewed_credit::ResumeReply review_attempt(const ApplicationPrincipalBinding &,
                                                              reviewed_credit::Selector,
                                                              const SessionLookupRequest &,
                                                              reviewed_credit::Reviewer *);
    [[nodiscard]] reviewed_credit::ResumeReply resume_review(const reviewed_credit::ResumeRequest &,
                                                             const SessionLookupRequest &,
                                                             reviewed_credit::Reviewer *);
    // The Resume of the review service: as resume_review, and also for the first automatic credit
    // of an original (#1847). That one gets no decision. After its acknowledged closure the
    // callback of on_credit_resumed runs once, and the server credits it in a later turn.
    [[nodiscard]] reviewed_credit::ResumeReply resume_owned(const reviewed_credit::ResumeRequest &,
                                                            const SessionLookupRequest &,
                                                            reviewed_credit::Reviewer *);
    void on_credit_resumed(std::function<void()>);
    // For the review service (#1681). One held original with its first attempts, in the caller's
    // read. Throws on anything that is not verified, and always once the reviews have stopped.
    struct Held {
        rule_intake::Arrivals::Paused original;
        chain_state::FirstAttempts attempts;
        bool automatic{}; // in phase 2, so the server credits it by itself
    };
    [[nodiscard]] Held held_original(const SqliteWorkSession &, std::string_view installation,
                                     reviewed_credit::Selector) const;
    // As held_original, or in phase 2 one original of an automatic credit.
    [[nodiscard]] Held owned_original(const SqliteWorkSession &, std::string_view installation,
                                      reviewed_credit::Selector) const;
    // The known stop of each given automatic original, in their order (#1986). Leaves out one with
    // an open attempt or without a stop. It proves that each has no credit, and throws otherwise,
    // also for an empty list without a running rule host. Changes nothing.
    struct Stopped {
        reviewed_credit::Selector subject;
        std::string provider;
        chain_state::FirstStop reason{};
    };
    [[nodiscard]] std::vector<Stopped>
    known_stops(const SqliteWorkSession &, std::string_view installation,
                std::span<const reviewed_credit::Selector>) const;
    [[nodiscard]] bool stopped() const;
    // For a refund of credited support (#2029). Use one verified cut for refund comparison and
    // application on the same head. Stop the host on an uncertain or abnormally committed command.
    // No cut: the clock or its pause state is not available. The caller adds the owner's choice.
    struct RefundCut {
        LiveFinancialRefundFacts facts;
        core::TimerState timer; // as observed
        core::PauseReasons pause;
    };
    [[nodiscard]] std::optional<RefundCut> refund_cut(const SqliteWorkSession &,
                                                      const ApplicationStateSnapshot &,
                                                      const std::string &installation) const;
    std::optional<reviewed_credit::DecisionStatus> broken(const SqliteWorkResult &);
    // After a committed credit: the live clock, then the milestone progress from the reader, both
    // within this call. Whether both reads worked.
    [[nodiscard]] bool reread(SqliteReader &) const;

  private:
    // Synthetic owner facts for otherwise unreachable holds and publication proposals.
    // Additive only. No substitution for selection, authority or the real trial.
    // interrupt throws once inside the decision's work: consent before the first write, commit
    // after the acknowledged COMMIT, each other step directly after its own write.
    // `at` runs at every step of an attempt or a Resume and may throw there. It gets the session
    // of an open transaction, else null:
    //   attempt, closure, resume   the row is written, before its COMMIT
    //   attempted, closed, resumed directly after the acknowledged COMMIT, in the same work
    //   between, closing           the writer is idle before the work or before the closure
    //   prepared                   the second check matched, before any write of the work
    //   credited                   every row of the work is written, before its COMMIT
    //   published                  directly after the acknowledged COMMIT, in the same work
    //   finishing                  the writer is idle after a normal COMMIT of the work, before
    //                              the rule host finishes its unit
    //   resuming                   every check of the Resume passed, before its write
    friend struct ReviewFixture;
    struct TrialInputs {
        bool recovery{}, repeated{}, financial{};
        std::optional<std::string> ordinary_version;
        enum class Proposal { none, group, unknown, generated } proposal{};
        enum class Step {
            none,
            consent,
            patch,
            work,
            entry,
            cursor,
            commit,
            attempt,
            attempted,
            between,
            prepared,
            credited,
            published,
            finishing,
            closing,
            closure,
            closed,
            resuming,
            resume,
            resumed
        } interrupt{};
        std::function<void(Step, const SqliteWorkSession *)> at{};
        // Consent that only the second check of an attempt meets.
        std::optional<reviewed_credit::Basis> recheck{};
    } extra_;
    // The three transactions of an Accept (#1611, #1619). Each stage keeps the writer's own report.
    // Without `decision` nothing is published and the work always rolls back: only tests ask so.
    // With it a match is credited, and it gets the stored decision of an applied or repeated.
    struct Attempted {
        struct Stage {
            TransactionOutcome transaction{};
            WorkError error{};
            bool operator==(const Stage &) const = default;
        };
        reviewed_credit::DecisionStatus status{};
        std::optional<reviewed_credit::Details> details{}; // stale, held and finished only
        // Of a normally committed attempt. Empty when the answer is denied or unavailable.
        std::string unit{};
        bool prepared{}; // the second check matched in the work
        Stage attempt{}, work{}, closure{};
    };
    Attempted attempt_review(const reviewed_credit::DecisionRequest &, const SessionLookupRequest &,
                             reviewed_credit::Reviewer *,
                             std::optional<reviewed_credit::StoredDecision> *decision = nullptr,
                             bool rivals = false);
    struct State;
    struct Deciding;
    struct Projected;
    // The one evaluation of preview, decision and both checks of an attempt on a borrowed session.
    // Empty for a malformed request. With a Deciding it answers a used key before any selection.
    // With a Projected it starts from that state and leaves there what a ready Accept changes.
    using Evaluation = std::function<reviewed_credit::Preview(const SqliteWorkSession &)>;
    Evaluation evaluation(const reviewed_credit::Request &, const SessionLookupRequest &,
                          reviewed_credit::Reviewer *, Deciding * = nullptr, Projected * = nullptr);
    // The Resume of one unit, or without `asked` the lookup of the open one. `find` reads it.
    reviewed_credit::ResumeReply
    recover(const ApplicationPrincipalBinding &, reviewed_credit::Selector,
            const SessionLookupRequest &, reviewed_credit::Reviewer *,
            const reviewed_credit::ResumeRequest *asked = nullptr,
            decltype(&RulePorts::held_original) find = &RulePorts::held_original);
    void reached(TrialInputs::Step, const SqliteWorkSession * = nullptr) const;
    std::unique_ptr<State> state_;
};

// All calls, including the socket sink and grant callbacks, run on the
// authorization thread. Hand off only owned deliveries to the writer.
struct TwitchLease {
    twitch::TokenLease token;
    std::string client_id;
};
struct BroadcasterGrant {
    std::function<void(twitch::ScopeSet)> register_scopes;
    std::function<twitch::Outcome<TwitchLease>(const twitch::ScopeSet &)> acquire;
    std::function<bool(std::uint64_t)> current;
    std::function<void(std::uint64_t)> reject;
    std::function<void(std::function<void(std::uint64_t)>)> observe_end;
    std::function<ConnectorReport()> report;
};
struct ProviderIO {
    std::function<std::unique_ptr<websocket_client::Port>(
        std::function<void(websocket_client::Event)>)>
        socket;
    twitch::HttpPort &http;
    std::function<twitch_eventsub_session::Now()> now;
    // One absolute elapsed deadline, replacing any prior wake. Empty cancels.
    std::function<void(std::optional<std::int64_t>, std::function<void()>)> schedule;
};
struct TwitchBinding {
    connector_intake::Selection active;
    bool resumed;
    std::string configuration, modifier_context;
};
struct TwitchReport {
    ConnectorReport connector;
    std::vector<twitch_eventsub_session::GapRecord> gaps;
    std::uint64_t dropped;
    std::optional<std::uint64_t> generation;
    std::optional<bool> stream_online;
};
class TwitchDriver final {
  public:
    using Delivery = std::function<void(connector_intake::Selection, connector_intake::Item,
                                        core::ReceiptArrival)>;
    TwitchDriver(ProviderIO, BroadcasterGrant, TwitchBinding, Delivery);
    ~TwitchDriver();
    void start();
    void on_event(websocket_client::Event);
    void tick();
    void stop();
    std::variant<Inert, TwitchReport> report() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

// Tests only (#1924). The program sets none of them, and an empty one changes nothing. On Qt.
struct IntakeHooks {
    using Resume = std::function<void()>;
    // A StreamElements delivery has ended, the consoles have released a drained intake, and a
    // join of Twitch is about to be submitted.
    enum class Step { delivered, retired, joining };
    std::function<void(Step)> reached{};
    // A change to a healthy Twitch sign-in is here, and the rebuild is not decided yet.
    std::function<void()> before_healthy_update{};
    // The rules have started. The recovery of stored work goes on with the call of Resume.
    std::function<void(Resume)> before_recovery{};
    // The first idle turn is here, and whether Twitch joins is not decided yet.
    std::function<void()> before_first_idle{};
    // True: this read of the registered set fails, after a refused join or for the next intake.
    std::function<bool()> read_fails{};
    // A Twitch delivery is on Qt: not checked yet, or checked and not written yet (#1936). It goes
    // on with the call of Resume, and nothing waits for it.
    std::function<void(bool checked, Resume)> before_delivery{};
    // A live check of a Twitch delivery has passed, before or in a transaction (#1936). This cannot
    // change its answer.
    std::function<void()> live_passed{};
    connector_intake::StartupFaults join{};
    void at(Step step) const {
        if (reached)
            reached(step);
    }
    bool fails() const { return read_fails && read_fails(); }
};
inline const IntakeHooks no_hooks{};

// For the first running version, the installation operator's explicit provider setup and the
// matching configured source authorize only registration, first activation, inspection for
// recovery, live intake and resume for that installation and source. Bind the enrolled, provisioned
// owner as execution account and single rule author. Require the same current enabled account and
// selected source on every decision. No import, gap, enrollment, manual acceptance or application
// right follows. Rule execution independently requires current USE and GRANT.

// All policy inputs come from trusted startup. Read the broadcaster from the
// current grant, the channel and callback from the program's validated file.
// No registration until every identity that takes part is known. An acknowledged
// replacement retires the old connection, never the lane's activation. The key and
// everything that the callbacks use must live until the intake has drained.
struct IntakePolicy {
    std::string installation;
    std::function<std::optional<std::string>()> broadcaster;
    const CredentialKey *key = nullptr;
    std::optional<chain_state::ChainStoreLimits> limits;
    // Borrow the current JWT only while constructing a subscribe effect.
    using Use = std::function<void(std::span<const unsigned char>)>;
    std::function<void(Use)> with_jwt;
    std::function<void(std::function<void(BroadcasterGrant)>)> on_authorization_thread;
    // Stable identifiers of a trusted enrollment, never authority. Recheck
    // the full cohort and the execution principal even on an offline resume.
    struct Enrollment {
        connector_intake::StartupConfiguration configuration;
        QByteArray registry_revision, activation_ref;
    };
    std::optional<Enrollment> enrollment{};
    // Set if the server made the Twitch callback address (#1844): Twitch takes part only if this
    // says so. With an address in the file it always does. On Qt only.
    // The providers of the registered set: empty before the registration, no value while unknown.
    using Registered = std::optional<std::set<QByteArray>>;
    struct Automatic {
        Registered registered;
        std::optional<std::string> user; // the healthy broadcaster
        bool absent = false;             // a finished load found no link
        // A registered set decides alone. Before that only a known missing link leaves it out.
        bool needs(const QByteArray &provider) const {
            return registered->empty() ? !absent : registered->contains(provider);
        }
    };
    std::function<Automatic()> automatic{};
    std::function<void(Registered)> registered{}; // after the first registration
    // A healthy link: the user, the generation of the stored grant, and the number of the change
    // that brought it. The same user and grant after an interruption are another link.
    struct Broadcaster {
        std::string user;
        std::uint64_t generation;
        std::uint64_t change = 0;
        bool operator==(const Broadcaster &) const = default;
    };
    // The healthy link that Qt knows, on any thread (#1936). Nothing during a change. Without this
    // `broadcaster` decides, on Qt.
    std::function<std::optional<Broadcaster>()> link{};
    // Only the consoles set it, together with `automatic` (#1924). Twitch then joins an event that
    // runs with StreamElements alone: once, at the first idle turn and before anything connects.
    enum class JoinEnd { refused, joined, known, unknown };
    struct Joining {
        // Only a link whose notification Qt has handled. It leads to one attempt, not to a second
        // one when the notification comes.
        std::function<std::optional<Broadcaster>()> healthy;
        // Before the intake ends its drive. Only after `refused` it goes on.
        std::function<void(JoinEnd)> ended;
        bool fresh = false; // the intake directly after the join: Twitch is new, not resumed
    } joining{};
    const IntakeHooks *hooks = &no_hooks; // of the owner of the intake, read at each use
};

// The providers of the registered set in the store. No value if it cannot be read.
[[nodiscard]] IntakePolicy::Registered registered_members(const QString &database,
                                                          const std::string &installation);
// #1924. The same for `done`, but a failed read is repeated about once a second on Qt, never two at
// a time. When `over` is true at a repeat, or `owner` is gone, it ends. `done` then gets no answer,
// or is not called. An answer without a set is a set that this program did not write.
void read_members(QObject *owner, const QString &database, const std::string &installation,
                  const IntakeHooks &, std::function<bool()> over,
                  std::function<void(std::optional<IntakePolicy::Registered>)> done);

struct LaneSet {
    connector_intake::StartupConfiguration configuration;
    connector_intake::StartupProjection activation;
    std::optional<TwitchBinding> twitch;
    std::optional<streamelements_intake::DeliveryContext> astro;
};

// Check the installation, retained R, enrollment, provisioning and enabled
// owner in-session. Sessionless decisions open a fresh reader on Qt. Missing
// facts fail closed. The grant identity must still match the activated lane,
// until keep(): then the lanes stay without it, and the intake itself checks the
// link of every Twitch delivery (#1936).
class IntakeAuthority final : public connector_intake::StartupAuthority {
  public:
    // Only `joins` permits the write of a join, to policy 3 (#1924). It gives the user who is
    // healthy now, and a join that is already stored is answered for that user only.
    IntakeAuthority(QString database, IntakePolicy, ServerFileConfiguration, const LaneSet &,
                    std::function<IntakePolicy::Automatic()> joins = {});
    ~IntakeAuthority() override;
    void keep(QList<connector_intake::Scope> pair);
    connector_intake::StartupDecision
    resolve(const SqliteWorkSession &, const connector_intake::StartupAuthorityRequest &) override;
    std::variant<Inert, connector_intake::Authorization>
    current(connector_intake::Action, const connector_intake::Scope &) const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

struct AstroReport {
    ConnectorReport connector;
    std::vector<streamelements_astro_session::GapRecord> gaps;
    std::uint64_t dropped, retired, item_gaps;
    std::optional<streamelements_intake::DeliveryAdmission> admission;
    std::optional<streamelements_intake::DeliveryOutcome> terminal;
    std::uint64_t completions;
    std::optional<streamelements_astro_session::Refusal> refusal;
};
class AstroDriver final {
  public:
    using Delivery = std::function<streamelements_intake::DeliveryAdmission(
        streamelements_intake::DeliveryContext, std::string_view, std::uint64_t,
        const streamelements_astro::AcknowledgedRoute &, streamelements_astro::CoverageJournal &,
        streamelements_intake::DeliveryCompletion)>;
    AstroDriver(ProviderIO, streamelements_intake::DeliveryContext, bool resumed,
                decltype(IntakePolicy::with_jwt), Delivery);
    ~AstroDriver();
    void start();
    void on_event(websocket_client::Event);
    void tick();
    void stop();
    std::variant<Inert, AstroReport> report() const;
    // Session::reported_channel, on Qt only. No report carries it.
    const std::string &reported_channel() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

enum class IntakeState { inert, waiting, refused, admitted, committed, held, unknown, stopped };
enum class IntakeReason { none, missing_identity, source_changed, authority, key, limits, storage };
struct IntakeResult {
    IntakeState state{IntakeState::inert};
    IntakeReason reason{};
    std::optional<connector_intake::Selection> lane;
    std::optional<LaneSet> lanes;
    std::optional<connector_intake::IntakeOutcome> intake;
    RuleTurn turn;
    std::optional<RuleReview> review;
    std::optional<TwitchReport> twitch;
    std::optional<AstroReport> astro;
};

// Qt owns all writer turns. Enroll at the provider gate. Drive through
// acknowledged activation and pending work to idle or a visible blocker.
// Snapshot status on Qt, including the last provisional and terminal reports.
class Intake final {
  public:
    using Completion = std::function<void(IntakeResult)>;
    using Drained = std::function<void()>;
    Intake(Program &, ProviderIO, IntakePolicy);
    ~Intake();
    void enroll();
    void drive(Completion);
    void stop(Drained);
    IntakeResult status() const;
    // The started rule host between turns (#1681). Null before its start, with neither a
    // linked Twitch nor an active StreamElements lane (#1847), and while a turn, a delivery, a stop
    // or an unavailable clock is in the way. The connection
    // does not matter. Connects nothing and starts nothing. Valid only within the caller's own
    // turn.
    [[nodiscard]] RulePorts *idle_rules() const;
    // The callback destination for owned EventSub deliveries on Qt.
    void receive(connector_intake::Selection, connector_intake::Item, core::ReceiptArrival,
                 Completion);
    std::variant<Inert, connector_intake::DisjointnessVerdict>
    validate(const connector_intake::Selection &, const connector_intake::Item &) const;
    // The same producer used by deliver, with the resolved setting (possibly
    // absent) frozen at the dispatch boundary. No persistence in this call.
    Answer<connector_intake::CapturedSupport>
    capture(const streamelements_intake::DeliveryContext &, const connector_intake::Item &) const;
    // #1924. Adds Twitch to an event that runs with StreamElements alone, in one transaction, if
    // the server made the callback address. On Qt, while nothing is connected. `old` are the lanes
    // of the event and `healthy` is the link that the caller found healthy. The key and everything
    // that the callbacks of the policy use must live until the completion. An error returned here
    // means that there is no completion. Without a result a refused admission, a work that did
    // not start or a rollback has written nothing. After any other end without a result the
    // store must be read again with a new writer. No answer permits a connection.
    using Broadcaster = IntakePolicy::Broadcaster;
    [[nodiscard]] static StorageError join(Program &, IntakePolicy, LaneSet old,
                                           Broadcaster healthy, connector_intake::StartupCompletion,
                                           connector_intake::StartupFaults = {});

  private:
    friend class ProviderConsoles;
    // Revoke access before loading an acknowledged replacement on Qt.
    void credential(decltype(IntakePolicy::with_jwt));
    // The Twitch link has changed. True if both services take part: then only Twitch follows it
    // and StreamElements goes on (#1936). Otherwise the intake must be replaced.
    bool relink();
    // For the owner's provider status on Qt; empty without a driver.
    std::string reported_channel() const;
    friend class RulePorts;
    static SqliteWriter &writer(Program &p) { return p.writer_; }
    static detail::LiveClock &clock(Program &p) { return *p.clock_; }
    struct State;
    std::unique_ptr<State> state_;
};

// Trusted startup supplies the optional key path. Keep authorization and
// Twitch HTTP on a dedicated thread and credential work on the Qt writer.
// Stop admission and drain both before returning the borrowed writer.
struct ConsoleReport {
    IntakeState state{IntakeState::inert};
    IntakeReason reason{};
    std::uint64_t loads{}, replacements{};
};
namespace provider {
struct Snapshot;
}
namespace twitch_setup {
struct Ports;
}
namespace streamelements_setup {
struct Ports;
}
namespace review {
struct Call;
}
class ProviderConsoles final {
  public:
    ProviderConsoles(const Program::Bound &, ProviderIO,
                     std::optional<chain_state::ChainStoreLimits>,
                     std::optional<std::string> callback = {});
    ~ProviderConsoles();
    void listen(const QStringList &arguments, std::function<void(ConsoleReport)>);
    ConsoleReport status() const;
    provider::Snapshot providers() const;
    IntakeResult intake() const; // Qt only, the state of the running intake
    // Qt only (#1573, #1652). The ports are valid while this object lives.
    twitch_setup::Ports setup();
    streamelements_setup::Ports token_setup();
    // Qt only (#1330). Answers one review request with the rule host of the running intake.
    api_negotiation::Reply review(const review::Call &);
    void stop(Intake::Drained);

  private:
    friend struct SwitchFixture; // tests only: the hooks and a call on the authorization thread
    IntakeHooks &hooks();
    void on_authorization_thread(std::function<void(twitch::Authorization &)>);
    struct State;
    std::unique_ptr<State> state_;
};
std::variant<Inert, std::optional<int>> provider_client(const QStringList &arguments, int input_fd,
                                                        std::ostream &out);
} // namespace subathon::server::program
