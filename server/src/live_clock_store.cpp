// SPDX-License-Identifier: GPL-3.0-or-later
// #836 STORAGE-003 live clock store: tests-commit stub. Every entry throws; no behavior yet.
#include "live_clock_store.hpp"

#include <stdexcept>

namespace subathon::server::detail {
namespace {
[[noreturn]] void not_implemented() {
    throw std::logic_error("#836 LiveClockStore is not implemented (tests commit)");
}
} // namespace

StorageError LiveClockStore::checkpoint(SqliteWriter &, CheckpointRequest, Done) {
    not_implemented();
}
StorageError LiveClockStore::set_manual_pause(SqliteWriter &, PauseRequest, Done) {
    not_implemented();
}
StorageError LiveClockStore::anchor(SqliteWriter &, AnchorRequest, Done) { not_implemented(); }
StorageError LiveClockStore::checkpoint(SqliteWriter &, CheckpointRequest, Seams, Done) {
    not_implemented();
}
StorageError LiveClockStore::set_manual_pause(SqliteWriter &, PauseRequest, Seams, Done) {
    not_implemented();
}
StorageError LiveClockStore::anchor(SqliteWriter &, AnchorRequest, Seams, Done) {
    not_implemented();
}

} // namespace subathon::server::detail
