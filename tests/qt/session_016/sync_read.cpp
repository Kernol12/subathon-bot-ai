// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR2b: R7's sync read (credential-removal-sql-v1.md r2 R7, D7, D20; F11;
// V730R-8) on the #730 fixture lists, in the I016A-1 shape of rates_016/rules007_control.cpp and
// in its own translation unit so rates_016/fixture.hpp stays apart from the other fixtures.
// - fixture26: on the donor's v23 rebuild brought to 23, 24 or 25 and advanced to 26,
//   rate_sync_relation holds; store A's closure reads head() as s1's snapshot bytes; an X24-style
//   sync occurrence on store B's manual decision refuses invalid_retained_data. V730R-8's member
//   gates (sqlite_rate_overrides.cpp:928-937, :1054, :1174) read the relation in the last two.
// - fixture27 and fixture26other: rate_sync_relation is an exact set, so it is false at head 27
//   and under another identity at 26 (over-acceptance control).
#include "../rates_016/fixture.hpp"
#include "v26_entry.hpp"

namespace {
// Where an over-acceptance control runs, for its row name (T730P2B-4).
#if SESSION_016_FIXTURE_V27
[[maybe_unused]] constexpr const char *control_where = "at head 27";
#else
[[maybe_unused]] constexpr const char *control_where = "under another identity at 26";
#endif
using namespace rates_016;
using Row = std::pair<QString, std::function<void()>>;

// The donor through the real private v23 rebuild (rates_016::Bases::build), brought to `base` with
// the list's own entries outside the writer and advanced to the list's last entry. With
// `manual`, store B's manual base M2 / B2 / V2 is saved by the shipped save at the list's v25 head
// first, where the sync relation holds (as rules007_control.cpp saves it at v25), so the row's
// red is its own read at 26. Saved at v23, before the relation, X24 could never pass at 26.
std::unique_ptr<Store> at(const QString &donor, int base, bool manual = false) {
    static std::map<std::pair<int, bool>, s3::DisposableFile> cache;
    const auto [it, fresh] = cache.try_emplace({base, manual});
    if (fresh) {
        namespace sd = subathon::server::detail;
        require(QFile::copy(donor, it->second.path()), "Copy the stopped STORAGE-021 v22 donor");
        auto inspected = sd::inspect_v22_pre_open(it->second.path(), s3::setup_profile);
        require(std::holds_alternative<sd::V22PreOpenWitness>(inspected), "Authentic v22 donor");
        SqliteWriter writer;
        require(writer.open(it->second.path(), s3::setup_profile) == StorageError::none,
                "Open the donor");
        s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                               return sd::enqueue_v23_rebuild(
                                   std::get<sd::V22PreOpenWitness>(inspected),
                                   sd::testing::FakeOps02UpdateHoldIssuer::issue(),
                                   sd::V23RebuildAccess::acquire(writer), {}, {}, std::move(done));
                           }),
                           23, 1);
        s3::shutdown_writer(writer);
        const auto head = manual ? 25 : base;
        const auto &list = storage_035_fixture::production();
        for (const auto &e : list.entries)
            if (e.version <= head)
                session_016_v26::apply_step(it->second, e.statements, e.version, e.id,
                                            e.step_sha256_hex);
        if (manual) {
            Store b;
            it->second.copy_to(b.file);
            b.open();
            save(b, rates_016::manual("K2", "E", "B2", "V2", "M2", false), manual_basis);
            b.close();
            require(QFile::remove(it->second.path()), "Replace the v25 store with store B's");
            b.file.copy_to(it->second);
        }
        const auto top = list.entries.back().version;
        SqliteWriter advance;
        require(advance.open(it->second.path(), s3::setup_profile) == StorageError::none,
                "Open the store for the advance");
        s3::expect_current(storage_035_fixture::advance(advance), top, top - head);
        s3::shutdown_writer(advance);
    }
    auto store = std::make_unique<Store>();
    it->second.copy_to(store->file);
    return store;
}
[[maybe_unused]] bool relation(const QString &donor) {
    auto s = at(donor, 23);
    s->open();
    return call<bool>(*s, [](const auto &ss) { return detail::rate_sync_relation(ss); });
}
QString seen(const RateRevisionResult &result) {
    if (const auto *why = std::get_if<RateStoreRefusal>(&result))
        return QString("refusal %1").arg(int(*why));
    return "a value";
}
RateRevisionResult read(Store &s, std::optional<std::string> ref = {}) {
    return call<RateRevisionResult>(s, [&](const auto &ss) {
        const SqliteRateOverrideUnit unit(ss);
        return ref ? unit.revision(*ref) : unit.head();
    });
}
// V730P2B-2 (credential-removal-sql-v1.md:203): the stopped main file's digest and its WAL bytes.
std::pair<QByteArray, QByteArray> stopped_state(const Store &s) {
    QFile main(s.file.path()), wal(s.file.path() + "-wal");
    require(main.open(QIODevice::ReadOnly), "Read the stopped main file");
    return {QCryptographicHash::hash(main.readAll(), QCryptographicHash::Sha256),
            wal.open(QIODevice::ReadOnly) ? wal.readAll() : QByteArray{}};
}
// The three I016A-1 checks at 26 from `base`, each reported. X24's refusal also leaves the stopped
// main file and WAL as they were after the specimen was inserted.
[[maybe_unused]] void sync_read(const QString &donor, int base) {
    QStringList failures;
    const auto check = [&](const char *what, const std::function<QString()> &body) {
        try {
            if (const auto failure = body(); !failure.isEmpty())
                failures << QString("%1: %2").arg(what, failure);
        } catch (const std::exception &e) {
            failures << QString("%1: %2").arg(what, e.what());
        }
    };
    check("relation", [&] {
        auto s = at(donor, base);
        s->open();
        return call<bool>(*s, [](const auto &ss) { return detail::rate_sync_relation(ss); })
                   ? QString{}
                   : QString("rate_sync_relation does not hold at 26");
    });
    check("store A head", [&] {
        auto s = at(donor, base);
        insert_closure(*s, Closure{});
        s->open();
        const auto result = read(*s);
        const auto *snapshot = std::get_if<core::EffectiveRateSnapshot>(&result);
        return snapshot &&
                       rate_fixture::snapshot_bytes(*snapshot) == rate_fixture::snapshot_bytes(s1)
                   ? QString{}
                   : "head() is not s1, got " + seen(result);
    });
    check("X24 on store B", [&] {
        auto s = at(donor, 25, true); // store B is built at v25 for every row (I016A-1)
        insert_closure(*s, closure_b());
        occurrence("M2", "B2", x24_body)(*s);
        const auto before = stopped_state(*s);
        s->open();
        const auto result = read(*s, std::string("B2"));
        s->close();
        const auto *why = std::get_if<RateStoreRefusal>(&result);
        if (!why || *why != RateStoreRefusal::invalid_retained_data)
            return "revision(B2) is not invalid_retained_data, got " + seen(result);
        return stopped_state(*s) == before ? QString{}
                                           : QString("the refusal changed the main file or WAL");
    });
    require(failures.isEmpty(), failures.join(" | "));
}
} // namespace

namespace session_016 {
// The PR2b sync-read rows of this build (catalog_host_tests.cpp runs them).
std::vector<Row> sync_rows(const QString &donor) {
    std::vector<Row> rows;
#if SESSION_016_FIXTURE_V27 || SESSION_016_FIXTURE_OTHER_V26
    rows.emplace_back(
        QString("R7 sync relation off %1 (over-acceptance control)").arg(control_where), [donor] {
            require(!relation(donor), "rate_sync_relation is false where v26 must not route");
        });
#else
    for (const int base : {23, 24, 25})
        rows.emplace_back(QString("R7 sync read from v%1").arg(base),
                          [donor, base] { sync_read(donor, base); });
#endif
    return rows;
}
} // namespace session_016
