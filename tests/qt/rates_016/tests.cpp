// SPDX-License-Identifier: GPL-3.0-or-later
// RATES-016 (#872 codec stage, #1017) tests stage for docs/contracts/rate-sync-codecs-v1.md r8:
// one test per §6 X row and per named edge case (C872C-1's two X28 root variants, G872-4's
// WorkRef bounds). Expected bytes and classes are the contract's; nothing comes from a build.
// Codec, witness and probe rows meet the 872.36 stubs; store rows use the shipped readers on
// v24 stores built from the STORAGE-021 donor. X10, X14 and X20's v23 case are green controls
// (872.37).
#include "fixture.hpp"

#include "fake_ops02_update_hold.hpp"

namespace {
using namespace rates_016;
using storage_035_fixture::row;
namespace srvd = subathon::server::detail;
using Refusal = RateStoreRefusal;
using Extra = std::function<void(const Store &)>;

QString donor() { return qEnvironmentVariable("STORAGE_035_DONOR"); }

// The pinned v22 donor through the real private v23 rebuild, as STORAGE-035 builds it.
void build_v23(const s3::DisposableFile &file) {
    require(QFile::copy(donor(), file.path()), "Copy the stopped STORAGE-021 v22 donor");
    auto inspected = srvd::inspect_v22_pre_open(file.path(), s3::setup_profile);
    require(std::holds_alternative<srvd::V22PreOpenWitness>(inspected), "Authentic v22 donor");
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open the donor");
    s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                           return srvd::enqueue_v23_rebuild(
                               std::get<srvd::V22PreOpenWitness>(inspected),
                               srvd::testing::FakeOps02UpdateHoldIssuer::issue(),
                               srvd::V23RebuildAccess::acquire(writer), {}, {}, std::move(done));
                       }),
                       23, 1);
    s3::shutdown_writer(writer);
}

// Replaces the stated old bytes at a zero-based offset (§6 mutations).
QByteArray edit(QByteArray bytes, qsizetype at, const QByteArray &old, const QByteArray &with) {
    require(bytes.mid(at, old.size()) == old, "The mutation's old bytes are at its offset");
    return bytes.replace(at, old.size(), with);
}
QByteArray zeros(qsizetype n) { return QByteArray(n, '\0'); }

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
// A codec call that must throw the §3 class; the 872.36 stub escapes to row().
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
RateSyncKeyLookup lookup(Store &s, std::string work_ref) {
    return call<RateSyncKeyLookup>(
        s, [&](const auto &ss) { return rate_sync::sync_key_lookup(ss, "I", work_ref); });
}
void outcome(const RateSyncKeyLookup &result, RateSyncKeyOutcome want, const char *what) {
    const auto *got = std::get_if<RateSyncKeyOutcome>(&result);
    require(got && *got == want, QString("%1: expected outcome %2").arg(what).arg(int(want)));
}
QByteArray scalar(const Store &s, const QString &sql) {
    const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QByteArray value;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(s.file.path());
        QSqlQuery q(db);
        require(db.open() && q.exec(sql) && q.next(), "Read one fixture value");
        value = q.value(0).toByteArray();
    }
    QSqlDatabase::removeDatabase(name);
    return value;
}

bool same(const RateSyncIntent &a, const RateSyncIntent &b) {
    const auto edges = [](const RateSyncIntent &v) {
        std::vector<std::pair<std::uint32_t, std::uint64_t>> out;
        for (const auto &e : v.edges)
            out.emplace_back(e.observation_index, e.quote_ordinal);
        return out;
    };
    return std::tie(a.installation, a.operation_key, a.decision, a.base, a.successor,
                    a.accepted_observation, a.policy, a.observations) ==
               std::tie(b.installation, b.operation_key, b.decision, b.base, b.successor,
                        b.accepted_observation, b.policy, b.observations) &&
           edges(a) == edges(b);
}
bool same(const RateSyncDecision &a, const RateSyncDecision &b) {
    const auto f = [](const RateSyncDecision &v) {
        return std::tie(v.installation, v.operation_key, v.decision, v.base, v.successor,
                        v.accepted_observation, v.attempt_evidence, v.expired,
                        v.accepted_at_utc_ms);
    };
    return f(a) == f(b);
}
bool same(const RateSyncOccurrence &a, const RateSyncOccurrence &b) {
    return std::tie(a.decision, a.successor, a.observation) ==
           std::tie(b.decision, b.successor, b.observation);
}
} // namespace

