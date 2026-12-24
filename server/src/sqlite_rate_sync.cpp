// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_rate_sync.hpp"

namespace subathon::server::rate_sync {
std::variant<Missing, State, Refusal> read_state(const SqliteWorkSession &, const QByteArray &,
                                                 std::span<const Day>) {
    return Refusal::feature_not_implemented;
}
std::variant<Saved, Refusal> save_state(const SqliteWorkSession &, const QByteArray &,
                                        std::span<const Day>, Number, const State &) {
    return Refusal::feature_not_implemented;
}
std::variant<Resolved, Refusal> resolve_save(const SqliteWorkSession &, const QByteArray &,
                                             std::span<const Day>, const std::optional<State> &,
                                             const State &) {
    return Refusal::feature_not_implemented;
}
} // namespace subathon::server::rate_sync
