// SPDX-License-Identifier: GPL-3.0-or-later
// CORE-009 T1: split stream and client pause lanes (#1133). One test per frozen oracle
// row P01-P24 (examples-b9d7e177.md); expected snapshots are copied from that oracle.
// E01/E02 compare both lane orders with the reviewed combined observe_pause_signals,
// which is the oracle for equivalence.
//
// P07 (caller obligation, no test; R1133C-9): with neither a stream nor a client fact,
// the caller calls no lane and the PauseState is retained unchanged (r3 l.33). Nothing
// in core can observe a call that is not made, so it cannot be expressed as a test.
#include <gtest/gtest.h>
#include <limits>
#include <optional>
#include <stdexcept>
#include <subathon/core/pause_policy.hpp>
#include <vector>

namespace {
using namespace subathon::core;
using enum PauseReason;
using std::nullopt;

void expect_snapshot(const PauseState &actual, const PauseState &expected) {
    EXPECT_EQ(actual.reasons, expected.reasons);
    EXPECT_EQ(actual.stream_offline_pending_ms, expected.stream_offline_pending_ms);
    EXPECT_EQ(actual.client_disconnect_pending_ms, expected.client_disconnect_pending_ms);
    EXPECT_EQ(actual.stream_unknown_pending_ms, expected.stream_unknown_pending_ms);
    EXPECT_EQ(actual.stream_unknown_notice, expected.stream_unknown_notice);
}

PauseConfig delays(std::int64_t offline, std::int64_t client,
                   std::optional<std::int64_t> unknown = nullopt) {
    return {offline, client, unknown};
}

const PauseConfig defaults = delays(30'000, 30'000);

TEST(PausePolicyLanesAcceptance, P01FirstStreamFactStartsAtZero) {
    expect_snapshot(observe_stream_signal({}, defaults, {0, StreamStatus::Offline}),
                    {.reasons = {}, .stream_offline_pending_ms = 0});
}

TEST(PausePolicyLanesAcceptance, P02FirstClientFactStartsAtZero) {
    expect_snapshot(observe_client_signal({}, defaults, {0, ClientConnectivity::Disconnected}),
                    {.reasons = {}, .client_disconnect_pending_ms = 0});
}

TEST(PausePolicyLanesAcceptance, P03ZeroOfflineDelayPausesAtFirstCut) {
    expect_snapshot(observe_stream_signal({}, delays(0, 30'000), {0, StreamStatus::Offline}),
                    {.reasons = {StreamOffline}});
}

TEST(PausePolicyLanesAcceptance, P04ZeroClientDelayPausesAtFirstCut) {
    expect_snapshot(
        observe_client_signal({}, delays(30'000, 0), {0, ClientConnectivity::Disconnected}),
        {.reasons = {DesignatedClientDisconnected}});
}

TEST(PausePolicyLanesAcceptance, P05ZeroUnknownTimeoutPausesAtFirstCut) {
    expect_snapshot(
        observe_stream_signal({}, delays(30'000, 30'000, 0), {0, StreamStatus::Unknown}),
        {.reasons = {StreamStatusUnknown}, .stream_unknown_notice = true});
}

TEST(PausePolicyLanesAcceptance, P06UnknownStreamLeavesAbsentClientLaneUntouched) {
    const PauseState state{.reasons = {Manual}, .client_disconnect_pending_ms = 900};
    expect_snapshot(
        observe_stream_signal(state, defaults, {500, StreamStatus::Unknown}),
        {.reasons = {Manual}, .client_disconnect_pending_ms = 900, .stream_unknown_notice = true});
}

TEST(PausePolicyLanesAcceptance, P08StreamContinuityLossClearsPendingOnly) {
    const PauseState state{.reasons = {Manual}, .stream_offline_pending_ms = 900};
    expect_snapshot(clear_pause_signal_pending(state, PauseSignalLane::Stream),
                    {.reasons = {Manual}});
}

TEST(PausePolicyLanesAcceptance, P09StreamContinuityLossKeepsCauseAndNotice) {
    const PauseState state{.reasons = {StreamOffline},
                           .stream_unknown_pending_ms = 400,
                           .stream_unknown_notice = true};
    expect_snapshot(clear_pause_signal_pending(state, PauseSignalLane::Stream),
                    {.reasons = {StreamOffline}, .stream_unknown_notice = true});
}

TEST(PausePolicyLanesAcceptance, P10ClientContinuityLossIsLaneScoped) {
    const PauseState state{.stream_offline_pending_ms = 300, .client_disconnect_pending_ms = 900};
    expect_snapshot(clear_pause_signal_pending(state, PauseSignalLane::Client),
                    {.reasons = {}, .stream_offline_pending_ms = 300});
}

// The C06 shape: historical pending values with established causes and the notice.
const PauseState c06_state{.reasons = {Manual, StreamOffline},
                           .client_disconnect_pending_ms = 900,
                           .stream_unknown_pending_ms = 400,
                           .stream_unknown_notice = true};

TEST(PausePolicyLanesAcceptance, P11RestartClearsAllPendingKeepsCausesAndNotice) {
    expect_snapshot(clear_pause_pending_at_restart(c06_state),
                    {.reasons = {Manual, StreamOffline}, .stream_unknown_notice = true});
}

TEST(PausePolicyLanesAcceptance, P12RestartThenFreshOfflineStartsFromZero) {
    const auto config = delays(3'000, 30'000);
    auto state =
        clear_pause_pending_at_restart({.reasons = {Manual}, .stream_offline_pending_ms = 900});
    state = observe_stream_signal(state, config, {0, StreamStatus::Offline});
    expect_snapshot(state, {.reasons = {Manual}, .stream_offline_pending_ms = 0});
    state = observe_stream_signal(state, config, {2'100, StreamStatus::Offline});
    expect_snapshot(state, {.reasons = {Manual}, .stream_offline_pending_ms = 2'100});
    state = observe_stream_signal(state, config, {899, StreamStatus::Offline});
    expect_snapshot(state, {.reasons = {Manual}, .stream_offline_pending_ms = 2'999});
    state = observe_stream_signal(state, config, {1, StreamStatus::Offline});
    expect_snapshot(state, {.reasons = {Manual, StreamOffline}});
}

TEST(PausePolicyLanesAcceptance, P13WithoutRestartClearOldPendingPausesEarly) {
    const PauseState state{.reasons = {Manual}, .stream_offline_pending_ms = 900};
    expect_snapshot(
        observe_stream_signal(state, delays(3'000, 30'000), {2'100, StreamStatus::Offline}),
        {.reasons = {Manual, StreamOffline}});
}

TEST(PausePolicyLanesAcceptance, P14RestartUnknownThenFreshOffline) {
    const auto config = delays(3'000, 30'000);
    auto state =
        clear_pause_pending_at_restart({.reasons = {Manual}, .stream_offline_pending_ms = 900});
    expect_snapshot(state, {.reasons = {Manual}});
    state = observe_stream_signal(state, config, {0, StreamStatus::Unknown});
    expect_snapshot(state, {.reasons = {Manual}, .stream_unknown_notice = true});
    state = observe_stream_signal(state, config, {0, StreamStatus::Offline});
    expect_snapshot(state, {.reasons = {Manual}, .stream_offline_pending_ms = 0});
    state = observe_stream_signal(state, config, {3'000, StreamStatus::Offline});
    expect_snapshot(state, {.reasons = {Manual, StreamOffline}});
}

TEST(PausePolicyLanesAcceptance, P15UnknownKeepsEstablishedOffline) {
    expect_snapshot(
        observe_stream_signal({.reasons = {StreamOffline}}, defaults, {0, StreamStatus::Unknown}),
        {.reasons = {StreamOffline}, .stream_unknown_notice = true});
}

TEST(PausePolicyLanesAcceptance, P16UnknownCancelsPendingOfflineAndStartsAtZero) {
    expect_snapshot(observe_stream_signal({.stream_offline_pending_ms = 1'000},
                                          delays(30'000, 30'000, 2'000),
                                          {0, StreamStatus::Unknown}),
                    {.reasons = {}, .stream_unknown_pending_ms = 0, .stream_unknown_notice = true});
}

TEST(PausePolicyLanesAcceptance, P17KnownStatusClearsUnknownOnly) {
    const PauseState state{.reasons = {Manual, StreamStatusUnknown}, .stream_unknown_notice = true};
    expect_snapshot(observe_stream_signal(state, defaults, {0, StreamStatus::Offline}),
                    {.reasons = {Manual}, .stream_offline_pending_ms = 0});
}

TEST(PausePolicyLanesAcceptance, P18EachLaneKeepsIndependentReasons) {
    const PauseState state{
        .reasons = {Manual, Schedule, RecoveryReview, StreamOffline, DesignatedClientDisconnected}};
    expect_snapshot(observe_stream_signal(state, defaults, {5, StreamStatus::Online}),
                    {.reasons = {Manual, Schedule, RecoveryReview, DesignatedClientDisconnected}});
    expect_snapshot(observe_client_signal(state, defaults, {5, ClientConnectivity::Connected}),
                    {.reasons = {Manual, Schedule, RecoveryReview, StreamOffline}});
}

TEST(PausePolicyLanesAcceptance, P19ClientUnknownKeepsEstablishedCause) {
    expect_snapshot(observe_client_signal({.reasons = {DesignatedClientDisconnected}}, defaults,
                                          {50, ClientConnectivity::Unknown}),
                    {.reasons = {DesignatedClientDisconnected}});
}

TEST(PausePolicyLanesAcceptance, P20ClientUnknownChargesNothingAndClearsPending) {
    expect_snapshot(observe_client_signal({.client_disconnect_pending_ms = 500}, defaults,
                                          {40'000, ClientConnectivity::Unknown}),
                    {.reasons = {}});
}

TEST(PausePolicyLanesAcceptance, P24ClientUnknownInventsNoPauseEvenWithZeroDelay) {
    expect_snapshot(
        observe_client_signal({}, delays(30'000, 0), {40'000, ClientConnectivity::Unknown}),
        {.reasons = {}});
}

TEST(PausePolicyLanesAcceptance, P21NegativeElapsedRefusesOnEachLane) {
    EXPECT_THROW((void)observe_stream_signal({}, defaults, {-1, StreamStatus::Online}),
                 std::invalid_argument);
    EXPECT_THROW((void)observe_client_signal({}, defaults, {-1, ClientConnectivity::Connected}),
                 std::invalid_argument);
}

TEST(PausePolicyLanesAcceptance, P22EachLaneValidatesOnlyItsOwnDelay) {
    const auto config = delays(30'000, -1);
    EXPECT_NO_THROW((void)observe_stream_signal({}, config, {0, StreamStatus::Online}));
    EXPECT_THROW((void)observe_client_signal({}, config, {0, ClientConnectivity::Connected}),
                 std::invalid_argument);
    EXPECT_THROW((void)observe_pause_signals({}, config, {0, StreamStatus::Online, true}),
                 std::invalid_argument);
}

TEST(PausePolicyLanesAcceptance, P23MalformedStateRefusesInEveryNewCall) {
    const PauseState malformed{.reasons = {StreamOffline}, .stream_offline_pending_ms = 5};
    EXPECT_THROW((void)observe_stream_signal(malformed, defaults, {0, StreamStatus::Online}),
                 std::invalid_argument);
    EXPECT_THROW(
        (void)observe_client_signal(malformed, defaults, {0, ClientConnectivity::Connected}),
        std::invalid_argument);
    EXPECT_THROW((void)clear_pause_signal_pending(malformed, PauseSignalLane::Stream),
                 std::invalid_argument);
    EXPECT_THROW((void)clear_pause_signal_pending(malformed, PauseSignalLane::Client),
                 std::invalid_argument);
    EXPECT_THROW((void)clear_pause_pending_at_restart(malformed), std::invalid_argument);
}

// E01/E02 grid. Admission is decided by the combined reducer alone.
ClientConnectivity known(bool connected) {
    return connected ? ClientConnectivity::Connected : ClientConnectivity::Disconnected;
}

PauseState stream_then_client(const PauseState &state, const PauseConfig &config,
                              const PauseObservation &input) {
    const auto stream =
        observe_stream_signal(state, config, {input.elapsed_ms, input.stream_status});
    return observe_client_signal(stream, config,
                                 {input.elapsed_ms, known(input.designated_client_connected)});
}

PauseState client_then_stream(const PauseState &state, const PauseConfig &config,
                              const PauseObservation &input) {
    const auto client = observe_client_signal(
        state, config, {input.elapsed_ms, known(input.designated_client_connected)});
    return observe_stream_signal(client, config, {input.elapsed_ms, input.stream_status});
}

struct GridCell {
    PauseState state;
    PauseConfig config;
    PauseObservation input;
};

std::vector<GridCell> grid() {
    const std::vector<PauseState> states{{},
                                         {.reasons = {Manual},
                                          .stream_offline_pending_ms = 1'000,
                                          .client_disconnect_pending_ms = 2'000},
                                         {.reasons = {StreamOffline, DesignatedClientDisconnected},
                                          .stream_unknown_pending_ms = 100,
                                          .stream_unknown_notice = true},
                                         c06_state};
    const std::vector<PauseConfig> configs{defaults, delays(0, 0, 0),
                                           delays(30'000, 30'000, 5'000)};
    const std::vector<std::int64_t> elapsed{0, 1, 29'999, 30'000,
                                            std::numeric_limits<std::int64_t>::max()};
    std::vector<GridCell> cells;
    for (const auto &state : states)
        for (const auto &config : configs)
            for (const auto status :
                 {StreamStatus::Online, StreamStatus::Offline, StreamStatus::Unknown})
                for (const bool client : {true, false})
                    for (const auto ms : elapsed)
                        cells.push_back({state, config, {ms, status, client}});
    return cells;
}

bool combined_refuses(const GridCell &cell) {
    try {
        (void)observe_pause_signals(cell.state, cell.config, cell.input);
        return false;
    } catch (const std::invalid_argument &) {
        return true;
    }
}

TEST(PausePolicyLanesAcceptance, E01SplitLanesEqualCombinedInBothOrders) {
    std::size_t admitted = 0;
    const auto cells = grid();
    for (std::size_t index = 0; index < cells.size(); ++index) {
        const auto &cell = cells[index];
        if (combined_refuses(cell))
            continue;
        ++admitted;
        SCOPED_TRACE(testing::Message() << "grid cell " << index);
        const auto expected = observe_pause_signals(cell.state, cell.config, cell.input);
        expect_snapshot(stream_then_client(cell.state, cell.config, cell.input), expected);
        expect_snapshot(client_then_stream(cell.state, cell.config, cell.input), expected);
    }
    // 360 cells; admission depends only on the reviewed combined reducer (R1133T1-2).
    EXPECT_EQ(cells.size(), 360U);
    EXPECT_EQ(admitted, 210U);
}

TEST(PausePolicyLanesAcceptance, E02SplitLanesRefuseWhereCombinedRefuses) {
    std::size_t refused = 0;
    const auto cells = grid();
    for (std::size_t index = 0; index < cells.size(); ++index) {
        const auto &cell = cells[index];
        if (!combined_refuses(cell))
            continue;
        ++refused;
        SCOPED_TRACE(testing::Message() << "grid cell " << index);
        EXPECT_THROW((void)stream_then_client(cell.state, cell.config, cell.input),
                     std::invalid_argument);
        EXPECT_THROW((void)client_then_stream(cell.state, cell.config, cell.input),
                     std::invalid_argument);
    }
    EXPECT_EQ(cells.size(), 360U);
    EXPECT_EQ(refused, 150U);

    // Each lane's own expired pending, exactly at its delay, with the rest valid
    // (V1133T1-1). Combined rule `pending >= delay` refuses (validate_delay in pause_policy.cpp,
    // l.24 on main); pause_policy.hpp:83 and :95 keep it per lane ("stream delays", "client
    // delay").
    EXPECT_THROW((void)observe_stream_signal({.stream_offline_pending_ms = 30'000}, defaults,
                                             {0, StreamStatus::Offline}),
                 std::invalid_argument);
    EXPECT_THROW((void)observe_client_signal({.client_disconnect_pending_ms = 30'000}, defaults,
                                             {0, ClientConnectivity::Disconnected}),
                 std::invalid_argument);

    // V1133C-4: negative elapsed on an otherwise valid empty state. Whichever lane runs
    // first must refuse, so each lane is also asserted alone (R1133T1-1).
    for (const auto status : {StreamStatus::Online, StreamStatus::Offline, StreamStatus::Unknown})
        for (const bool client : {true, false}) {
            const PauseObservation input{-1, status, client};
            EXPECT_THROW((void)observe_pause_signals({}, defaults, input), std::invalid_argument);
            EXPECT_THROW((void)observe_stream_signal({}, defaults, {-1, status}),
                         std::invalid_argument);
            EXPECT_THROW((void)observe_client_signal({}, defaults, {-1, known(client)}),
                         std::invalid_argument);
            EXPECT_THROW((void)stream_then_client({}, defaults, input), std::invalid_argument);
            EXPECT_THROW((void)client_then_stream({}, defaults, input), std::invalid_argument);
        }
}

// No oracle row names unnamed enum values; the approved header requires the refusal:
// pause_policy.hpp:83 and :95 ("Throws std::invalid_argument for ... enum") and :101
// ("Throws std::invalid_argument for an invalid state shape or lane") (V1133T1-2).
TEST(PausePolicyLanesAcceptance, HeaderUnnamedEnumValuesRefuse) {
    EXPECT_THROW((void)observe_stream_signal({}, defaults, {0, static_cast<StreamStatus>(99)}),
                 std::invalid_argument);
    EXPECT_THROW(
        (void)observe_client_signal({}, defaults, {0, static_cast<ClientConnectivity>(99)}),
        std::invalid_argument);
    EXPECT_THROW((void)clear_pause_signal_pending({}, static_cast<PauseSignalLane>(99)),
                 std::invalid_argument);
}

// Class-closing sweep (advisor 1133.4) of the unconditional refusal clauses at
// pause_policy.hpp:83, :95, :101 and :106. Each assertion drives one call with every
// other input valid.

// R1133T1-3, pause_policy.hpp:83 ("Throws std::invalid_argument for invalid ... stream
// delays"); the client lane validates only the client delay (:94).
TEST(PausePolicyLanesAcceptance, HeaderStreamDelaysRefuseOnStreamLaneOnly) {
    const auto negative_offline = delays(-1, 30'000);
    EXPECT_THROW((void)observe_stream_signal({}, negative_offline, {0, StreamStatus::Online}),
                 std::invalid_argument);
    EXPECT_NO_THROW(
        (void)observe_client_signal({}, negative_offline, {0, ClientConnectivity::Connected}));
    const auto negative_timeout = delays(30'000, 30'000, -1);
    EXPECT_THROW((void)observe_stream_signal({}, negative_timeout, {0, StreamStatus::Unknown}),
                 std::invalid_argument);
    EXPECT_NO_THROW(
        (void)observe_client_signal({}, negative_timeout, {0, ClientConnectivity::Connected}));
    // Unknown pending at its timeout, and Unknown pending with the timeout disabled.
    EXPECT_THROW((void)observe_stream_signal(
                     {.stream_unknown_pending_ms = 30'000, .stream_unknown_notice = true},
                     delays(30'000, 30'000, 30'000), {0, StreamStatus::Unknown}),
                 std::invalid_argument);
    EXPECT_THROW(
        (void)observe_stream_signal({.stream_unknown_pending_ms = 1, .stream_unknown_notice = true},
                                    defaults, {0, StreamStatus::Unknown}),
        std::invalid_argument);
}

// R1133T1-4, pause_policy.hpp:83 and :95 ("Validates the whole state shape"), :101 and
// :106 ("invalid state shape"). P23 holds the StreamOffline-with-own-pending shape. The
// enabled timeout keeps every delay valid, so only the shape is invalid.
TEST(PausePolicyLanesAcceptance, HeaderMalformedStateShapesRefuseInEveryNewCall) {
    const auto config = delays(30'000, 30'000, 30'000);
    const std::vector<PauseState> malformed{
        {.reasons = {DesignatedClientDisconnected}, .client_disconnect_pending_ms = 5},
        {.reasons = {StreamStatusUnknown},
         .stream_unknown_pending_ms = 5,
         .stream_unknown_notice = true},
        {.stream_offline_pending_ms = -1},
        {.client_disconnect_pending_ms = -1},
        {.stream_unknown_pending_ms = -1, .stream_unknown_notice = true},
        {.stream_unknown_pending_ms = 1, .stream_unknown_notice = false}};
    for (std::size_t index = 0; index < malformed.size(); ++index) {
        SCOPED_TRACE(testing::Message() << "malformed shape " << index);
        const auto &state = malformed[index];
        EXPECT_THROW((void)observe_stream_signal(state, config, {0, StreamStatus::Online}),
                     std::invalid_argument);
        EXPECT_THROW((void)observe_client_signal(state, config, {0, ClientConnectivity::Connected}),
                     std::invalid_argument);
        EXPECT_THROW((void)clear_pause_signal_pending(state, PauseSignalLane::Stream),
                     std::invalid_argument);
        EXPECT_THROW((void)clear_pause_signal_pending(state, PauseSignalLane::Client),
                     std::invalid_argument);
        EXPECT_THROW((void)clear_pause_pending_at_restart(state), std::invalid_argument);
    }
}

// R1133T1-5, pause_policy.hpp:95 ("Throws std::invalid_argument for ... elapsed").
TEST(PausePolicyLanesAcceptance, HeaderClientUnknownNegativeElapsedRefuses) {
    EXPECT_THROW((void)observe_client_signal({}, defaults, {-1, ClientConnectivity::Unknown}),
                 std::invalid_argument);
}

// R1133T1-6 to -9: the clauses at pause_policy.hpp:83 and :95 carry no condition on the
// lane's own status or connectivity, so every refusal holds for every value. Each case
// has exactly one invalid input.
struct RefusalCase {
    const char *name;
    PauseState state;
    PauseConfig config;
    std::int64_t elapsed;
};

const char *name_of(StreamStatus status) {
    switch (status) {
    case StreamStatus::Online:
        return "Online";
    case StreamStatus::Offline:
        return "Offline";
    case StreamStatus::Unknown:
        return "Unknown";
    }
    return "unnamed";
}

const char *name_of(ClientConnectivity connectivity) {
    switch (connectivity) {
    case ClientConnectivity::Connected:
        return "Connected";
    case ClientConnectivity::Disconnected:
        return "Disconnected";
    case ClientConnectivity::Unknown:
        return "Unknown";
    }
    return "unnamed";
}

// Shapes invalid only by shape (:83, :95), under an enabled timeout so no delay rule fires.
std::vector<RefusalCase> shape_cases() {
    const auto config = delays(30'000, 30'000, 30'000);
    return {{"StreamOffline with own pending",
             {.reasons = {StreamOffline}, .stream_offline_pending_ms = 5},
             config,
             0},
            {"DesignatedClientDisconnected with own pending",
             {.reasons = {DesignatedClientDisconnected}, .client_disconnect_pending_ms = 5},
             config,
             0},
            {"StreamStatusUnknown with own pending",
             {.reasons = {StreamStatusUnknown},
              .stream_unknown_pending_ms = 5,
              .stream_unknown_notice = true},
             config,
             0},
            {"negative offline pending", {.stream_offline_pending_ms = -1}, config, 0},
            {"negative client pending", {.client_disconnect_pending_ms = -1}, config, 0},
            {"negative Unknown pending",
             {.stream_unknown_pending_ms = -1, .stream_unknown_notice = true},
             config,
             0},
            {"Unknown pending without notice", {.stream_unknown_pending_ms = 1}, config, 0}};
}

TEST(PausePolicyLanesAcceptance, HeaderStreamRefusalsHoldForEveryStatus) {
    auto cases = shape_cases();
    cases.push_back({"negative offline delay", {}, delays(-1, 30'000), 0});
    cases.push_back({"negative Unknown timeout", {}, delays(30'000, 30'000, -1), 0});
    cases.push_back(
        {"offline pending at its delay", {.stream_offline_pending_ms = 30'000}, defaults, 0});
    cases.push_back({"Unknown pending at its timeout",
                     {.stream_unknown_pending_ms = 30'000, .stream_unknown_notice = true},
                     delays(30'000, 30'000, 30'000),
                     0});
    cases.push_back({"Unknown pending with the timeout disabled",
                     {.stream_unknown_pending_ms = 1, .stream_unknown_notice = true},
                     defaults,
                     0});
    cases.push_back({"negative elapsed", {}, defaults, -1});
    for (const auto &refusal : cases)
        for (const auto status :
             {StreamStatus::Online, StreamStatus::Offline, StreamStatus::Unknown}) {
            SCOPED_TRACE(testing::Message()
                         << refusal.name << " with StreamStatus::" << name_of(status));
            EXPECT_THROW((void)observe_stream_signal(refusal.state, refusal.config,
                                                     {refusal.elapsed, status}),
                         std::invalid_argument);
        }
}

TEST(PausePolicyLanesAcceptance, HeaderClientRefusalsHoldForEveryConnectivity) {
    auto cases = shape_cases();
    cases.push_back({"negative client delay", {}, delays(30'000, -1), 0});
    cases.push_back(
        {"client pending at its delay", {.client_disconnect_pending_ms = 30'000}, defaults, 0});
    cases.push_back({"negative elapsed", {}, defaults, -1});
    for (const auto &refusal : cases)
        for (const auto connectivity :
             {ClientConnectivity::Connected, ClientConnectivity::Disconnected,
              ClientConnectivity::Unknown}) {
            SCOPED_TRACE(testing::Message()
                         << refusal.name << " with ClientConnectivity::" << name_of(connectivity));
            EXPECT_THROW((void)observe_client_signal(refusal.state, refusal.config,
                                                     {refusal.elapsed, connectivity}),
                         std::invalid_argument);
        }
}

// V1133I-1: the combined reducer keeps its base validation order (offline delay, client
// delay, Unknown timeout). With an Unknown pending under a disabled timeout and a negative
// client delay, base 87e7f00b reports the client delay (scratch-v1133i1-074bdff8-driver.log,
// case 1); 4d310a29 reported the timeout instead.
TEST(PausePolicyLanesAcceptance, I5CombinedKeepsBaseValidationOrder) {
    const PauseState state{.stream_unknown_pending_ms = 0, .stream_unknown_notice = true};
    try {
        (void)observe_pause_signals(state, delays(30'000, -1), {0, StreamStatus::Online, true});
        ADD_FAILURE() << "no refusal";
    } catch (const std::invalid_argument &error) {
        EXPECT_STREQ(error.what(), "Invalid pause delay or expired pending duration");
    }
}
} // namespace
