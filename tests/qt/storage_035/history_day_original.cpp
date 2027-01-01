// SPDX-License-Identifier: GPL-3.0-or-later
// #1574 cases E-J, sqlite-historical-display-v1.md §§3-4. wire() composes the expected bytes from
// the contract's layout, never through the store. Every row calls the public operation first.
#include "../storage_035/v38_entry.hpp"
#include "../support/sqlite_account_sessions_fixture.hpp"
#include "program/writer_profile.hpp"
#include "sqlite_history_day.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace {
using namespace storage_035_fixture;
using namespace std::chrono_literals;
namespace core = subathon::core;
using Tx = TransactionOutcome;
constexpr auto profile = subathon::server::program::production_profile.writer;
constexpr core::DisplayDay today = 2026y / 12 / 21, asked = 2026y / 12 / 19;
QByteArray iso(core::DisplayDay day) {
    const QDate date(int(day.year()), int(unsigned(day.month())), int(unsigned(day.day())));
    return date.toString(Qt::ISODate).toLatin1();
}

// The inputs of one batch, so a row can change any of them before the observations are made.
struct Reply {
    HistoryDayKey key{"I", "Frankfurter/ECB", "list-1", asked};
    std::vector<std::string> quotes{"CHF", "GBP", "USD"}, omitted{"CHF"};
    std::vector<std::pair<core::DisplayDay, core::FetchedRateObservationInput>> groups;

    void add(core::DisplayDay day, std::string ref, std::vector<core::RateQuoteInput> rates) {
        groups.push_back(
            {day, {{ref, key.provider, key.configuration, "request", "evidence"}, rates}});
        context().fetched_at_utc_ms = 1797849600123;
        context().source_rate_time.original_text = iso(day).toStdString();
    }
    core::RateObservationContext &context() { return groups.back().second.context; }
    std::vector<core::RateQuoteInput> &rates() { return groups.back().second.quotes; }
};
Reply one(std::string configuration = "list-1", std::string usd = "1.250",
          core::DisplayDay day = 2026y / 12 / 12) {
    Reply r;
    r.key.configuration = configuration;
    r.add(day, "a", {{"EUR", "USD", usd}, {"EUR", "GBP", "0.800"}});
    return r;
}
Reply split() {
    Reply r;
    r.add(asked, "a", {{"EUR", "USD", "1.250"}});
    r.add(2026y / 12 / 18, "b", {{"EUR", "GBP", "0.800"}});
    return r;
}
// `days` groups of `each` new codes, every rate a 2 with `zeros` decimal places.
Reply many(int days, int each, int zeros = 0) {
    const auto rate = "2" + (zeros ? "." + std::string(std::size_t(zeros), '0') : "");
    Reply r;
    r.quotes = r.omitted = {};
    for (int d = 0; d < days; ++d) {
        r.add(std::chrono::sys_days{asked} - std::chrono::days{d}, "o" + std::to_string(d), {});
        for (int i = d * each; i < (d + 1) * each; ++i) {
            r.quotes.push_back({char('A' + i / 676), char('A' + i / 26 % 26), char('A' + i % 26)});
            r.rates().push_back({"EUR", r.quotes.back(), rate});
        }
    }
    return r;
}
// 256 admitted codes, one of them returned.
Reply widest() {
    auto r = many(1, 255);
    r.quotes.push_back("EUR");
    r.omitted.assign(r.quotes.begin() + 1, r.quotes.end());
    r.rates().resize(1);
    return r;
}

