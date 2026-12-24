// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_key.hpp"

// Inert until the implementation commit of #1609.
namespace subathon::server::program {
namespace {
constexpr int not_implemented = 70;
}

int run_backup_key(int) { return not_implemented; }

int testing::run_backup_key(int, const BackupKeySetup &) { return not_implemented; }
} // namespace subathon::server::program