class Rates016Tests final : public QObject {
    Q_OBJECT

    s3::DisposableFile v23_, v24_;

    std::unique_ptr<Store> fresh(const s3::DisposableFile &base) {
        auto store = std::make_unique<Store>();
        base.copy_to(store->file);
        return store;
    }
    // Store A, or A23 from the v23 base: the closure, then the writer (§6, I872C-14).
    std::unique_ptr<Store> store_a(Closure c = {}, Extra pre = {}, Extra post = {},
                                   bool v23 = false) {
        auto s = fresh(v23 ? v23_ : v24_);
        if (pre)
            pre(*s);
        insert_closure(*s, c);
        if (post)
            post(*s);
        s->open();
        return s;
    }
    // Store B: the shipped manual base M2 / B2 / V2, then its closure (§6).
    std::unique_ptr<Store> store_b(Closure c = closure_b(), Extra post = {}, bool pinned = false) {
        auto s = fresh(v24_);
        s->open();
        save(*s, manual("K2", "E", "B2", "V2", "M2", pinned), manual_basis);
        s->close();
        insert_closure(*s, c);
        if (post)
            post(*s);
        s->open();
        return s;
    }
    static Extra occurrence(QByteArray decision, QByteArray revision, QByteArray body) {
        return [=](const Store &s) {
            s.insert("INSERT INTO subathon_rate_sync_publication_occurrences VALUES(?,?,?,?,?)",
                     {decision, revision, blob("O2"), rso_id, body});
        };
    }

  private slots:
    void initTestCase() {
        row([this] {
            build_v23(v23_);
            v23_.copy_to(v24_);
            SqliteWriter writer;
            require(writer.open(v24_.path(), s3::setup_profile) == StorageError::none,
                    "Open the v23 copy");
            s3::expect_current(storage_035_fixture::advance(writer), 24, 1);
        });
    }

    // §8 encoder rows: encode(X-row inputs) equals the literal bytes, and decode inverts it.
    void x_rows_round_trip() {
        row([] {
            using namespace rate_sync;
            require(encode_key("W1") == x1 && decode_key(x1) == "W1", "X1");
            require(encode_occurrence(x2_in) == x2 && same(decode_occurrence(x2), x2_in), "X2");
            require(encode_intent(x3_in) == x3 && same(decode_intent(x3), x3_in), "X3");
            require(encode_decision(x4_in) == x4 && same(decode_decision(x4), x4_in), "X4");
            require(encode_key("W2") == x5k && decode_key(x5k) == "W2", "X5k");
            require(encode_intent(x5i_in) == x5i && same(decode_intent(x5i), x5i_in), "X5i");
            require(encode_decision(x5_in) == x5 && same(decode_decision(x5), x5_in), "X5");
            require(encode_occurrence(x5o_in) == x5o && same(decode_occurrence(x5o), x5o_in),
                    "X5o");
        });
    }
    // G872-4: work_ref 1 and 248 bytes encode (9 and 256 bytes); 249 refuses (X7); a key
    // declaring 0 bytes (X6) or 249 bytes (the field limit) refuses on decode.
    void g872_4_work_ref_bounds() {
        row([] {
            using namespace rate_sync;
            const std::string one(1, 'W'), max(248, 'W'), over(249, 'W');
            require(encode_key(one) == hex("52534b31 00000001 57") &&
                        decode_key(encode_key(one)) == one,
                    "One-byte work_ref");
            const auto key = hex("52534b31 000000f8") + QByteArray(248, 'W');
            require(key.size() == 256 && encode_key(max) == key && decode_key(key) == max,
                    "248-byte work_ref");
            throws(Refusal::resource_limit, "X7 encode", [&] { return encode_key(over); });
            throws(Refusal::invalid_retained_data, "Empty work_ref",
                   [] { return decode_key(hex("52534b31 00000000")); });
            throws(Refusal::resource_limit, "249-byte field",
                   [] { return decode_key(hex("52534b31 000000f9") + QByteArray(249, 'W')); });
        });
    }
    // §4 witness: true on the verified v24 store, false on v23.
    void relation_witness() {
        row([this] {
            for (const bool v23 : {false, true}) {
                auto s = fresh(v23 ? v23_ : v24_);
                s->open();
                require(
                    call<bool>(*s, [](const auto &ss) { return srvd::rate_sync_relation(ss); }) ==
                        !v23,
                    "rate_sync_relation holds exactly at v24");
            }
        });
    }

