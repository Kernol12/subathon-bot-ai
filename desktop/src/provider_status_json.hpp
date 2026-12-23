// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/negotiate_client.hpp"

#include <QVariantList>

namespace subathon::desktop {
// Empty on rejection. Rows contain only local IDs, validated quantities and registered scopes.
QVariantList providerRows(const HttpReply &reply);
} // namespace subathon::desktop
