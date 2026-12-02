// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR2a: the TWA1 codec (records contract "Vectors" and "Decoding"). Intended red until
// the implementation.
// Refusal rows first decode their base vector, so a codec that refuses everything fails them.
#include "vectors.hpp"

using namespace twitch_test;

namespace {
GrantRecord to_record(const GrantFields &f) {
    GrantRecord r;
    r.role = static_cast<GrantRole>(f.role);
    r.state = static_cast<GrantRecordState>(f.state);
    r.reason = static_cast<RecordReason>(f.reason);
    r.generation = f.generation;
    r.client_id = f.client_id;
    r.user_id = f.user_id;
    r.login = f.login;
    r.access_token = SecretBytes::copy_of(bytes_of(f.access));
    r.refresh_token = SecretBytes::copy_of(bytes_of(f.refresh));
    r.expires_utc_ms = f.expires;
    r.scopes.values = f.scopes;
    return r;
}
bool accepted(Slot slot, const Bytes &bytes) {
    return !std::holds_alternative<RecordUnreadable>(decode_record(slot, bytes));
}
bool refused(Slot slot, const Bytes &bytes) {
    return std::holds_alternative<RecordUnreadable>(decode_record(slot, bytes));
}
// decode(bytes) equals the fields, and encode(decode(bytes)) == bytes.
void check_grant_round_trip(Slot slot, const Bytes &bytes, const GrantFields &f) {
    auto decoded = decode_record(slot, bytes);
    auto *g = std::get_if<GrantRecord>(&decoded);
    QVERIFY(g);
    QCOMPARE(static_cast<unsigned>(g->role), f.role);
    QCOMPARE(static_cast<unsigned>(g->state), f.state);
    QCOMPARE(static_cast<unsigned>(g->reason), f.reason);
    QCOMPARE(g->generation, f.generation);
    QCOMPARE(g->client_id, f.client_id);
    QCOMPARE(g->user_id, f.user_id);
    QCOMPARE(g->login, f.login);
    QCOMPARE(text_of(g->access_token.bytes()), f.access);
    QCOMPARE(text_of(g->refresh_token.bytes()), f.refresh);
    QCOMPARE(g->expires_utc_ms, f.expires);
    QCOMPARE(g->scopes.values, f.scopes);
    QCOMPARE(bytes_of(encode_record(*g).bytes()), bytes);
}
Bytes with_byte(Bytes bytes, std::size_t at, unsigned char value) {
    bytes.at(at) = value;
    return bytes;
}
} // namespace

