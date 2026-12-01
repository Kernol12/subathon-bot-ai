// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 baseline control: the fake store's decision rule (C333-STAGE). It exercises no
// production code and passes before and after the implementation. The TWA1 layout control
// moves to PR2 with the codec rows.
#include "fixture.hpp"

using namespace twitch_test;

class TwitchControls : public QObject {
    Q_OBJECT
  private slots:
    // C333-STAGE control: the fake store attaches the in-unit decision exactly to a committed
    // unit with authority, so STG01's missing decision comes from its explicit switch.
    void STG_ctrl_fake_decision() {
        Harness h;
        auto app = application_bytes("cid-A", "sec-1");
        SlotWrite write{Slot::application, app};
        UnitAuthority unit{binding(), Operation::configure_application, std::nullopt, true};
        auto with = h.store.stage({}, {&write, 1}, unit);
        QCOMPARE(with.result, StageResult::committed);
        QVERIFY(with.decision && with.decision->decision_ref == "unit-1");
        auto without = h.store.stage({}, {&write, 1}, std::nullopt);
        QCOMPARE(without.result, StageResult::committed);
        QVERIFY(!without.decision);
    }
};

QTEST_GUILESS_MAIN(TwitchControls)
#include "controls.moc"
