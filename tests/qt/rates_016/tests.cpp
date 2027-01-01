// SPDX-License-Identifier: GPL-3.0-or-later
// RATES-016 (#872 codec stage, #1017) tests stage: one test per X row and normative clause of
// docs/contracts/rate-sync-codecs-v1.md r8, both X28 root variants (C872C-1) and G872-4. Expected
// values are the contract's, never a build's. Codec rows meet the 872.36 stubs; store rows use the
// shipped readers on new stores of release 1. *_control slots pass before the implementation
// (872.37). #738: on the plain list the program runs the witness and the three *_v23_control slots,
// which keep their names, on a real store of version 21, on the shipped list all others.
#include "fixture.hpp"

namespace {
using namespace rates_016;
using storage_035_fixture::row;
using Refusal = RateStoreRefusal;

// Replaces the stated old bytes at a zero-based offset (§6 mutations).
QByteArray edit(QByteArray bytes, qsizetype at, const QByteArray &old, const QByteArray &with) {
    require(bytes.mid(at, old.size()) == old, "The mutation's old bytes are at its offset");
    return bytes.replace(at, old.size(), with);
}
QByteArray zeros(qsizetype n) { return QByteArray(n, '\0'); }

// Runs every case of a slot and reports each failure, so no case hides behind another.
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

QString name(Refusal why) {
    constexpr const char *names[]{
        "denied",           "stale",          "preview_changed",       "identity_conflict",
        "invalid_proposal", "resource_limit", "invalid_retained_data", "unsupported_retained_data",
        "unavailable"};
    return names[int(why)];
}
QString describe(const auto &result) {
    if (const auto *why = std::get_if<Refusal>(&result))
        return name(*why);
    return QString("a value (alternative %1)").arg(result.index());
}
void refused(const auto &result, Refusal expected, const char *what) {
    const auto *why = std::get_if<Refusal>(&result);
    require(why && *why == expected,
            QString("%1: expected %2, got %3").arg(what, name(expected), describe(result)));
}
void snapshot_is(const RateRevisionResult &result, const core::EffectiveRateSnapshotInput &want,
                 const char *what) {
    const auto *s = std::get_if<core::EffectiveRateSnapshot>(&result);
    require(s && rate_fixture::snapshot_bytes(*s) == rate_fixture::snapshot_bytes(want),
            QString("%1: expected the literal successor, got %2").arg(what).arg(describe(result)));
}
// A codec call that must throw the §3 class; the 872.36 stub escapes as an exception.
template <class Body> void throws(Refusal expected, const char *what, Body body) {
    try {
        (void)body();
    } catch (Refusal why) {
        require(why == expected,
                QString("%1: got %2, expected %3").arg(what, name(why), name(expected)));
        return;
    }
    require(false, QString("%1: no refusal").arg(what));
}

RateRevisionResult head(Store &s) {
    return call<RateRevisionResult>(
        s, [](const auto &ss) { return SqliteRateOverrideUnit(ss).head(); });
}
RateRevisionResult revision(Store &s, std::string ref) {
    return call<RateRevisionResult>(
        s, [&](const auto &ss) { return SqliteRateOverrideUnit(ss).revision(ref); });
}
// A manual retry under key X1: the shipped recovery looks the key up first.
RateRecoveryResult retry_x1(Store &s) {
    const auto input = manual(text(x1), "S1", "B9", "V9", "M9", true);
    return call<RateRecoveryResult>(s, [&](const auto &ss) {
        rate_fixture::Authority source;
        return SqliteRateOverrideUnit(ss).recover(source, rate_fixture::literal_rate_trust(), input,
                                                  {input, manual_basis, {}});
    });
}
RateSyncKeyLookup lookup(Store &s, std::string work_ref, std::string installation = "I") {
    return call<RateSyncKeyLookup>(
        s, [&](const auto &ss) { return rate_sync::sync_key_lookup(ss, installation, work_ref); });
}
void outcome(const RateSyncKeyLookup &result, RateSyncKeyOutcome want, const char *what) {
    const auto *got = std::get_if<RateSyncKeyOutcome>(&result);
    require(got && *got == want, QString("%1: expected outcome %2").arg(what).arg(int(want)));
}
} // namespace

class Rates016Tests final : public QObject {
    Q_OBJECT

    Bases b_;