class TwitchRecords : public QObject {
    Q_OBJECT
  private slots:
    void V01_application_validated() {
        auto v1 = from_hex(v1_hex);
        QCOMPARE(bytes_of(encode_record(
                              ApplicationRecord{"cid-A", SecretBytes::copy_of(bytes_of("sec-1"))})
                              .bytes()),
                 v1);
        auto decoded = decode_record(Slot::application, v1);
        auto *app = std::get_if<ApplicationRecord>(&decoded);
        QVERIFY(app);
        QCOMPARE(app->client_id, std::string("cid-A"));
        QCOMPARE(text_of(app->client_secret.bytes()), std::string("sec-1"));
        QCOMPARE(bytes_of(encode_record(*app).bytes()), v1);
    }
    void V03_bot_absent_generation_3() {
        QCOMPARE(bytes_of(encode_record(to_record(v3_fields())).bytes()), from_hex(v3_hex));
        check_grant_round_trip(Slot::bot, from_hex(v3_hex), v3_fields());
    }
    void V04_broadcaster_active() {
        QCOMPARE(bytes_of(encode_record(to_record(v4_fields())).bytes()), from_hex(v4_hex));
        check_grant_round_trip(Slot::broadcaster, from_hex(v4_hex), v4_fields());
    }
    void V05_unsorted_scopes_refused() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        auto f = v4_fields();
        f.scopes = {"chat:read", "bot:x"};
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void V06_role_slot_mismatch_refused() {
        QVERIFY(accepted(Slot::bot, from_hex(v3_hex)));
        QVERIFY(refused(Slot::broadcaster, from_hex(v3_hex)));
    }
    void V07_trailing_and_truncated_refused() {
        auto v1 = from_hex(v1_hex);
        QVERIFY(accepted(Slot::application, v1));
        auto trailing = v1;
        trailing.push_back(0x00);
        QVERIFY(refused(Slot::application, trailing));
        QVERIFY(refused(Slot::application, Bytes(v1.begin(), v1.end() - 1)));
    }
    void V08_grant_rule_violations_refused() {
        QVERIFY(accepted(Slot::bot, from_hex(v3_hex)));
        auto absent_with_token = v3_fields();
        absent_with_token.access = "A"; // access token 0001 41
        QVERIFY(refused(Slot::bot, grant_bytes(absent_with_token)));
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        QVERIFY(refused(Slot::broadcaster,
                        with_byte(from_hex(v4_hex), 7, 0x01))); // reason 01 on active
    }
    void V09_unknown_tags_refused() {
        auto v1 = from_hex(v1_hex), v4 = from_hex(v4_hex);
        QVERIFY(accepted(Slot::application, v1));
        QVERIFY(accepted(Slot::broadcaster, v4));
        QVERIFY(refused(Slot::broadcaster, with_byte(v4, 3, 0x02))); // version 02
        QVERIFY(refused(Slot::broadcaster, with_byte(v4, 6, 0x06))); // state 06
        QVERIFY(refused(Slot::application, with_byte(v1, 5, 0x02))); // application state 02
        QVERIFY(refused(Slot::application, with_byte(v1, 4, 0x02))); // kind 02
        QVERIFY(refused(Slot::broadcaster, with_byte(v4, 4, 0x02)));
    }
    void V10_refresh_in_flight_accepted() {
        auto f = v4_fields();
        f.state = 4;
        check_grant_round_trip(Slot::broadcaster, with_byte(from_hex(v4_hex), 6, 0x04), f);
    }
    void V11_canonical_rewrite_of_v10() {
        QCOMPARE(bytes_of(encode_record(to_record(v11_fields())).bytes()), from_hex(v11_hex));
        check_grant_round_trip(Slot::broadcaster, from_hex(v11_hex), v11_fields());
    }
    void V13_removed_state_05_refused() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        QVERIFY(refused(Slot::broadcaster, with_byte(from_hex(v4_hex), 6, 0x05)));
    }

    // Records "Decoding" refusals (T333P1-6), one row per named case. Each first decodes the
    // value at the bound or with the value present, so a codec that refuses everything fails.
    void D01_length_over_bound() {
        QVERIFY(accepted(Slot::application, application_bytes(std::string(256, 'c'), "sec-1")));
        QVERIFY(refused(Slot::application, application_bytes(std::string(257, 'c'), "sec-1")));
        auto f = v4_fields();
        f.scopes = {std::string(128, 's')};
        QVERIFY(accepted(Slot::broadcaster, grant_bytes(f)));
        f.scopes = {std::string(129, 's')};
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
        f.scopes.clear();
        for (int i = 0; i < 64; ++i)
            f.scopes.push_back("s" + std::to_string(100 + i));
        QVERIFY(accepted(Slot::broadcaster, grant_bytes(f)));
        f.scopes.push_back("s164");
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
        f = v4_fields();
        f.access = std::string(4096, 'a');
        QVERIFY(accepted(Slot::broadcaster, grant_bytes(f)));
        f.access = std::string(4097, 'a');
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void D02_empty_required_value() {
        QVERIFY(accepted(Slot::application, from_hex(v1_hex)));
        QVERIFY(refused(Slot::application, application_bytes("", "sec-1")));
        QVERIFY(refused(Slot::application, application_bytes("cid-A", "")));
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        auto f = v4_fields();
        f.scopes = {""};
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void D03_kind_slot_mismatch() {
        QVERIFY(accepted(Slot::application, from_hex(v1_hex)));
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        QVERIFY(refused(Slot::application, from_hex(v4_hex))); // kind 03 in the application slot
        QVERIFY(refused(Slot::broadcaster, from_hex(v1_hex))); // kind 01 in a grant slot
    }
    void D04_duplicate_scopes() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        auto f = v4_fields();
        f.scopes = {"chat:read", "chat:read"};
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void D05_unknown_tags() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        QVERIFY(refused(Slot::broadcaster, with_byte(from_hex(v4_hex), 5, 0x03))); // role 03
        QVERIFY(accepted(Slot::broadcaster, from_hex(v11_hex)));
        QVERIFY(refused(Slot::broadcaster, with_byte(from_hex(v11_hex), 7, 0x04))); // reason 04
    }
    void D07_generation_zero() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        auto f = v4_fields();
        f.generation = 0; // generation:u64 >= 1
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void D08_reauthorization_record_with_token() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v11_hex)));
        auto f = v11_fields();
        f.access = "A"; // grant rules: state 03 carries empty tokens
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void D09_changed_magic() {
        QVERIFY(accepted(Slot::application, from_hex(v1_hex)));
        QVERIFY(refused(Slot::application, with_byte(from_hex(v1_hex), 2, 0x42))); // `TWB`
    }
    void D06_active_without_tokens() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        auto f = v4_fields();
        f.access = "";
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
        f = v4_fields();
        f.refresh = "";
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    // C333P2A-1: further single-change "Decoding" and "Grant rules" refusals.
    void D10_reauthorization_reason_none() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v11_hex)));
        QVERIFY(refused(Slot::broadcaster, with_byte(from_hex(v11_hex), 7, 0x00)));
    }
    void D11_refresh_marker_with_reason() {
        const auto v10 = with_byte(from_hex(v4_hex), 6, 0x04);
        QVERIFY(accepted(Slot::broadcaster, v10));
        QVERIFY(refused(Slot::broadcaster, with_byte(v10, 7, 0x01)));
    }
    void D12_active_empty_user_id() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        auto f = v4_fields();
        f.user_id = "";
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void D13_secret_over_bound() {
        QVERIFY(accepted(Slot::application, application_bytes("cid-A", std::string(256, 's'))));
        QVERIFY(refused(Slot::application, application_bytes("cid-A", std::string(257, 's'))));
    }
    void D14_user_id_over_bound() {
        auto f = v4_fields();
        f.user_id = std::string(256, 'u');
        QVERIFY(accepted(Slot::broadcaster, grant_bytes(f)));
        f.user_id = std::string(257, 'u');
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void D15_grant_trailing_byte() {
        auto v4 = from_hex(v4_hex);
        QVERIFY(accepted(Slot::broadcaster, v4));
        v4.push_back(0x00);
        QVERIFY(refused(Slot::broadcaster, v4));
    }
    // V333I1-2 (I1 Codex fix round 1): a Slot value that no named slot covers is refused, never
    // read as the application slot (C333-UNREAD (1); an unnamed value never becomes a known one).
    void D16_unnamed_slot_refused() {
        QVERIFY(accepted(Slot::application, from_hex(v1_hex)));
        QVERIFY(refused(static_cast<Slot>(3), from_hex(v1_hex)));
    }
};

QTEST_GUILESS_MAIN(TwitchRecords)
#include "records_tests.moc"
