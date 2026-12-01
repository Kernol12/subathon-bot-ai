// SPDX-License-Identifier: GPL-3.0-or-later
// RATES-016 implementation, V016I-2 and V016I-3: the codec boundary refuses content that no
// store could hold, without consulting the store. Encode refuses with invalid_proposal and decode
// with invalid_retained_data (rate-sync-codecs-v1.md §3, §4; #727 Basis). A nested RSK1 field
// over its limit stays resource_limit (§3 "Limits and refusal classes"). Expected classes and
// bytes come from the contract and §6, never from a build.
#include "fixture.hpp"

namespace {
using namespace rates_016;
using storage_035_fixture::row;
using Refusal = RateStoreRefusal;
using namespace rate_sync;

QString name(Refusal why) {
    constexpr const char *names[]{
        "denied",           "stale",          "preview_changed",       "identity_conflict",
        "invalid_proposal", "resource_limit", "invalid_retained_data", "unsupported_retained_data",
        "unavailable"};
    return names[int(why)];
}
// Runs a codec call that must throw the stated class; a value or another class fails the case.
template <class Body> void throws(Refusal expected, const char *what, Body body) {
    try {
        (void)body();
    } catch (Refusal why) {
        require(why == expected,
                QString("%1: got %2, expected %3").arg(what, name(why), name(expected)));
        return;
    }
    require(false, QString("%1: no refusal, expected %2").arg(what, name(expected)));
}
// Runs every case and reports each failure, so no case hides behind another.
void all(std::initializer_list<std::pair<const char *, std::function<void()>>> cases) {
    QStringList failed;
    for (const auto &[label, body] : cases) {
        try {
            body();
        } catch (const std::exception &failure) {
            failed << QString("[%1] %2").arg(label, failure.what());
        }
    }
    require(failed.isEmpty(), failed.join(" "));
}
// Replaces the stated old bytes at a zero-based offset of a §6 literal.
QByteArray edit(QByteArray bytes, qsizetype at, const QByteArray &old, const QByteArray &with) {
    require(bytes.mid(at, old.size()) == old, "The mutation's old bytes are at its offset");
    return bytes.replace(at, old.size(), with);
}
} // namespace

class Rates016BoundaryControl final : public QObject {
    Q_OBJECT

