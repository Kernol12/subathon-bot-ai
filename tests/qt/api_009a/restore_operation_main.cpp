// SPDX-License-Identifier: GPL-3.0-or-later
// The entry api-009a-restore: all rows of restore_tests.cpp, and the child process of R21.
#include <QCoreApplication>
#include <string_view>

int run_restore_child(char **argv);
int run_restore_tests(int argc, char **argv);
int run_restore_operation_tests(int argc, char **argv);

int main(int argc, char **argv) {
    const QCoreApplication app(argc, argv);
    if (argc == 6 && std::string_view(argv[1]) == "restore-child")
        return run_restore_child(argv);
#if defined(SUBATHON_OLD_STORE_CASES) || defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
    // #738: only domain_identity, U06, U07 and U09.
    return run_restore_tests(argc, argv);
#endif
    const int failed = run_restore_tests(argc, argv); // First: it sets TMPDIR back at its end.
    return failed + run_restore_operation_tests(argc, argv);
}
