// SPDX-License-Identifier: GPL-3.0-or-later
// The main of server_storage_035_fixture (contract r5 B3): the pure list rows (tests PR B1), then
// the writer-lifecycle rows (tests PR B2), both on the populated list.
#include "../support/writer_open_probe.hpp"
#include "populated/list.hpp"

#include <QCoreApplication>

int run_fixture_list_tests(int argc, char **argv);
int run_fixture_lifecycle_tests(int argc, char **argv);

int main(int argc, char **argv) {
    storage_035_populated::prepare();
    // The e19 cross-process check runs this executable as a one-open child (#1170).
    if (const auto probe = writer_open_probe::child_main(argc, argv))
        return *probe;
    QCoreApplication app(argc, argv);
    const int list = run_fixture_list_tests(argc, argv);
    const int lifecycle = run_fixture_lifecycle_tests(argc, argv);
    return list + lifecycle;
}