    // The marker of version 21 admits the rates, and the relation of the sync occurrences is
    // absent.
    std::unique_ptr<Store> older(const Closure &c) {
        const auto base = b_.fresh();
        require(
            base->sql("SELECT migration_id FROM subathon_migration_history WHERE version=21 AND "
                      "NOT EXISTS(SELECT 1 FROM sqlite_schema WHERE "
                      "name='subathon_rate_sync_publication_occurrences')",
                      {}, false) == "milestone-slot-interruption-storage-v1",
            "The marker of version 21 without the relation");
        base->open();
        require(std::holds_alternative<core::EffectiveRateSnapshot>(head(*base)),
                "The marker admits the first rates");
        return b_.store_a(c);
    }

  private slots:
    void initTestCase() {
        row([this] { b_.build(); });
    }
    // §4 witness: true on a reopened store of release 1, false on one of version 21.
    void relation_witness() {
        row([this] {
            auto s = b_.fresh();
            s->open();
            s3::expect_rows(storage_035_fixture::history(*s->writer),
                            rate_stores::plain ? s3::expected_history(21)
                                               : frozen_v38::release_history(),
                            "The exact history");
            require(call<bool>(*s, [](const auto &ss) { return detail::rate_sync_relation(ss); }) ==
                        !rate_stores::plain,
                    "rate_sync_relation holds exactly on release 1");
        });
    }

#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
  private:
#endif
    // Control: below the witness the sync IDs keep the column caps (Q4).
    void rsi1_v23_control() {
        row([this] {
            Closure c;
            c.intent = x3 + zeros(206364);
            c.with_occurrence = false;
            refused(retry_x1(*older(c)), Refusal::unsupported_retained_data, "RSI1 v23");
        });
    }
    // Control (872.37): the v23 dispatch is unchanged (Q4).
    void x14_v23_control() {
        row([this] {
            Closure c;
            c.with_occurrence = false;
            refused(retry_x1(*older(c)), Refusal::unsupported_retained_data, "X14");
        });
    }
    // Control (872.37): below the witness the sync IDs keep the column caps (Q4).
    void x20_v23_control() {
        row([this] {
            Closure c;
            c.decision_body = x4 + zeros(9717);
            c.with_occurrence = false;
            refused(retry_x1(*older(c)), Refusal::unsupported_retained_data, "X20 v23");
        });
    }

#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
  private:
#else
  private slots:
#endif
    // §8 encoder rows: encode(X-row inputs) equals the literal bytes, and decode inverts it. That
    // pins each field non-default in some row; X12 [1] covers the zero expired index (C016T-6).
    void x_rows_round_trip() {
        row([] {
            using namespace rate_sync;
            const auto exact = [](const char *id, QByteArray encoded, const QByteArray &bytes,
                                  QByteArray reencoded) {
                require(encoded == bytes && reencoded == bytes, id);
            };
            exact("X1", encode_key("W1"), x1, encode_key(decode_key(x1)));
            exact("X2", encode_occurrence(x2_in), x2, encode_occurrence(decode_occurrence(x2)));
            exact("X3", encode_intent(x3_in), x3, encode_intent(decode_intent(x3)));
            exact("X4", encode_decision(x4_in), x4, encode_decision(decode_decision(x4)));
            exact("X5k", encode_key("W2"), x5k, encode_key(decode_key(x5k)));
            exact("X5i", encode_intent(x5i_in), x5i, encode_intent(decode_intent(x5i)));
            exact("X5", encode_decision(x5_in), x5, encode_decision(decode_decision(x5)));
            exact("X5o", encode_occurrence(x5o_in), x5o, encode_occurrence(decode_occurrence(x5o)));
            // I016T-8: X3 with Basis P, [O1, O2], [(1, 2)]: 46 + (5 + 16 + 16) = 83 bytes.
            const RateSyncIntent x3b_in{"I",  text(x1), "D1",         "E",     "S1",
                                        "O1", "P",      {"O1", "O2"}, {{1, 2}}};
            const auto x3b = x3.left(46) + hex("00000001 50 00000002 00000002 4f31 00000002 4f32 "
                                               "00000001 00000001 0000000000000002");
            exact("X3b", encode_intent(x3b_in), x3b, encode_intent(decode_intent(x3b)));
            // V016T-3: accepted O9 outside the Basis, policy Q, edge (0, 3): 46 + 5 + 10 + 16 = 77.
            const RateSyncIntent x3c_in{"I",  text(x1), "D1",   "E",     "S1",
                                        "O9", "Q",      {"O1"}, {{0, 3}}};
            const auto x3c =
                edit(x3, 45, hex("31"), hex("39")).left(46) +
                hex("00000001 51 00000001 00000002 4f31 00000001 00000000 0000000000000003");
            exact("X3c", encode_intent(x3c_in), x3c, encode_intent(decode_intent(x3c)));
        });
    }
    // G872-4: work_ref 1 and 248 bytes encode (9 and 256 bytes); 249 refuses (X7); a key
    // declaring 0 bytes (X6) or 249 bytes (the field limit) refuses on decode.
    void g872_4_work_ref_bounds() {
        row([] {
            using namespace rate_sync;
            const std::string one(1, 'W'), max(248, 'W'), over(249, 'W');
            const auto key = hex("52534b31 000000f8") + QByteArray(248, 'W');
            all({{"1 byte",
                  [&] {
                      require(encode_key(one) == hex("52534b31 00000001 57") &&
                                  decode_key(encode_key(one)) == one,
                              "One-byte work_ref");
                  }},
                 {"248 bytes",
                  [&] {
                      require(key.size() == 256 && encode_key(max) == key && decode_key(key) == max,
                              "248-byte work_ref");
                  }},
                 {"249 on encode",
                  [&] { throws(Refusal::resource_limit, "X7", [&] { return encode_key(over); }); }},
                 {"0 on decode",
                  [] {
                      throws(Refusal::invalid_retained_data, "Empty",
                             [] { return decode_key(hex("52534b31 00000000")); });
                  }},
                 {"249 on decode", [] {
                      throws(Refusal::resource_limit, "249", [] {
                          return decode_key(hex("52534b31 000000f9") + QByteArray(249, 'W'));
                      });
                  }}});
        });
    }
    // §3 on encode (872.39): a field over its limit and a list over its count limit are
    // resource_limit, for a 257-byte RSO1 ref, 17 RSI1 observations and 1,025 RSD1 indices.
    void encode_limits() {
        row([] {
            using namespace rate_sync;
            auto intent = x3_in;
            auto decision = x4_in;
            intent.observations.assign(17, "O1");
            decision.expired.assign(1025, 0);
            const auto limit = [](auto encode) {
                return [encode] { throws(Refusal::resource_limit, "encode", encode); };
            };
            all({{"RSO1",
                  limit([] { return encode_occurrence({std::string(257, 'D'), "S1", "O1"}); })},
                 {"RSI1", limit([=] { return encode_intent(intent); })},
                 {"RSD1", limit([=] { return encode_decision(decision); })}});
        });
    }
    // Positive reads: head() and revision() return the literal successors.
    void store_a_reads() {
        row([this] {
            auto s = b_.store_a();
            all({{"head", [&] { snapshot_is(head(*s), s1, "Store A head"); }},
                 {"revision", [&] { snapshot_is(revision(*s, "S1"), s1, "Store A S1"); }}});
        });
    }
    void store_b_reads() {
        row([this] {
            auto s = b_.store_b();
            all({{"head", [&] { snapshot_is(head(*s), s2, "Store B head"); }},
                 {"revision", [&] { snapshot_is(revision(*s, "S2"), s2, "Store B S2"); }}});
        });
    }