QByteArray number(quint64 value, int width = 4) {
    QByteArray bytes;
    while (width--)
        bytes += char(value >> (8 * width));
    return bytes;
}
QByteArray text(const std::string &s) { return number(s.size()) + QByteArray::fromStdString(s); }
QByteArray maybe(const std::optional<std::string> &s) {
    return s ? number(1, 1) + text(*s) : number(0, 1);
}
QByteArray maybe(std::optional<std::int64_t> ms) {
    return ms ? number(1, 1) + number(quint64(*ms), 8) : number(0, 1);
}
QByteArray wire(const Reply &r) {
    auto out = "HDY1" + text(r.key.provider) + text(r.key.configuration) + iso(r.key.requested_day);
    for (const auto *list : {&r.quotes, &r.omitted}) {
        out += number(list->size());
        for (const auto &code : *list)
            out += QByteArray::fromStdString(code);
    }
    out += number(r.groups.size());
    for (const auto &[day, input] : r.groups) {
        const auto &c = input.context;
        auto body = "ROB1" + text(c.observation_ref) + text(c.provider_ref) +
                    text(c.configuration_ref) + text(c.request_ref) + text(c.source_evidence_ref) +
                    maybe(c.provider_snapshot_ref) + maybe(c.fetched_at_utc_ms) +
                    maybe(c.source_rate_time.original_text) + maybe(c.source_rate_time.utc_ms) +
                    maybe(c.publication_time.original_text) + maybe(c.publication_time.utc_ms) +
                    number(input.quotes.size());
        for (const auto &q : input.quotes)
            body += text(q.from_currency) + text(q.to_currency) + text(q.original_decimal);
        out += iso(day) + number(quint64(body.size())) + body;
    }
    return out;
}

// A result as its name, or as the bytes of every returned field in order.
QByteArray say(HistoryDayRefusal refusal) {
    constexpr const char *names[]{"invalid", "conflict",    "corrupt",
                                  "limit",   "unavailable", "feature_not_implemented"};
    return names[int(refusal)];
}
QByteArray say(HistoryDayStored stored) {
    return stored == HistoryDayStored::staged ? "staged" : "identical";
}
QByteArray say(const HistoryDayStoreResult &result) {
    return std::visit([](auto value) { return say(value); }, result);
}
QByteArray say(const HistoryDayFound &found, const HistoryDayKey &key) {
    if (const auto *refusal = std::get_if<HistoryDayRefusal>(&found))
        return say(*refusal);
    const auto *batch = std::get_if<HistoryDayBatch>(&found);
    if (!batch)
        return "missing";
    Reply r{key, batch->quotes, batch->omitted, {}};
    for (const auto &[day, observation] : batch->groups) {
        r.groups.push_back({day, {observation.data().context, {}}});
        for (const auto &q : observation.data().quotes)
            r.rates().push_back({q.from_currency, q.to_currency, q.rate.original()});
    }
    return wire(r);
}
void same(const QByteArray &actual, const QByteArray &wanted) {
    require(actual == wanted, QString("Got %1, expected %2").arg(actual.left(40), wanted.left(40)));
}

struct Db {
    s3::DisposableFile file;
    std::optional<SqliteWriter> writer;

