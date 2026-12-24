// SPDX-License-Identifier: GPL-3.0-or-later
// #1619: one held Cheer, accepted with consent and credited exactly once.
#include "reviewed_accept_cases.hpp"

class AcceptTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void accepted_data() {
        QTest::addColumn<int>("index");
        for (std::size_t i = 0; i < api009a4::accept::rows.size(); ++i)
            QTest::newRow(api009a4::accept::rows[i].name.c_str()) << int(i);
    }
    void accepted() {
        QFETCH(int, index);
        api009a4::row(api009a4::accept::rows[std::size_t(index)].run);
    }
};
QTEST_GUILESS_MAIN(AcceptTests)
#include "accept_tests.moc"