    // Positive reads: head() and revision() return the literal successors.
    void store_a_reads() {
        row([this] {
            auto s = store_a();
            snapshot_is(head(*s), s1, "Store A head");
            snapshot_is(revision(*s, "S1"), s1, "Store A revision S1");
        });
    }
    void store_b_reads() {
        row([this] {
            auto s = store_b();
            snapshot_is(head(*s), s2, "Store B head");
            snapshot_is(revision(*s, "S2"), s2, "Store B revision S2");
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
            refused(head(*store_a(c)), Refusal::invalid_retained_data, "X6");
        });
    }
    void x7_over_cap_work_ref_lookup() {
        row([this] {
            auto s = store_a();
            const auto result = lookup(*s, std::string(249, 'W'));
            refused(result, Refusal::resource_limit, "X7 lookup");
        });
    }
    void x8_trailing_byte_or_magic() {
        row([this] {
            Closure c;
            c.body = x2 + zeros(1);
            refused(head(*store_a(c)), Refusal::invalid_retained_data, "X8 trailing byte");
            c.body = edit(x2, 0, hex("52534f31"), hex("52534f32"));
            refused(head(*store_a(c)), Refusal::invalid_retained_data, "X8 magic");
        });
    }
    void x9_rso1_body_over_cap() {
        row([this] {
            Closure c;
            c.body = x2 + zeros(763);
            refused(head(*store_a(c)), Refusal::resource_limit, "X9");
        });
    }
    // Green control (872.37): shipped read_decision refuses the unknown sync pair first.
    void x10_unknown_occurrence_format_control() {
        row([this] {
            Closure c;
            c.occurrence_format = "subathon.internal.rate-sync-occurrence.v2";
            refused(head(*store_a(c)), Refusal::unsupported_retained_data, "X10");
            c.body = x2 + zeros(763);
            refused(head(*store_a(c)), Refusal::unsupported_retained_data, "X10 785 bytes");
        });
    }
    void x11_mixed_decision_pair() {
        row([this] {
            Closure c;
            c.decision_format = rate_fixture::rdc_format;
            refused(head(*store_a(c)), Refusal::invalid_retained_data, "X11");
        });
    }
    void x12_expired_list() {
        row([this] {
            const auto old = hex("00000001 00000000");
            for (const auto *variant : {"00000002 00000001 00000000", "00000002 00000000 00000000",
                                        "00000001 00000001"}) {
                auto c = closure_b();
                c.decision_body = edit(x5, 53, old, hex(variant));
                refused(head(*store_b(c)), Refusal::invalid_retained_data, variant);
            }
        });
    }
    void x12p_index_names_a_pin() {
        row([this] {
            auto c = closure_b();
            c.revision_document = rate_fixture::snapshot_bytes(pinned_successor());
            refused(head(*store_b(c, {}, true)), Refusal::invalid_retained_data, "X12p");
        });
    }
    void x13_option_tag() {
        row([this] {
            Closure c;
            c.decision_body = edit(x4, 56, hex("00"), hex("02"));
            refused(head(*store_a(c)), Refusal::invalid_retained_data, "X13");
        });
    }
    // Green control (872.37): the v23 dispatch is unchanged.
    void x14_v23_control() {
        row([this] {
            Closure c;
            c.with_occurrence = false;
            refused(retry_x1(*store_a(c, {}, {}, true)), Refusal::unsupported_retained_data, "X14");
        });
    }
    void x15_manual_key_equal_to_rsk1() {
        row([this] {
            auto s = store_b();
            save(*s, manual(text(x1), "S2", "B3", "V3", "M3", true), manual_basis);
            const auto read = head(*s);
            const auto *after = std::get_if<core::EffectiveRateSnapshot>(&read);
            require(after && after->data().snapshot_ref == "B3",
                    "X15 reads as a manual introduction");
        });
    }
    void x16_manual_retry_on_sync_key() {
        row([this] { refused(retry_x1(*store_a()), Refusal::identity_conflict, "X16"); });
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
            refused(head(*store_a(c, o9)), Refusal::invalid_retained_data, "X17");
        });
    }
    void x18_field_limit() {
        row([this] {
            Closure c;
            c.body = edit(x2, 4, hex("00000002 4431"), hex("0000012c") + QByteArray(300, 'D'));
            require(c.body.size() == 320, "X18 body is 320 bytes");
            refused(head(*store_a(c)), Refusal::resource_limit, "X18");
        });
    }
    void x19_count_limit() {
        row([this] {
            Closure c;
            c.decision_body = edit(x4, 52, hex("00000000"), hex("00000401") + zeros(4100));
            require(c.decision_body.size() == 4157, "X19 decision is 4,157 bytes");
            refused(head(*store_a(c)), Refusal::resource_limit, "X19");
        });
    }
    // v24 refuses the 9,774-byte RSD1 in preflight; the v23 case is a green control (872.37).
    void x20_rsd1_limit_by_witness() {
        row([this] {
            Closure c;
            c.decision_body = x4 + zeros(9717);
            refused(retry_x1(*store_a(c)), Refusal::resource_limit, "X20 v24");
            c.with_occurrence = false;
            refused(retry_x1(*store_a(c, {}, {}, true)), Refusal::unsupported_retained_data,
                    "X20 v23 control");
        });
    }
    void x21_construction_time() {
        row([this] {
            auto c = closure_b();
            c.revision_document = rate_fixture::snapshot_bytes(successor("S2", "B2", {}, "O2"));
            refused(head(*store_b(c)), Refusal::invalid_retained_data, "X21");
        });
    }
    void x22_missing_occurrence() {
        row([this] {
            Closure c;
            c.with_occurrence = false;
            refused(head(*store_a(c)), Refusal::invalid_retained_data, "X22");
        });
    }
    void x23_manual_occurrence_on_sync_decision() {
        row([this] {
            const Extra v9 = [](const Store &s) {
                s.insert("INSERT INTO subathon_rate_occurrences VALUES(?,?,?,?)",
                         {blob("V9"), blob("D2"), blob("S2"),
                          scalar(s, "SELECT body FROM subathon_rate_occurrences "
                                    "WHERE override_ref=X'5632'")});
            };
            refused(head(*store_b(closure_b(), v9)), Refusal::invalid_retained_data, "X23");
        });
    }
    void x24_occurrence_on_manual_decision_or_wrong_successor() {
        row([this] {
            auto s = store_b(closure_b(), occurrence("M2", "B2", x24_body));
            refused(revision(*s, "B2"), Refusal::invalid_retained_data, "X24 manual decision");
            auto c = closure_b();
            c.occurrence_revision = "B2";
            refused(revision(*store_b(c), "S2"), Refusal::invalid_retained_data, "X24 successor");
        });
    }
    void x25_lookup_sync() {
        row([this] { outcome(lookup(*store_a(), "W1"), RateSyncKeyOutcome::sync, "X25"); });
    }
    void x26_lookup_absent() {
        row([this] { outcome(lookup(*store_a(), "W9"), RateSyncKeyOutcome::absent, "X26"); });
    }
    void x27_lookup_other_kind() {
        row([this] {
            auto s = store_b();
            save(*s, manual(text(x1), "S2", "B3", "V3", "M3", true), manual_basis);
            outcome(lookup(*s, "W1"), RateSyncKeyOutcome::other_kind, "X27");
        });
    }
    // V872C-1: a decisionless S2 named by a sync occurrence.
    void x28_decisionless_revision() {
        row([this] {
            auto c = closure_b();
            c.with_decision = c.with_occurrence = false;
            auto s = store_b(c, occurrence("M2", "S2", x28_body));
            refused(revision(*s, "S2"), Refusal::invalid_retained_data, "X28 revision S2");
            refused(head(*s), Refusal::invalid_retained_data, "X28 head");
        });
    }
    // V872C-3 and C872C-1: root E named by a sync occurrence, without and with decision D3.
    void x28_root_variants() {
        row([this] {
            const auto root = occurrence("M2", "E", x28_root_body);
            refused(revision(*store_b(closure_b(), root), "E"), Refusal::invalid_retained_data,
                    "X28 root without D3");
            const Extra with_d3 = [root](const Store &s) {
                root(s);
                s.insert("INSERT INTO subathon_rate_decisions VALUES(?,?,?,?,?,?,?,?,?)",
                         {blob("D3"), blob("I"), d3_key, blob("B2"), blob("E"), rsi_id, d3_intent,
                          rsd_id, d3_decision});
            };
            refused(revision(*store_b(closure_b(), with_d3), "E"), Refusal::invalid_retained_data,
                    "X28 root with D3");
        });
    }
};

QTEST_GUILESS_MAIN(Rates016Tests)
#include "tests.moc"
