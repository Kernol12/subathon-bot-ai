// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-041 (#835) keyed durable recovery store, contract C1:
// docs/contracts/storage-041-keyed-recovery-v1.md (C1a: layout and admission) and
// docs/contracts/storage-041-keyed-resolution-v1.md (C1b: resolution and restore). Every entry
// admits one keyed-recovery work through KeyedRecoveryWriterAccess with its fixed increment
// (C1a S3) and reports its outcome on the writer's owner thread. Nothing decoded from a stored
// episode is returned before §8 V8 passes.
#include "keyed_recovery_writer_access.hpp"

#include <subathon/core/downtime_recovery_keyed.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace subathon::server::detail {

// C1a S3: the fixed increments, requested for every work of the kind whatever its size.
inline constexpr RecoveryWorkIncrement keyed_admission_increment{196, 27'330'858, 98, 27'329'306};
inline constexpr RecoveryWorkIncrement keyed_reload_increment{98, 1'568, 98, 27'329'306};

// C1a §4 and §7: page size, the inline body maximum and the episode body maximum B_max.
inline constexpr qsizetype keyed_page_bytes = 262'144;
inline constexpr qsizetype keyed_inline_body_max = 262'139;
inline constexpr qsizetype keyed_episode_body_max = 25'301'649;

// The rule or §8 step that refused a work. `core` means a core keyed refusal (see
// KeyedOutcome::replay and ::review).
enum class KeyedStep : std::uint8_t {
    none,
    a1_pending, // C1a A1: a pending pair is present; admission takes the reload path
    a1_limit,   // C1a A1 / C1b K1: g or r at max − 1 (resource_limit before any write)
    a1_cut,     // C1a A1: the before-cut checks of follow:276-324 failed
    s2,         // C1a S2: an episode body above B_max, before any SQL
    l7,         // C1a L7: a readback differs from what the work bound
    v1,
    v2,
    v3,
    v4,
    v5,
    v6,
    v7,
    v8,               // C1a §8
    g2,               // C1b G2: slot installation, timer or lineage differ
    g3,               // C1b G3: no slot
    p2,               // C1b P2: frontier after the cut's checkpoint UTC
    slot_document,    // C1b M1-M2: the slot document does not decode (fix2 l.52)
    k1_access,        // C1b K1 (1)
    k1_no_pending,    // C1b K1 (2)
    k2,               // C1b K2: basis or selected_at_restart differs
    k4_unsupported,   // C1b K4 N1: o's format_ref is not SAS1
    k4_invalid,       // C1b K4 N1: o's document does not decode
    k4_contradictory, // C1b K4 N1: o's document disagrees with its typed columns
    k4_h3,            // C1b K4 H3: the new head's rows are not o's
    k4_limit,         // C1b K4 N3: the new document is above 262,144 bytes (result_limit)
    k5,               // C1b K5: the review snapshot is not bound (StaleReview)
    k6,               // C1b K6: hard-end form check
    core,             // a core keyed refusal
    c2_unavailable    // C1a §1 (835.16): the restore input needs a kind 3-6 row (#1308)
};

// C1a W6.6: the restore entry names the W6 rule that blocked it.
enum class KeyedW6 : std::uint8_t { none, w6_3, w6_4, w6_6 };

struct KeyedPair {
    qint64 revision{0};
    qint64 ordinal{0};
    bool operator==(const KeyedPair &) const = default;
};

// C1a B4: a decoded or copied RecoveryKeyedInput owning its storage; the spans of `input` refer
// to the vectors held with it. Move-only, so the spans stay valid.
class KeyedInputStorage final {
  public:
    KeyedInputStorage() = default;
    KeyedInputStorage(const KeyedInputStorage &) = delete;
    KeyedInputStorage &operator=(const KeyedInputStorage &) = delete;
    KeyedInputStorage(KeyedInputStorage &&) = default;
    KeyedInputStorage &operator=(KeyedInputStorage &&) = default;
    // A deep copy of `input`, its spans included.
    [[nodiscard]] static KeyedInputStorage copy(const core::RecoveryKeyedInput &input);

    core::RecoveryKeyedInput input;
    std::vector<core::ScheduleZoneTransition> transitions;
    std::vector<core::RecoveryRecurringPause> schedules;
    std::vector<std::vector<core::ScheduleOccurrenceId>> delivered;
    std::vector<core::RecoveryRetainedPause> retained;
};

// A validated episode (§8 V1-V8 passed).
struct KeyedEpisode {
    KeyedPair pair;
    QByteArray episode_ref;
    std::shared_ptr<const KeyedInputStorage> input;
    core::RecoveryKeyedRecord record;
};

struct KeyedOutcome {
    // The writer's outcome, or rolled_back with the store's own error for a refusal that the
    // store decides inside the work (A1 limit, N3).
    TransactionOutcome transaction{TransactionOutcome::not_started};
    WorkError error{WorkError::none};
    KeyedStep refused{KeyedStep::none};
    KeyedW6 w6{KeyedW6::none};
    // V6/V8 and the core preview refusals at admission.
    std::optional<core::RecoveryKeyedReplayRefusal> replay;
    std::optional<core::RecoveryKeyedPreviewRefusal> preview;
    // K1 and core resolution refusals; K5 gives StaleReview.
    std::optional<core::RecoveryKeyedReviewRefusal> review;
    std::optional<core::RecoveryKeyedWaitRefusal> wait_refusal;
    std::optional<core::RecoveryCorrectionRefusal> correction;
    // Restore: true when this work admitted a new episode.
    bool admitted{false};
    // Restore without a Review hold: the preview that selects no Review (nothing written).
    std::optional<core::RecoveryKeyedPreview> no_review;
    // Restore and reload: the validated pending episode and its Review hold (W6.3).
    std::optional<KeyedEpisode> episode;
    std::optional<core::RecoveryTimerProposal> review_hold;
    // Resumed wait: core's wait result.
    std::optional<core::RecoveryReviewWait> wait;
    // Resolution: the committed kind-2 resolution, with basis and selected_at_restart rebuilt
    // from the episode (K2).
    std::optional<core::RecoveryKeyedReviewResolution> resolution;
    // True when the work moved the head (C1b K4, K6 E1/E2).
    bool head_moved{false};
};

// Caller facts of a restart (C1b §11-§13). The store builds the input basis (R3), the
// checkpoint observation (slot UTC and observation ref), the pause (M1) and the delivery
// frontier (P1) from the slot cut and ignores those fields of `input`; a slot coverage hold
// sets declared_unavailable to UnresolvedFrontier (P3), otherwise the caller's #720 reason
// stays. Everything else is the caller's.
struct KeyedRestoreRequest {
    std::shared_ptr<const KeyedInputStorage> input;
    ApplicationOperationKey operation; // C1a A4: the work's operation key, never derived
};

struct KeyedWaitRequest {
    core::RecoveryKeyedReviewSnapshot snapshot;
    ApplicationOperationKey operation;
};

struct KeyedResolveRequest {
    core::RecoveryKeyedReviewSnapshot snapshot;
    core::RecoveryKeyedReviewCommand command;
    core::RecoveryKeyedReviewAccess access;
    ApplicationOperationKey operation;
};

// C1b §13 and fix2 l.52: the form-0 slot document. Refs are 1-4,096 bytes.
struct KeyedSlotStreamFact {
    std::string source_ref;
    core::StreamStatus status{core::StreamStatus::Unknown}; // M2: Online 0, Offline 1, Unknown 2
    std::string first_observation_ref;
};
struct KeyedSlotClientFact {
    std::string source_ref;
    bool connected{false};
    std::string first_observation_ref;
};
struct KeyedSlotCoverageHold {
    std::uint8_t source_family{0};
    std::uint8_t variant{0};
    std::int64_t from_utc_ms{0};
};
struct KeyedSlotDocument {
    std::string installation, timer, lineage, policy_revision, observation, clock_lineage,
        provenance;
    std::optional<std::int64_t> utc_ms;     // the cut's checkpoint UTC
    std::optional<std::int64_t> elapsed_ms; // qualified live elapsed, nonnegative
    bool qualified{false};
    core::PauseState pause; // M1: mask bit i is PauseReason index i; pending; notice
    std::optional<KeyedSlotStreamFact> stream;
    std::optional<KeyedSlotClientFact> client;
    std::optional<std::int64_t> frontier_utc_ms;
    std::optional<KeyedSlotCoverageHold> coverage;
    // The deadline disposition: only the disabled tag 0 has a frozen grammar (fix2 l.52), so a
    // document with any other tag does not decode.
};
// Absent when the bytes are not one canonical form-0 document.
[[nodiscard]] std::optional<KeyedSlotDocument> decode_keyed_slot(QByteArrayView document);
[[nodiscard]] QByteArray encode_keyed_slot(const KeyedSlotDocument &slot);
// C1b M4: fresh lane facts after restart, through core's lane reductions on one PauseState. A
// client Unknown leaves the client fact absent (M2).
[[nodiscard]] KeyedSlotDocument observe_keyed_slot_stream(const KeyedSlotDocument &slot,
                                                          const core::PauseConfig &config,
                                                          const KeyedSlotStreamFact &fact,
                                                          std::int64_t elapsed_ms);
[[nodiscard]] KeyedSlotDocument
observe_keyed_slot_client(const KeyedSlotDocument &slot, const core::PauseConfig &config,
                          const std::string &source_ref, core::ClientConnectivity connectivity,
                          const std::string &first_observation_ref, std::int64_t elapsed_ms);

namespace testing {
class KeyedRecoveryStoreFixture;
}

class KeyedRecoveryStore final {
  public:
    using Done = std::function<void(KeyedOutcome)>;
    // Restart restore (C1b §11): with a pending pair, the read-only reload (§8, W6.3) returns
    // the Review hold; without one, the keyed preview is computed and a Review hold is
    // admitted (C1a L1-L7, C1b K6 E1). An input that needs a kind 3-6 row is blocked before any
    // write (C1a §1, 835.16). The refusals of KeyedRecoveryWriterAccess::enqueue are returned
    // unchanged.
    static StorageError restore(SqliteWriter &writer, KeyedRestoreRequest request, Done done);
    // The resumed Review wait with its write (C1a §8, r3 l.109; C1b K6 E2).
    static StorageError resume_wait(SqliteWriter &writer, KeyedWaitRequest request, Done done);
    // Resolution (C1b K1-K5).
    static StorageError resolve(SqliteWriter &writer, KeyedResolveRequest request, Done done);

  private:
    // Acceptance-only seams (the testing friend): a hook before the L7 readback, a hook after
    // K4 H2 (before H3), and a change to core's resolution before K2's check.
    struct Seams {
        std::function<void(const SqliteWorkSession &)> before_readback;
        std::function<void(const SqliteWorkSession &)> after_balances;
        std::function<void(core::RecoveryKeyedReviewResolution &)> resolution;
    };
    static StorageError restore(SqliteWriter &, KeyedRestoreRequest, Seams, Done);
    static StorageError resume_wait(SqliteWriter &, KeyedWaitRequest, Seams, Done);
    static StorageError resolve(SqliteWriter &, KeyedResolveRequest, Seams, Done);
    // Admission of an arbitrary episode body through A1-A5 and L7 (framing rows C1a X1-X8).
    static StorageError admit_body(SqliteWriter &, ApplicationOperationKey operation,
                                   QByteArray body, Seams, Done);
    friend class testing::KeyedRecoveryStoreFixture;
};

} // namespace subathon::server::detail
