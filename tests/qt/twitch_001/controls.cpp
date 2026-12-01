// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 baseline controls: the test-side TWA1 builder against the records contract, and the
// fake store's decision rule (C333-STAGE). They exercise no production code and pass before and
// after the implementation.
#include "vectors.hpp"

using namespace twitch_test;

class TwitchControls : public QObject {
    Q_OBJECT
  private slots:
    // Records "Encoding" and "Vectors": V1, V3, V4 and V11 re-encoded from the layout table
    // equal the contract hex at lengths 20, 36, 71 and 52; maxima 522 and 17316 re-derive.
    void V_ctrl_layout() {
        QCOMPARE(application_bytes("cid-A", "sec-1"), from_hex(v1_hex));
        QCOMPARE(grant_bytes(v3_fields()), from_hex(v3_hex));
        QCOMPARE(grant_bytes(v4_fields()), from_hex(v4_hex));
        QCOMPARE(grant_bytes(v11_fields()), from_hex(v11_hex));
        QCOMPARE(from_hex(v1_hex).size(), 20u);
        QCOMPARE(from_hex(v3_hex).size(), 36u);
        QCOMPARE(from_hex(v4_hex).size(), 71u);
        QCOMPARE(from_hex(v11_hex).size(), 52u);
        QCOMPARE(application_bytes(std::string(256, 'c'), std::string(256, 's')).size(), 522u);
        GrantFields max;
        max.client_id = std::string(256, 'c');
        max.user_id = std::string(256, 'u');
        max.login = std::string(256, 'l');
        max.access = std::string(4096, 'a');
        max.refresh = std::string(4096, 'r');
        max.scopes = std::vector<std::string>(64, std::string(128, 's'));
        QCOMPARE(grant_bytes(max).size(), 17316u);
    }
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
