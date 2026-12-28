// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_routes.hpp"

#include "public_reply.hpp"

namespace subathon::server::program::backup_routes {
api_negotiation::Reply project(const BackupStatus &, BackupPublicKeyStatus) {
    return public_reply::failure(503, "unavailable");
}
} // namespace subathon::server::program::backup_routes
