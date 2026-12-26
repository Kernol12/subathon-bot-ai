// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_make.hpp"

#include <cstdio>
#include <cstdlib>

namespace subathon::server::program {
// Inert until the tests are reviewed.
int run_make_backup(int, char **) {
    std::fputs("make-backup is not implemented yet.\n", stderr);
    return EXIT_FAILURE;
}
} // namespace subathon::server::program
