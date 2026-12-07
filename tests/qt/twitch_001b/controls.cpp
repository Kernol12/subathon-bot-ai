// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001b T1 fixture controls: the kind `02` builder and both digests against the records
// contract. They exercise no production code and pass before and after the implementation.
#include "app_fixture.hpp"
#include <QCryptographicHash>

using namespace twitch_test;

class TwitchAppControls : public QObject {
    Q_OBJECT
  private slots:
    // Records "Encoding" (kind 02 layout, max 4151) and "Vectors" V2 and V14 (60 bytes each).
    void V_ctrl_app_layout() {
        QCOMPARE(app_bytes(1, d1_hex, "app-1"), from_hex(v2_hex));
        QCOMPARE(app_bytes(2, d1p_hex, "app-2"), from_hex(v14_hex));
        QCOMPARE(from_hex(v2_hex).size(), 60u);
        QCOMPARE(app_bytes(1, d1_hex, std::string(4096, 'a')).size(), 4151u);
    }
    // Records l.41-42: the digest is SHA-256 of the complete kind 01 value (V1, V1′), derived
    // here independently of the vectors' hex.
    void V_ctrl_digests() {
        const auto sha = [](const Bytes &b) {
            const auto out = QCryptographicHash::hash(QByteArrayView(b.data(), qsizetype(b.size())),
                                                      QCryptographicHash::Sha256);
            return Bytes(out.begin(), out.end());
        };
        QCOMPARE(sha(application_bytes("cid-A", "sec-1")), from_hex(d1_hex));
        QCOMPARE(sha(application_bytes("cid-A", "sec-2")), from_hex(d1p_hex));
    }
};

QTEST_GUILESS_MAIN(TwitchAppControls)
#include "controls.moc"