    explicit Db(int predecessor = 0) {
        if (predecessor) {
            build_empty_v22(file);
            rebuild_v23(file);
            history_v33::build_v32(file);
            if (predecessor >= 33)
                rate_state_v34::build_v33(file, 32);
            if (predecessor >= 34)
                setup_sections_v35::build_v34(file, 33);
            if (predecessor >= 35)
                restore_review_v36::build_v35(file, 34);
            if (predecessor >= 36)
                timer_adjustments_v37::build_v36(file, 35);
            if (predecessor == 37)
                scene_publications_v38::build_v37(file, 36);
        } else {
            open();
            s3::expect_commit(s3::collect_migration<MigrationResult>([&](auto done) {
                                  return sd::enqueue_fresh_store(*writer, {}, std::move(done));
                              }).work);
        }
        open();
        sql("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
    }
    void open(StorageLimits limits = profile) {
        writer.emplace();
        require(writer->open(file.path(), limits) == StorageError::none, "Open the store");
    }
    void reopen(StorageLimits limits = profile) {
        s3::shutdown_writer(*writer);
        open(limits);
    }
    SqlRows sql(const QString &statement) {
        return account_sessions_fixture::Observer(file.path()).rows(statement);
    }
    SqlRows rows() { return sql("SELECT * FROM subathon_history_days ORDER BY configuration"); }
    SqliteWorkResult work(std::function<void(const SqliteWorkSession &)> body, bool commit = true) {
        const auto unit = [&](SqliteWorkContext context) {
            const auto session = context.begin();
            body(session);
            if (commit)
                session.commit();
            return QVariant(1);
        };
        return qt_test_support::run_work(*writer, unit, 10000);
    }
    HistoryDayFound found(const HistoryDayKey &key) {
        HistoryDayFound result;
        s3::expect_commit(work([&](const auto &s) { result = find_history_day(s, key); }));
        return result;
    }
    QByteArray find(const HistoryDayKey &key) { return say(found(key), key); }
    static QByteArray stage(const SqliteWorkSession &s, const Reply &r) {
        HistoryDayBatch batch{r.quotes, r.omitted, {}};
        for (const auto &[day, input] : r.groups)
            batch.groups.push_back({day, core::make_fetched_rate_observation(input, {})});
        return say(store_history_day(s, r.key, today, batch));
    }
    QByteArray store(const Reply &r) {
        QByteArray result;
        s3::expect_commit(work([&](const auto &s) { result = stage(s, r); }));
        return result;
    }
};
SqlRow row_of(const Reply &r) {
    return {QByteArray("I"), QByteArray("Frankfurter/ECB"),
            QByteArray::fromStdString(r.key.configuration), 20806LL, wire(r)};
}

// Case H, then the limits of I. Each row changes the last group of split() or replaces the reply.
template <class T> struct Row {
    const char *name;
    void (*change)(T &);
    const char *result = "invalid";
};
const Row<Reply> refusals[]{
    {"today", [](Reply &r) { r.key.requested_day = today; }},
    {"future", [](Reply &r) { r.key.requested_day = 2026y / 12 / 22; }},
    {"no-fetch", [](Reply &r) { (r = one()).context().fetched_at_utc_ms.reset(); }},
    {"other-fetch", [](Reply &r) { ++*r.context().fetched_at_utc_ms; }},
    {"date-text", [](Reply &r) { r.context().source_rate_time.original_text = "2026-12-17"; }},
    {"key-provider", [](Reply &r) { r.key.provider = "Other"; }},
    {"provider", [](Reply &r) { r.context().provider_ref = "Other"; }},
    {"configuration", [](Reply &r) { r.context().configuration_ref = "list-2"; }},
    {"request", [](Reply &r) { r.context().request_ref = "other"; }},
    {"evidence", [](Reply &r) { r.context().source_evidence_ref = "other"; }},
    {"observation", [](Reply &r) { r.context().observation_ref = "a"; }},
    {"duplicate-target", [](Reply &r) { r.rates().push_back({"EUR", "USD", "1.250"}); }},
    {"same-day", [](Reply &r) { r.omitted = {}, r.add(asked, "c", {{"EUR", "CHF", "2"}}); }},
    {"unsorted", [](Reply &r) { std::swap(r.quotes[0], r.quotes[1]); }},
    {"repeated-code", [](Reply &r) { r.quotes = {"CHF", "GBP", "GBP", "USD"}; }},
    {"lower-case", [](Reply &r) { r.quotes.push_back("usd"), r.omitted.push_back("usd"); }},
    {"unaccounted", [](Reply &r) { r.omitted = {}; }},
    {"returned-and-omitted", [](Reply &r) { r.omitted = {"CHF", "GBP"}; }},
    {"unrequested", [](Reply &r) { r.quotes = {"CHF", "USD"}; }},
    {"base", [](Reply &r) { r.rates()[0].from_currency = "CAD"; }},
    {"self-rate",
     [](Reply &r) {
         r.quotes[0] = "EUR", r.omitted = {}, r.rates().push_back({"EUR", "EUR", "2"});
     }},
    {"only-eur",
     [](Reply &r) {
         r.quotes = {"EUR"}, r.omitted = {}, r.groups.pop_back(), r.rates() = {{"EUR", "EUR", "1"}};
     }},
    {"no-groups", [](Reply &r) { r.groups = {}, r.omitted = r.quotes; }},
    {"empty-group", [](Reply &r) { r.add(2026y / 12 / 17, "c", {}); }},
    {"17-days", [](Reply &r) { r = many(17, 1); }, "limit"},
    {"257-codes", [](Reply &r) { r = many(1, 256); }, "limit"},
    {"logical-bytes", [](Reply &r) { r = many(1, 100, 255); }, "limit"}};
const Row<QByteArray> damages[]{
    {"magic", [](QByteArray &b) { b[3] = '2'; }},
    {"key-provider", [](QByteArray &b) { b[8] = 'f'; }},
    {"key-day", [](QByteArray &b) { b.replace("2026-12-19", "2026-12-18"); }},
    {"unreal-day", [](QByteArray &b) { b.replace("2026-12-12", "2026-13-12"); }},
    {"partition", [](QByteArray &b) { b.replace("CHFGBPUSD", "CHGGBPUSD"); }},
    {"observation", [](QByteArray &b) { b.replace("ROB1", "ROB2"); }},
    {"decimal", [](QByteArray &b) { b.replace("1.250", "1.2x0"); }},
    {"truncated", [](QByteArray &b) { b.chop(1); }},
    {"suffix", [](QByteArray &b) { b += '0'; }},
    // #1608. The bounds are 1-256 admitted, 0-256 omitted and 1-16 groups. Every element is there.
    {"257-admitted",
     [](QByteArray &b) {
         auto r = many(1, 256);
         r.quotes.push_back("EUR"), r.omitted = {"EUR"}, b = wire(r);
     }},
    {"257-omitted",
     [](QByteArray &b) {
         auto r = one();
         r.omitted = many(1, 257).quotes, b = wire(r);
     }},
    {"17-groups", [](QByteArray &b) { b = wire(many(17, 1)); }},
    {"none-admitted",
     [](QByteArray &b) {
         auto r = one();
         r.quotes = {}, b = wire(r);
     }},
    {"no-groups",
     [](QByteArray &b) {
         auto r = one();
         r.groups = {}, r.omitted = r.quotes, b = wire(r);
     }},
    // 256 omitted codes fit the count, but one of them was returned.
    {"256-omitted", [](QByteArray &b) {
         auto r = widest();
         r.omitted = r.quotes, b = wire(r);
     }}};

class HistoryDayTests final : public QObject {
    Q_OBJECT
    static void rows(std::initializer_list<const char *> names) {
        QTest::addColumn<int>("index");
        for (int index = 0; const auto *name : names)
            QTest::newRow(name) << index++;
    }
    static void rows(const auto &table) {
        QTest::addColumn<int>("index");
        for (int index = 0; const auto &r : table)
            QTest::newRow(r.name) << index++;
    }
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void missing() {
        row([] { same(Db().find(one().key), "missing"); });
    }
    // Cases E, F and I. Every returned day comes back unchanged after a restart.
    void keeps_data() { rows({"one-day", "two-days", "16-days", "one-code", "256-codes"}); }
    void keeps() {
        QFETCH(int, index);
        row([index] {
            auto reply = index == 0   ? one()
                         : index == 1 ? split()
                         : index == 2 ? many(16, 16)
                         : index == 3 ? many(1, 1)
                                      : widest();
            if (index == 2) // 255 codes besides EUR are the most.
                reply.quotes.pop_back(), reply.rates().pop_back();
            Db db;
            same(db.store(reply), "staged");
            if (index == 0) // Composed separately from §3.
                same(QCryptographicHash::hash(wire(reply), QCryptographicHash::Sha256).toHex(),
                     "d2ecbc8427551fa8a16dc50569e8ea825161ed28fe6443bcc79b9510bf582535");
            s3::expect_rows(db.rows(), {row_of(reply)}, "One row with the exact batch");
            db.reopen();
            same(db.find(reply.key), wire(reply));
        });
    }
    // The first year of the format keeps its four digits in both dates of the group.
    void firstYear() {
        row([] {
            const auto reply = one("list-1", "1.250", 1y / 1 / 1);
            Db db;
            same(db.store(reply), "staged");
            require(db.rows()[0][4].toByteArray().count("0001-01-01") == 2, "Four digits");
            same(db.find(reply.key), wire(reply));
        });
    }
    // #408 on the returned batch, from one group at a time and without mixing days.
    void calculates_data() { rows({"direct", "cross", "two-days", "too-old"}); }
    void calculates() {
        QFETCH(int, index);
        row([example = index] {
            const auto reply = example == 2   ? split()
                               : example == 3 ? one("list-1", "1.250", 2026y / 12 / 11)
                                              : one();
            Db db;
            same(db.store(reply), "staged");
            const auto found = db.found(reply.key);
            same(say(found, reply.key), wire(reply));
            require(std::get<HistoryDayBatch>(found).groups.size() == (example == 2 ? 2 : 1),
                    "The loop below sees every group");
            for (const auto &[day, observation] : std::get<HistoryDayBatch>(found).groups) {
                const core::DisplayInput input{
                    example ? core::ReceiptMoney{"2", "GBP"} : core::ReceiptMoney{"4", "USD"},
                    asked, nullptr, core::HistoricalOffer{observation, asked, day}};
                const auto shown = core::convert_historical_display(example ? "USD" : "EUR", today,
                                                                    std::span{&input, 1})
                                       .rows.front();
                if (example < 2)
                    require(shown.value == (example ? core::Exact(25, 8) : core::Exact(16, 5)) &&
                                std::get<core::HistoricalEvidence>(shown.evidence).earlier_day,
                            "The exact value with the earlier day flagged");
                else
                    require(!shown.value &&
                                shown.unresolved == (example == 2 ? core::DisplayGap::missing_leg
                                                                  : core::DisplayGap::too_old),
                            "No conversion from this day");
            }
        });
    }
    void repeats_data() { rows({"same", "other-spelling", "new-list"}); }
    void repeats() {
        QFETCH(int, index);
        row([index] {
            const bool added = index == 2;
            Db db;
            same(db.store(one()), "staged");
            const auto next = one(added ? "list-2" : "list-1", index ? "1.25" : "1.250");
            same(db.find(next.key), added ? "missing" : wire(one()));
            SqlRows changes;
            QByteArray got;
            s3::expect_commit(db.work([&](const auto &s) {
                changes += s.execute({"SELECT total_changes()", {}});
                got = Db::stage(s, next);
                changes += s.execute({"SELECT total_changes()", {}});
            }));
            same(got, index == 0 ? "identical" : added ? "staged" : "conflict");
            require(changes[1][0].toInt() - changes[0][0].toInt() == added, "Written once or not");
            SqlRows wanted{row_of(one())};
            if (added)
                wanted.append(row_of(next));
            s3::expect_rows(db.rows(), wanted, "The first success stays");
        });
    }
    // #1616 B2, #1682, #1875, #1588 and #445. The rows of an older store keep their bytes, and v38
    // reads and extends them.
    void upgraded_data() {
        QTest::addColumn<int>("start");
        QTest::newRow("v33") << 33;
        QTest::newRow("v34") << 34;
        QTest::newRow("v35") << 35;
        QTest::newRow("v36") << 36;
        QTest::newRow("v37") << 37;
    }
    void upgraded() {
        QFETCH(int, start);
        row([start] {
            Db db(start);
            same(db.store(one()), "staged");
            db.sql("INSERT INTO subathon_reporting_currency "
                   "VALUES(X'49',1,X'455552',X'41',5,X'4F')");
            db.sql("INSERT INTO subathon_manual_history "
                   "VALUES(X'49',20806,X'41',X'42',1,X'302E38',X'41',5,X'4F')");
            const auto others = [&] {
                return db.sql("SELECT * FROM subathon_reporting_currency") +
                       db.sql("SELECT * FROM subathon_manual_history");
            };
            const auto before = others();
            require(before.size() == 2, "A reporting currency and a manual day");
            same(db.find(one().key), wire(one()));
            s3::expect_current(advance(*db.writer), 38, 38 - start);
            db.open();
            s3::expect_rows(db.rows(), {row_of(one())}, "The advance keeps the batch");
            same(db.find(one().key), wire(one()));
            same(db.store(one()), "identical");
            same(db.store(one("list-1", "1.25")), "conflict");
            s3::expect_rows(db.rows(), {row_of(one())}, "The first success stays");
            same(db.store(one("list-2")), "staged");
            db.reopen();
            s3::expect_rows(db.rows(), {row_of(one()), row_of(one("list-2"))}, "One added row");
            s3::expect_rows(others(), before, "The other older rows stay unchanged");
        });
    }
    void refuses_data() { rows(refusals); }
    void refuses() {
        QFETCH(int, index);
        row([index] {
            auto reply = split();
            refusals[index].change(reply);
            Db db;
            same(db.store(reply), refusals[index].result);
            require(db.rows().empty(), "Nothing was written");
        });
    }
    void corrupt_data() { rows(damages); }
    void corrupt() {
        QFETCH(int, index);
        row([index] {
            Db db;
            same(db.store(one()), "staged");
            auto bytes = wire(one());
            damages[index].change(bytes);
            db.sql("UPDATE subathon_history_days SET batch=X'" + bytes.toHex() + "'");
            same(db.find(one().key), "corrupt");
            same(db.store(one()), "corrupt");
            require(bytes != wire(one()) && db.rows()[0][4] == bytes, "The damage is not repaired");
        });
    }
    // All groups together hold 24,576 logical bytes, counted as the adapter counts one reply. A
    // group costs 2 + 15 + 6 + 7 + 8 + 10 + 8 = 56 here and a rate 3 + 3 + 257 + 1 + 1 = 265.
    // 2 * (56 + 46 * 265) = 24,492, so 84 more bytes in an observation ID reach the limit.
    void combined_data() { rows({"above", "exact", "damaged"}); }
    void combined() {
        QFETCH(int, index);
        row([index] {
            auto reply = many(2, 46, 255);
            if (index < 2)
                reply.context().observation_ref += std::string(std::size_t(85 - index), 'x');
            Db db;
            same(db.store(reply), index ? "staged" : "limit");
            if (index == 0) {
                require(db.rows().empty(), "Nothing was written");
                return;
            }
            auto bytes = wire(reply);
            s3::expect_rows(db.rows(), {row_of(reply)}, "One row with the exact batch");
            if (index == 2) {
                // The last rate, 2.0...01, has 256 + 256 digits instead of 1 + 1: 25,002 bytes.
                bytes.back() = '1';
                db.sql("UPDATE subathon_history_days SET batch=X'" + bytes.toHex() + "'");
            }
            db.reopen();
            same(db.find(reply.key), index == 1 ? bytes : "corrupt");
            require(db.rows()[0][4] == bytes, "The row stays as it is");
        });
    }
    void unavailable_data() { rows({"installation", "v32"}); }
    void unavailable() {
        QFETCH(int, index);
        row([old = index == 1] {
            Db db(old ? 32 : 0);
            auto reply = one();
            reply.key.installation = old ? "I" : "J";
            same(db.find(reply.key), "unavailable");
            same(db.store(reply), "unavailable");
        });
    }
    // #1608. The length of the installation, 1-4096 bytes, comes before the bound installation.
    void installations_data() { rows({"empty", "long", "longest"}); }
    void installations() {
        QFETCH(int, index);
        row([index] {
            Db db;
            auto reply = one();
            reply.key.installation = QByteArray(index == 0 ? 0 : index == 1 ? 4097 : 4096, '\0');
            const auto bind = [&] {
                db.sql(QString("UPDATE subathon_account_installation SET installation_ref="
                               "zeroblob(%1)")
                           .arg(reply.key.installation.size()));
            };
            if (index == 2) {
                bind();
                same(db.find(reply.key), "missing");
                same(db.store(reply), "staged");
                same(db.find(reply.key), wire(reply));
                same(db.store(reply), "identical");
                return;
            }
            const auto refused = [&](const char *wanted) {
                same(db.find(reply.key), wanted);
                same(db.store(reply), wanted);
                require(db.rows().empty(), "Nothing was written");
            };
            refused(index ? "limit" : "invalid");
            if (index) { // Also when the store holds the same value.
                bind();
                refused("limit");
            }
        });
    }
    // #1608. A write that changes no row is the writer's own SQL failure and rolls back.
    void ignored() {
        row([] {
            Db db;
            same(db.store(one("list-0")), "staged");
            db.sql("CREATE TRIGGER fault BEFORE INSERT ON subathon_history_days BEGIN "
                   "SELECT RAISE(IGNORE); END");
            QByteArray staged;
            const auto done = db.work([&](const auto &s) { staged = Db::stage(s, one()); });
            same(staged, "");
            require(!done.value && done.transaction == Tx::rolled_back, "No success is reported");
            require(done.error == WorkError::sql_failure, "The writer's own error");
            db.sql("DROP TRIGGER fault");
            db.reopen();
            same(db.find(one().key), "missing");
            same(db.find(one("list-0").key), wire(one("list-0")));
        });
    }
    // Case J beside an earlier success, which every outcome keeps.
    void outcomes_data() { rows({"rollback", "failed-commit", "unknown"}); }
    void outcomes() {
        QFETCH(int, index);
        row([fault = index] {
            using namespace subathon::server::testing;
            const bool unknown = fault == 2;
            Db db;
            same(db.store(one("list-0")), "staged");
            require(!unknown || SqliteWriterWorkAccess::inject_next_control_ack_loss(
                                    *db.writer, WorkControlFault::lose_next_commit_ack) ==
                                    StorageError::none,
                    "Arm the lost acknowledgement");
            QByteArray staged;
            const auto done = db.work(
                [&](const auto &s) {
                    staged = Db::stage(s, one());
                    if (fault == 1) // A deferred key without its parent fails the COMMIT.
                        (void)s.execute({"INSERT INTO subathon_scene_revisions "
                                         "VALUES(X'49',X'53',X'41',X'44',NULL,X'01')",
                                         {}});
                },
                fault != 0);
            same(staged, "staged");
            require(!done.value &&
                        done.transaction == (unknown ? Tx::outcome_unknown : Tx::rolled_back),
                    "No success is reported");
            if (unknown) {
                db.file.restart();
                db.open();
            }
            same(db.find(one().key), unknown ? wire(one()) : "missing");
            same(db.find(one("list-0").key), wire(one("list-0")));
        });
    }
    // Less remaining capacity than the batch needs is a writer failure, never an absence.
    void capacity() {
        row([] {
            Db db;
            const auto reply = many(1, 32, 255);
            same(db.store(reply), "staged");
            auto limits = profile;
            limits.result_value_bytes = 8192;
            db.reopen(limits);
            const auto done = db.work([&](const auto &s) { (void)find_history_day(s, reply.key); });
            require(done.transaction == Tx::rolled_back && done.error == WorkError::result_limit,
                    "The writer failure passes through");
        });
    }
};
} // namespace

// suite_tests.cpp's main runs this class last.
int run_history_day_tests(int argc, char **argv) {
    HistoryDayTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "history_day_original.moc"
