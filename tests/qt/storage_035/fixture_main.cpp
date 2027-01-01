// SPDX-License-Identifier: GPL-3.0-or-later
// The main of server_storage_035_fixture (contract r5 B3): the pure list rows (tests PR B1), then
// the writer-lifecycle rows (tests PR B2), both on the populated list.
// server_storage_035_fixture_v25 has only three of the latter, and writes the real v23 store for
// the first program (#738).
#include "../support/writer_open_probe.hpp"
#include "populated/list.hpp"

#include <QCoreApplication>

int run_fixture_list_tests(int argc, char **argv);
int run_fixture_lifecycle_tests(int argc, char **argv);
void write_populated_v23(const QString &path);

int main(int argc, char **argv) {
#ifdef SUBATHON_FIXTURE_V25_LIST
    QCoreApplication app(argc, argv);
    if (argc == 3 && qstrcmp(argv[1], "--write-v23") == 0) {
        write_populated_v23(QString::fromLocal8Bit(argv[2]));
        return 0;
    }
    return run_fixture_lifecycle_tests(argc, argv);
#else
    storage_035_populated::prepare();
    // The e19 cross-process check runs this executable as a one-open child (#1170).
    if (const auto probe = writer_open_probe::child_main(argc, argv))
        return *probe;
    QCoreApplication app(argc, argv);
    const int list = run_fixture_list_tests(argc, argv);
    const int lifecycle = run_fixture_lifecycle_tests(argc, argv);
    return list + lifecycle;
#endif
}
