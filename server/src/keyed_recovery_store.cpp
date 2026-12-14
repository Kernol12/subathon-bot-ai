// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-041 (#835) tests-stage stub: every entry completes without starting a work and every
// codec function throws. The implementation commit replaces this file.
#include "keyed_recovery_store.hpp"

#include <stdexcept>

namespace subathon::server::detail {
namespace {
[[noreturn]] void not_implemented() {
    throw std::logic_error("STORAGE-041 keyed recovery store: not implemented (tests stage)");
}
StorageError not_started(const KeyedRecoveryStore::Done &done) {
    done(KeyedOutcome{});
    return StorageError::none;
}
} // namespace

KeyedInputStorage KeyedInputStorage::copy(const core::RecoveryKeyedInput &) { not_implemented(); }
std::optional<KeyedSlotDocument> decode_keyed_slot(QByteArrayView) { not_implemented(); }
QByteArray encode_keyed_slot(const KeyedSlotDocument &) { not_implemented(); }
KeyedSlotDocument observe_keyed_slot_stream(const KeyedSlotDocument &, const core::PauseConfig &,
                                            const KeyedSlotStreamFact &, std::int64_t) {
    not_implemented();
}
KeyedSlotDocument observe_keyed_slot_client(const KeyedSlotDocument &, const core::PauseConfig &,
                                            const std::string &, core::ClientConnectivity,
                                            const std::string &, std::int64_t) {
    not_implemented();
}

StorageError KeyedRecoveryStore::restore(SqliteWriter &w, KeyedRestoreRequest r, Done done) {
    return restore(w, std::move(r), Seams{}, std::move(done));
}
StorageError KeyedRecoveryStore::resume_wait(SqliteWriter &w, KeyedWaitRequest r, Done done) {
    return resume_wait(w, std::move(r), Seams{}, std::move(done));
}
StorageError KeyedRecoveryStore::resolve(SqliteWriter &w, KeyedResolveRequest r, Done done) {
    return resolve(w, std::move(r), Seams{}, std::move(done));
}
StorageError KeyedRecoveryStore::restore(SqliteWriter &, KeyedRestoreRequest, Seams, Done done) {
    return not_started(done);
}
StorageError KeyedRecoveryStore::resume_wait(SqliteWriter &, KeyedWaitRequest, Seams, Done done) {
    return not_started(done);
}
StorageError KeyedRecoveryStore::resolve(SqliteWriter &, KeyedResolveRequest, Seams, Done done) {
    return not_started(done);
}
StorageError KeyedRecoveryStore::admit_body(SqliteWriter &, ApplicationOperationKey, QByteArray,
                                            Seams, Done done) {
    return not_started(done);
}

} // namespace subathon::server::detail