  private slots:
    // Encode: the §4 decode checks base != successor and successor != "E" (both envelopes), §3's
    // strictly ascending indices into the RSV1 override vector of at most 1,024 entries, and
    // #727's one-based quote ordinal.
    void encode_refuses_impossible_content() {
        row([] {
            const auto bad = Refusal::invalid_proposal;
            auto rsd_same = x4_in, rsd_root = x5_in, rsd_index = x5_in;
            rsd_same.base = rsd_same.successor;
            rsd_root.successor = "E";
            rsd_index.expired = {1024};
            auto rsi_same = x3_in, rsi_root = x5i_in, rsi_ordinal = x3_in;
            rsi_same.base = rsi_same.successor;
            rsi_root.successor = "E";
            rsi_ordinal.edges = {{0, 0}};
            all({{"RSD1 base == successor",
                  [&] { throws(bad, "RSD1", [&] { return encode_decision(rsd_same); }); }},
                 {"RSD1 successor E",
                  [&] { throws(bad, "RSD1", [&] { return encode_decision(rsd_root); }); }},
                 {"RSD1 index 1024",
                  [&] { throws(bad, "RSD1", [&] { return encode_decision(rsd_index); }); }},
                 {"RSI1 base == successor",
                  [&] { throws(bad, "RSI1", [&] { return encode_intent(rsi_same); }); }},
                 {"RSI1 successor E",
                  [&] { throws(bad, "RSI1", [&] { return encode_intent(rsi_root); }); }},
                 {"RSI1 ordinal 0",
                  [&] { throws(bad, "RSI1", [&] { return encode_intent(rsi_ordinal); }); }}});
        });
    }
    // Decode: the same invariants on §6 literals, each changed at one stated offset.
    void decode_refuses_impossible_content() {
        row([] {
            const auto bad = Refusal::invalid_retained_data;
            // X4 offset 29: base E -> S1, equal to the successor.
            const auto rsd_same = edit(x4, 29, hex("00000001 45"), hex("00000002 5331"));
            // X5 offsets 53-60: expired [0] -> [1, 0], and offset 57 index 0 -> 1024.
            const auto rsd_order =
                edit(x5, 53, hex("00000001 00000000"), hex("00000002 00000001 00000000"));
            const auto rsd_index = edit(x5, 57, hex("00000000"), hex("00000400"));
            // X5i offset 35: successor S2 -> E. X3 offset 69: the edge ordinal 1 -> 0.
            const auto rsi_root = edit(x5i, 35, hex("00000002 5332"), hex("00000001 45"));
            const auto rsi_ordinal = edit(x3, 69, hex("0000000000000001"), hex("0000000000000000"));
            all({{"RSD1 base == successor",
                  [&] { throws(bad, "RSD1", [&] { return decode_decision(rsd_same); }); }},
                 {"RSD1 expired [1, 0]",
                  [&] { throws(bad, "RSD1", [&] { return decode_decision(rsd_order); }); }},
                 {"RSD1 index 1024",
                  [&] { throws(bad, "RSD1", [&] { return decode_decision(rsd_index); }); }},
                 {"RSI1 successor E",
                  [&] { throws(bad, "RSI1", [&] { return decode_intent(rsi_root); }); }},
                 {"RSI1 ordinal 0",
                  [&] { throws(bad, "RSI1", [&] { return decode_intent(rsi_ordinal); }); }}});
        });
    }
    // V016I-3: an operation key within the 256-byte field that declares a 249-byte work_ref
    // (52534b31 000000f9 + 248 bytes) is the nested RSK1 field limit: resource_limit.
    void nested_key_field_limit() {
        row([] {
            const auto key = text(hex("52534b31 000000f9") + QByteArray(248, 'W'));
            require(key.size() == 256, "The key fills the 256-byte field");
            auto intent = x3_in;
            auto decision = x4_in;
            intent.operation_key = decision.operation_key = key;
            all({{"RSI1",
                  [&] {
                      throws(Refusal::resource_limit, "RSI1",
                             [&] { return encode_intent(intent); });
                  }},
                 {"RSD1", [&] {
                      throws(Refusal::resource_limit, "RSD1",
                             [&] { return encode_decision(decision); });
                  }}});
        });
    }
    // V016I-4: RSI1's Basis is #727's (rate-sync-codecs-v1.md:40). Its observation refs are
    // unique, an edge index lies inside the observation vector, and a quote ordinal is one-based in
    // a quote vector of at most 4,096 entries (sqlite-rate-overrides-v1.md:150-154;
    // rate-snapshots-v1.md:207). X3: edge index at offset 65, ordinal at offset 69.
    void basis_membership_refused() {
        row([] {
            auto index = x3_in, duplicate = x3_in, ordinal = x3_in;
            index.edges = {{1, 1}};
            duplicate.observations = {"O1", "O2", "O1"}; // non-adjacent (T016B-1)
            ordinal.edges = {{0, 4097}};
            const auto index_bytes = edit(x3, 65, hex("00000000"), hex("00000001"));
            // X3's prefix + Basis P, [O1, O2, O1], [(0, 1)]: 46 + 5 + 22 + 16 = 89 bytes.
            const auto duplicate_bytes =
                x3.left(46) + hex("00000001 50 00000003 00000002 4f31 00000002 4f32 00000002 4f31 "
                                  "00000001 00000000 0000000000000001");
            const auto ordinal_bytes =
                edit(x3, 69, hex("0000000000000001"), hex("0000000000001001"));
            const auto proposal = Refusal::invalid_proposal;
            const auto retained = Refusal::invalid_retained_data;
            all({{"encode index == size",
                  [&] { throws(proposal, "RSI1", [&] { return encode_intent(index); }); }},
                 {"encode duplicate refs",
                  [&] { throws(proposal, "RSI1", [&] { return encode_intent(duplicate); }); }},
                 {"encode ordinal 4097",
                  [&] { throws(proposal, "RSI1", [&] { return encode_intent(ordinal); }); }},
                 {"decode index == size",
                  [&] { throws(retained, "RSI1", [&] { return decode_intent(index_bytes); }); }},
                 {"decode duplicate refs",
                  [&] {
                      throws(retained, "RSI1", [&] { return decode_intent(duplicate_bytes); });
                  }},
                 {"decode ordinal 4097", [&] {
                      throws(retained, "RSI1", [&] { return decode_intent(ordinal_bytes); });
                  }}});
        });
    }
    // Control: ordinal 4,096 is the last one a ROB1 observation can hold (X3 offset 69 -> 0x1000);
    // index size - 1 is X3 (index 0 of 1) and X3b (index 1 of 2) in the frozen round trip.
    void basis_boundary_control() {
        row([] {
            auto ordinal = x3_in;
            ordinal.edges = {{0, 4096}};
            const auto bytes = edit(x3, 69, hex("0000000000000001"), hex("0000000000001000"));
            require(encode_intent(ordinal) == bytes && encode_intent(decode_intent(bytes)) == bytes,
                    "Ordinal 4,096 round-trips");
        });
    }
    // T016B-2: §3 strictly ascending expired indices, refused in both directions, each case on
    // its own: encode [1, 0] and [0, 0]; decode X5 offsets 53-60 -> [0, 0].
    void expired_order_refused() {
        row([] {
            auto descending = x5_in, repeated = x5_in;
            descending.expired = {1, 0};
            repeated.expired = {0, 0};
            const auto repeated_bytes =
                edit(x5, 53, hex("00000001 00000000"), hex("00000002 00000000 00000000"));
            const auto proposal = Refusal::invalid_proposal;
            all({{"encode [1, 0]",
                  [&] { throws(proposal, "RSD1", [&] { return encode_decision(descending); }); }},
                 {"encode [0, 0]",
                  [&] { throws(proposal, "RSD1", [&] { return encode_decision(repeated); }); }},
                 {"decode [0, 0]", [&] {
                      throws(Refusal::invalid_retained_data, "RSD1",
                             [&] { return decode_decision(repeated_bytes); });
                  }}});
        });
    }
    // T016B-3: index 1,023 is the last a 1,024-entry RSV1 override vector holds (X5 offset 57).
    void expired_boundary_control() {
        row([] {
            auto last = x5_in;
            last.expired = {1023};
            const auto bytes = edit(x5, 57, hex("00000000"), hex("000003ff"));
            require(encode_decision(last) == bytes &&
                        encode_decision(decode_decision(bytes)) == bytes,
                    "Expired index 1,023 round-trips");
        });
    }
    // Control: a key that is not RSK1 syntax stays invalid_proposal (I016A-3).
    void malformed_key_control() {
        row([] {
            auto intent = x3_in;
            intent.operation_key = "K";
            throws(Refusal::invalid_proposal, "RSI1", [&] { return encode_intent(intent); });
        });
    }
};

QTEST_GUILESS_MAIN(Rates016BoundaryControl)
#include "boundary_control.moc"
