// SPDX-License-Identifier: GPL-3.0-or-later
// The rate state (#1616, rate_sync_tests.cpp), the rate requests (#1635, rate_request_tests.cpp)
// and the past days (#1574, history_day_tests.cpp). #738: three programs have these sources, each
// on its own list: server_storage_035_rates the shipped one, _plain and _domain those of
// rate_stores.hpp. All three classes run in each.
#include <QCoreApplication>

int run_rate_sync_tests(int argc, char **argv);
int run_rate_request_tests(int argc, char **argv);
int run_history_day_tests(int argc, char **argv);

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    int rows = run_rate_sync_tests(argc, argv);
    rows += run_rate_request_tests(argc, argv);
    return rows + run_history_day_tests(argc, argv);
}
