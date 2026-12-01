// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 baseline control: the test-side TWA1 builder against the records contract.
// It exercises no production code and passes before and after the implementation.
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
};

QTEST_GUILESS_MAIN(TwitchControls)
#include "controls.moc"
