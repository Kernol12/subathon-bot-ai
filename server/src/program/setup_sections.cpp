// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_sections.hpp"

namespace subathon::server::program {

// Inert until the implementation of #1682: no section counts as saved.
std::optional<SavedTimer> read_saved_timer(const SqliteWorkSession &, const std::string &) {
    return SavedTimer{};
}

} // namespace subathon::server::program
