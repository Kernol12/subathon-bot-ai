// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_snapshot.hpp"

namespace subathon::server::detail::snapshot {
Result capture(const QString &database, const QString &staging, qint64 maximum,
               const std::atomic_bool &stop) {
    return testing::capture(database, staging, maximum, stop, {});
}

Result testing::capture(const QString &, const QString &, qint64, const std::atomic_bool &,
                        const Controls &) {
    return Error::feature_not_implemented;
}
} // namespace subathon::server::detail::snapshot