    // §4 decode check base != successor: X3 and X4 offset 29, base E -> S1. The decisions
    // CHECK(base_ref<>successor_ref) means the column agreement check always co-fires.
    void decode_base_equals_successor() {
        row([this] {
            Closure c;
            const auto old = hex("00000001 45"), with = hex("00000002 5331");
            c.intent = edit(x3, 29, old, with);
            c.decision_body = edit(x4, 29, old, with);
            refused(head(*b_.store_a(c)), Refusal::invalid_retained_data, "Base equals successor");
        });
    }
    // §4 step 1: D2 names base E (column and X5i/X5 offset 29) while S2's parent is B2.
    void step1_parent_is_base() {
        row([this] {
            auto c = closure_b();
            const auto old = hex("00000002 4232"), with = hex("00000001 45");
            c.base = "E";
            c.parent = "B2";
            c.intent = edit(x5i, 29, old, with);
            c.decision_body = edit(x5, 29, old, with);
            refused(head(*b_.store_b(c)), Refusal::invalid_retained_data, "Parent is not the base");
        });
    }
    // §4 step 4: the O1 row differs from the source S1 embeds (co-fires with step 5).
    void step4_embedded_source() {
        row([this] {
            Closure c;
            c.observation_document = rob("O1", "1.31");
            refused(head(*b_.store_a(c)), Refusal::invalid_retained_data, "1.31");
        });
    }
    // §4 step 4 (V016T-1): a Basis-only O3 (X3 Basis [O1, O3], edge (0, 1), 83 bytes) is valid;
    // its row with one trailing byte does not decode as ROB1.
    void step4_basis_only_observation() {
        row([this] {
            const auto basis = [this](QByteArray o3) {
                Closure c; // T2: the encoder's RSI1 for Basis [O1, O3], edge (0, 1)
                c.intent = rate_sync::encode_intent(
                    {"I", text(x1), "D1", "E", "S1", "O1", "P", {"O1", "O3"}, {{0, 1}}});
                const Extra o3_row = [o3](const Store &s) {
                    s.insert("INSERT INTO subathon_rate_observations VALUES(?,?,?)",
                             {blob("O3"), rate_fixture::rob_format, o3});
                };
                return head(*b_.store_a(c, o3_row));
            };
            all({{"Valid", [&] { snapshot_is(basis(rob("O3")), s1, "Basis-only O3"); }},
                 {"Malformed", [&] {
                      refused(basis(rob("O3") + zeros(1)), Refusal::invalid_retained_data, "O3");
                  }}});
        });
    }
    // V016T-2(i), V016T-5, C016T-1: A plus a valid O9 row reads S1; then only RSI1's accepted
    // ref (X3 offset 45) or only both envelopes' installation (X3, X4 offset 8; column I) changes.
    void shared_field_mismatch() {
        row([this] {
            const Extra o9 = [](const Store &s) {
                s.insert("INSERT INTO subathon_rate_observations VALUES(?,?,?)",
                         {blob("O9"), rate_fixture::rob_format, rob("O9")});
            };
            Closure c;
            all({{"Control", [&] { snapshot_is(head(*b_.store_a(c, o9)), s1, "With O9"); }},
                 {"RSI1 accepted O9",
                  [&] {
                      c.intent = edit(x3, 45, hex("31"), hex("39"));
                      refused(head(*b_.store_a(c, o9)), Refusal::invalid_retained_data, "RSI1");
                  }},
                 {"Installation J", [&] {
                      Closure d;
                      d.intent = edit(x3, 8, hex("49"), hex("4a"));
                      d.decision_body = edit(x4, 8, hex("49"), hex("4a"));
                      refused(head(*b_.store_a(d, o9)), Refusal::invalid_retained_data, "Column");
                  }}});
        });
    }
    // §3 preflight: a 206,441-byte RSI1 (X3 + 206,364 x 00) under the v24 witness.
    void rsi1_limit_v24() {
        row([this] {
            Closure c;
            c.intent = x3 + zeros(206364);
            refused(retry_x1(*b_.store_a(c)), Refusal::resource_limit, "RSI1 v24");
        });
    }
    void x6_empty_work_ref_key() {
        row([this] {
            Closure c;
            const auto old = hex("0000000a 52534b31 00000002 5731");
            const auto key = hex("52534b31 00000000");
            c.key = key;
            c.intent = edit(x3, 9, old, hex("00000008") + key);
            c.decision_body = edit(x4, 9, old, hex("00000008") + key);
            refused(head(*b_.store_a(c)), Refusal::invalid_retained_data, "X6");
        });
    }
    void x7_over_cap_work_ref_lookup() {
        row([this] {
            refused(lookup(*b_.store_a(), std::string(249, 'W')), Refusal::resource_limit, "X7");
        });
    }
    void x8_trailing_byte_or_magic() {
        row([this] {
            const auto bad = Refusal::invalid_retained_data;
            all({{"RSI1 trailing",
                  [&] {
                      throws(bad, "RSI1", [] { return rate_sync::decode_intent(x3 + zeros(1)); });
                  }},
                 {"RSD1 trailing",
                  [&] {
                      throws(bad, "RSD1", [] { return rate_sync::decode_decision(x4 + zeros(1)); });
                  }},
                 {"Trailing byte",
                  [this] {
                      Closure c;
                      c.body = x2 + zeros(1);
                      refused(head(*b_.store_a(c)), Refusal::invalid_retained_data, "X8");
                  }},
                 {"Magic", [this] {
                      Closure c;
                      c.body = edit(x2, 0, hex("52534f31"), hex("52534f32"));
                      refused(head(*b_.store_a(c)), Refusal::invalid_retained_data, "X8");
                  }}});
        });
    }
    void x9_rso1_body_over_cap() {
        row([this] {
            Closure c;
            c.body = x2 + zeros(763);
            refused(head(*b_.store_a(c)), Refusal::resource_limit, "X9");
        });
    }
    // Control (872.37): shipped read_decision refuses the unknown sync pair first.
    void x10_unknown_occurrence_format_control() {
        row([this] {
            Closure c;
            c.occurrence_format = "subathon.internal.rate-sync-occurrence.v2";
            all({{"X2 body",
                  [&] {
                      refused(head(*b_.store_a(c)), Refusal::unsupported_retained_data, "X10");
                  }},
                 {"785-byte body", [&] {
                      auto d = c;
                      d.body = x2 + zeros(763);
                      refused(head(*b_.store_a(d)), Refusal::unsupported_retained_data, "X10");
                  }}});
        });
    }
    void x11_mixed_decision_pair() {
        row([this] {
            Closure c;
            c.decision_format = rate_fixture::rdc_format;
            refused(head(*b_.store_a(c)), Refusal::invalid_retained_data, "X11");
        });
    }
    void x12_expired_list() {
        row([this] {
            const auto variant = [this](const char *with) {
                return [this, with] {
                    auto c = closure_b();
                    c.decision_body = edit(x5, 53, hex("00000001 00000000"), hex(with));
                    refused(head(*b_.store_b(c)), Refusal::invalid_retained_data, with);
                };
            };
            all({{"[1, 0]", variant("00000002 00000001 00000000")},
                 {"[0, 0]", variant("00000002 00000000 00000000")},
                 {"[1]", variant("00000001 00000001")}});
        });
    }
    void x12p_index_names_a_pin() {
        row([this] {
            auto c = closure_b();
            c.revision_document = rate_fixture::snapshot_bytes(pinned_successor());
            refused(head(*b_.store_b(c, {}, true)), Refusal::invalid_retained_data, "X12p");
        });
    }
    void x13_option_tag() {
        row([this] {
            Closure c;
            c.decision_body = edit(x4, 56, hex("00"), hex("02"));
            refused(head(*b_.store_a(c)), Refusal::invalid_retained_data, "X13");
        });
    }
    void x15_manual_key_equal_to_rsk1() {
        row([this] {
            auto s = b_.store_b();
            save(*s, manual(text(x1), "S2", "B3", "V3", "M3", true), manual_basis);
            const auto read = head(*s);
            const auto *after = std::get_if<core::EffectiveRateSnapshot>(&read);
            require(after && after->data().snapshot_ref == "B3",
                    "X15 reads as a manual introduction");
        });
    }
    void x16_manual_retry_on_sync_key() {
        row([this] { refused(retry_x1(*b_.store_a()), Refusal::identity_conflict, "X16"); });
    }
    void x17_unrelated_observation() {
        row([this] {
            Closure c;
            c.body = edit(x2, 21, hex("31"), hex("39"));
            c.occurrence_observation = "O9";
            const Extra o9 = [](const Store &s) {
                s.insert("INSERT INTO subathon_rate_observations VALUES(?,?,?)",
                         {blob("O9"), rate_fixture::rob_format, rob("O9")});
            };
            refused(head(*b_.store_a(c, o9)), Refusal::invalid_retained_data, "X17");
        });
    }
    void x18_field_limit() {
        row([this] {
            Closure c;
            c.body = edit(x2, 4, hex("00000002 4431"), hex("0000012c") + QByteArray(300, 'D'));
            require(c.body.size() == 320, "X18 body is 320 bytes");
            refused(head(*b_.store_a(c)), Refusal::resource_limit, "X18");
        });
    }
    void x19_count_limit() {
        row([this] {
            Closure c;
            c.decision_body = edit(x4, 52, hex("00000000"), hex("00000401") + zeros(4100));
            require(c.decision_body.size() == 4157, "X19 decision is 4,157 bytes");
            refused(head(*b_.store_a(c)), Refusal::resource_limit, "X19");
        });
    }
    // The 9,774-byte RSD1 (X4 + 9,717 x 00) under the v24 witness.
    void x20_rsd1_limit_v24() {
        row([this] {
            Closure c;
            c.decision_body = x4 + zeros(9717);
            refused(retry_x1(*b_.store_a(c)), Refusal::resource_limit, "X20 v24");
        });
    }
    void x21_construction_time() {
        row([this] {
            auto c = closure_b();
            c.revision_document = rate_fixture::snapshot_bytes(successor("S2", "B2", {}, "O2"));
            refused(head(*b_.store_b(c)), Refusal::invalid_retained_data, "X21");
        });
    }
    void x22_missing_occurrence() {
        row([this] {
            Closure c;
            c.with_occurrence = false;
            refused(head(*b_.store_a(c)), Refusal::invalid_retained_data, "X22");
        });
    }
    void x23_manual_occurrence_on_sync_decision() {
        row([this] {
            const Extra v9 = [](const Store &s) {
                s.insert(
                    "INSERT INTO subathon_rate_occurrences VALUES(?,?,?,?)",
                    {blob("V9"), blob("D2"), blob("S2"),
                     s.sql("SELECT body FROM subathon_rate_occurrences WHERE override_ref=X'5632'",
                           {}, false)});
            };
            refused(head(*b_.store_b(closure_b(), v9)), Refusal::invalid_retained_data, "X23");
        });
    }
    void x24_occurrence_on_manual_decision_or_wrong_successor() {
        row([this] {
            all({{"Manual decision",
                  [this] {
                      auto s = b_.store_b(closure_b(), occurrence("M2", "B2", x24_body));
                      refused(revision(*s, "B2"), Refusal::invalid_retained_data, "X24");
                  }},
                 {"Wrong successor", [this] {
                      auto c = closure_b();
                      c.occurrence_revision = "B2";
                      refused(revision(*b_.store_b(c), "S2"), Refusal::invalid_retained_data,
                              "X24");
                  }}});
        });
    }
    void x25_lookup_sync() {
        row([this] { outcome(lookup(*b_.store_a(), "W1"), RateSyncKeyOutcome::sync, "X25"); });
    }
    void x26_lookup_absent() {
        row([this] { outcome(lookup(*b_.store_a(), "W9"), RateSyncKeyOutcome::absent, "X26"); });
    }
    // V016T-2(ii): §5 "runs the same installation and key select": key X1 under J is absent.
    void lookup_other_installation() {
        row([this] { outcome(lookup(*b_.store_a(), "W1", "J"), RateSyncKeyOutcome::absent, "J"); });
    }
    // V016T-2(iii): the found record is malformed (X13's tag 02); the read refusal propagates.
    void lookup_malformed_record() {
        row([this] {
            Closure c;
            c.decision_body = edit(x4, 56, hex("00"), hex("02"));
            refused(lookup(*b_.store_a(c), "W1"), Refusal::invalid_retained_data, "Malformed");
        });
    }
    void x27_lookup_other_kind() {
        row([this] {
            auto s = b_.store_b();
            save(*s, manual(text(x1), "S2", "B3", "V3", "M3", true), manual_basis);
            outcome(lookup(*s, "W1"), RateSyncKeyOutcome::other_kind, "X27");
        });
    }
    // V872C-1: a decisionless S2 named by a sync occurrence.
    void x28_decisionless_revision() {
        row([this] {
            auto c = closure_b();
            c.with_decision = c.with_occurrence = false;
            auto s = b_.store_b(c, occurrence("M2", "S2", x28_body));
            all({{"revision(S2)",
                  [&] { refused(revision(*s, "S2"), Refusal::invalid_retained_data, "X28"); }},
                 {"head()", [&] { refused(head(*s), Refusal::invalid_retained_data, "X28"); }}});
        });
    }
    // V872C-3: root E named by a sync occurrence.
    void x28_root_without_d3() {
        row([this] {
            auto s = b_.store_b(closure_b(), occurrence("M2", "E", x28_root_body));
            refused(revision(*s, "E"), Refusal::invalid_retained_data, "X28 root");
        });
    }
    // C872C-1: the same root occurrence beside the contradictory decision D3 (B2 -> E).
    void x28_root_with_d3() {
        row([this] {
            const auto root = occurrence("M2", "E", x28_root_body);
            const Extra with_d3 = [root](const Store &s) {
                root(s);
                s.insert("INSERT INTO subathon_rate_decisions VALUES(?,?,?,?,?,?,?,?,?)",
                         {blob("D3"), blob("I"), d3_key, blob("B2"), blob("E"), rsi_id, d3_intent,
                          rsd_id, d3_decision});
            };
            refused(revision(*b_.store_b(closure_b(), with_d3), "E"),
                    Refusal::invalid_retained_data, "X28 root with D3");
        });
    }
};

QTEST_GUILESS_MAIN(Rates016Tests)
#include "tests.moc"
