// SPDX-License-Identifier: GPL-3.0-or-later
// API-036 (#944) intake, recovery and resolver rows of contract r5, with K01.
//
// Intended red (T944-3) was observed on ae1893c4 (PR #958): every row except the
// X8b and X19 controls stopped at the tests-stage encoder or resolver stub. The
// suite now runs against the server/src codec and resolver in the qt CI job.
//
// K01 (T944-1): the shipped receipt read (read_receipt_observation) surfaces
// SqliteReceiptStorageFailure(invalid_stored_data); #944 adds no translation
// (944.14, 944.16). A dangling or wrongly typed retained row stays rule 4's
// RetentionFailure, through the retained-store path (X10, X16).
// T944-2: #776 derives _configurations from rule_configuration_document_limit(),
// and the 46 B rule-entry framing (F) has no margin under 776.37.
#include "../storage_026/receipt_fixture.hpp"
#include "../storage_026/transition_fixture.hpp"
#include "fixture.hpp"
#include <QSqlDatabase>
#include <QSqlQuery>
#include <subathon/server/connector_intake_recovery.hpp>
#include <subathon/server/modifier_capture.hpp>

namespace {
namespace fixture = storage_026_fixture;
namespace intake = subathon::server::connector_intake;
namespace recovery = intake::recovery;
using namespace api036;
using namespace subathon::server;
using fixture::frame_fields;
using Status = intake::ManagedStatus;
using Resolved = ArrivalRuleConfigurationStatus;
using Rule = std::pair<std::string, std::string>;

enum class Path { managed, recovery };
const char *const path_names[]{"admit_managed", "recovery-admit"};
constexpr recovery::Reservation allowance{1, 11, 1, 8};
const intake::StartupBinding binding = intake::StartupExecutionAccount{"install", "owner"};

struct File {
    fixture::Populated data;
    fixture::CatalogFile &db = data.db;
    File() { fixture::intake_origin(data); }
};

struct Arrival {
    intake::ManagedInput managed;
    RetainedDocument detail;
};
struct Spec {
    std::string key, config;
    QByteArray document; // The offered configuration document.
    std::optional<Rule> rule{};
    std::string id{}; // Receipt opaque ID; the key when empty.
    qint64 ms = 8000;
    bool wide = false; // X12: the context ref, activity and detail key at 4,096 B.
};
// Live creation-eligible verified support in the shape of the shipped recovery
// fixture (tests/qt/api_030/recovery_tests.cpp:30-104): an MCA1 context and an
// ARD1 detail whose rule flag is set only with `rule`. admit_managed ignores
// the detail.
Arrival arrival(const Spec &s) {
    const auto wide = [&](char fill, std::string narrow) {
        return s.wide ? std::string(4096, fill) : std::move(narrow);
    };
    const auto bytes = [](const std::string &value) { return QByteArray::fromStdString(value); };
    const auto context = wide('m', "ctx-" + s.key);
    const auto detail_key = wide('d', "detail-" + s.key);
    const core::ReceiptIdentity identity{
        {"P", "A"}, frame_fields({"S", "R", "support"}).toStdString(), s.id.empty() ? s.key : s.id};
    const core::ReceiptArrival original{s.ms, "connection", s.config, context};
    const auto observed = prepare_modifier_arrival({identity, original, {"event", "event", {}}, {}},
                                                   {262144, 262144, 65536});
    require(std::holds_alternative<PreparedModifierArrival>(observed),
            "The modifier owner prepares the MCA1 arrival context");
    const VerifiedActivityLink activity{
        {{"P", "A"}, wide('n', "shared-link"), wide('i', "activity")}, wide('v', "verification")};
    QByteArray detail("ARD1\1", 5);
    detail +=
        frame_fields({"install", "P", "A", "S", bytes(s.key), bytes(s.config), bytes(context)});
    detail += fixture::be64(s.ms);
    detail += char(1) +
              frame_fields({bytes(activity.identity.identifier_namespace),
                            bytes(activity.identity.opaque_id), bytes(activity.verification_ref)});
    detail += char(1) + frame_fields({"connection"});
    detail += char(1) + fixture::be64(1000);
    detail.append(static_cast<char>(intake::IntakeAdmission::creation_eligible_verified_support));
    detail.append(char(1)); // Accept the provider report.
    detail.append(char(0)); // Live origin.
    detail += frame_fields({"decision", "reported support"});
    detail.append(char(s.rule ? 1 : 0)); // The ARD1 rule flag.
    if (s.rule)
        detail += frame_fields({bytes(s.rule->first), bytes(s.rule->second)});
    detail.append(QByteArray::fromHex("0201")); // Resolved valuation with its revision.
    detail += frame_fields({"VL"}) + char(1) + frame_fields({"quoted-rate"});
    const core::ReceiptFacts facts{"support", 1, 1000, {}, {}, core::ReceiptMoney{"20.00", "EUR"},
                                   {},        {}};
    return {
        {{"install", "P", "A", "S"},
         bytes(s.key),
         "normalized-" + bytes(s.key),
         QByteArray("ARC1\1", 5) + frame_fields({bytes(detail_key)}),
         {identity, facts, original},
         activity,
         intake::IntakeAdmission::creation_eligible_verified_support,
         std::nullopt,
         RetainedDocument{{RetainedKind::configuration, s.config}, s.document, {}},
         std::get<PreparedModifierArrival>(observed).retained,
         {1, 9, 1, "g3"},
         {},
         intake::ManagedKind::support},
        {{RetainedKind::arrival_context, detail_key}, detail, ConfigurationReference{s.config}}};
}

// The shipped recovery fixture's reference-path SRC1 document and its ARD1 rule
// binding (tests/qt/api_030/recovery_tests.cpp:52-66).
Arrival shipped(std::string key) {
    ReferenceConfiguration c;
    c.configuration_ref = "A";
    c.policy_revision_ref = "policy";
    c.synthetic_origin = {"P", "A"};
    c.receipt_namespace = frame_fields({"S", "R", "support"}).toStdString();
    c.rule = {"rule-VL",
              "rev-VL",
              "action",
              "action-r1",
              "timer",
              60000,
              {ApplicationPrincipalKind::automation, "install", "owner"},
              "cap"};
    c.timer_config = {core::TimerEndMode::Immediate, 0, core::GraceReuse::Fresh, {}};
    c.other_rules = c.modifiers = c.milestones = c.outbound_actions = c.generated_events =
        ReferenceFactsState::complete;
    return arrival({.key = std::move(key),
                    .config = "A",
                    .document = encode_reference_configuration(c).document,
                    .rule = Rule{"rule-VL", "rev-VL"}});
}

// X12: the exact-closure sum (sqlite_connector_intake_read.cpp:31-58) less its
// terms that the contract fixes at their maxima: the four configuration copies
// (c, mc, rc, rmc) and the nine refs. The rest are both context copies (m, rm),
// the receipt identity, and the receipt (r) and attempt (a) facts, which a created
// receipt duplicates. The fixture has no payment or activity link references.
qsizetype residual(const Arrival &a) {
    const auto &r = a.managed.receipt;
    const auto size = [](const std::optional<std::string> &value) {
        return value ? qsizetype(value->size()) : 0;
    };
    const auto facts =
        qsizetype(r.arrival.connection_ref.size() + r.facts.event_type.size() +
                  r.facts.money->original_decimal.size() + r.facts.money->currency.size()) +
        size(r.facts.actor_id) + size(r.facts.actor_display_name);
    return 2 * a.managed.context->document.size() +
           qsizetype(r.identity.identifier_namespace.size() + r.identity.opaque_id.size()) +
           2 * facts;
}
// An L-byte RCF1 with a 4,096 B ref; the intake ref, input, provenance (16,384 B
// managed, capture_limit 4,105 B on recovery) and the nine refs at their maxima;
// the remaining terms total `free` bytes, padded through the display name.
Arrival maximal(Path path, qsizetype free) {
    const std::string config(4096, 'c');
    const auto document = rcf1(sized(config, L));
    require(document.size() == L, "The X12 configuration document is exactly L bytes");
    for (std::string id = "x";; id += 'x') { // Lengthen the ID until the parity fits.
        auto a = arrival({.key = std::string(4096, 'k'),
                          .config = config,
                          .document = document,
                          .id = id,
                          .wide = true});
        a.managed.normalized = QByteArray(32768, 'i');
        if (path == Path::managed)
            a.managed.capture = QByteArray(16384, 'p');
        const auto left = free - residual(a);
        require(left >= 0, "The fixed terms leave room for the display-name padding");
        if (left % 2 == 0) {
            a.managed.receipt.facts.actor_display_name = std::string(left / 2, 'n');
            return a;
        }
    }
}

std::pair<intake::ManagedResult, SqliteWorkResult> admit(File &f, const Arrival &a, Path path) {
    std::optional<intake::ManagedResult> result;
    const auto work = qt_test_support::run_work(
        f.db.writer(),
        [&](auto context) -> QVariant {
            const auto session = context.begin();
            result = path == Path::managed ? intake::admit_managed(session, a.managed)
                                           : recovery::admit(session, a.managed, a.detail);
            return 1;
        },
        10000);
    require(result.has_value(), "The entry point returns a typed result");
    return {*result, work};
}
intake::AttemptLocator commit(File &f, const Arrival &a, Path path) {
    const auto [result, work] = admit(f, a, path);
    require(result.status == Status::committed && result.attempt.has_value(),
            "The arrival commits its receipt, attempt and documents");
    fixture::finance::normal(work);
    return *result.attempt;
}
void refuse(File &f, const Arrival &a, Path path, Status expected) {
    const auto before = fixture::protected_data(f.db);
    const auto entries = f.db.rows("SELECT * FROM main.subathon_intake_entries");
    const auto [result, work] = admit(f, a, path);
    require(result.status == expected && !result.attempt &&
                work.transaction == TransactionOutcome::rolled_back,
            "The refusal has the expected status after a known rollback");
    require(fixture::protected_data(f.db) == before &&
                f.db.rows("SELECT * FROM main.subathon_intake_entries") == entries,
            "A refusal writes no row");
}

// A fresh Inspect permit for the readback scope (as recovery_tests.cpp:153).
class Permit final : public intake::StartupAuthority {
  public:
    intake::StartupDecision resolve(const SqliteWorkSession &,
                                    const intake::StartupAuthorityRequest &request) override {
        return intake::StartupPermit{request.action, request.scope, "principal", "account",
                                     "permission",   "actor",       "decision"};
    }
};
// Recovery admission, committed readback of the exact closure, then exact replay.
intake::AttemptLocator replayed(File &f, const Arrival &a) {
    const auto locator = commit(f, a, Path::recovery);
    Permit permit;
    const auto read = fixture::read_missing(f.db, [&](const auto &session) {
        return recovery::recover_intake(session, permit, binding, true, allowance, a.managed.scope,
                                        a.managed.intake_ref, locator);
    });
    require(read.status == recovery::Status::recovered && read.selected &&
                read.selected->configuration == *a.managed.configuration &&
                read.selected->detail == a.detail,
            "Committed readback recovers the exact closure");
    const auto [replay, work] = admit(f, a, Path::recovery);
    require(replay.status == Status::exact_replay && replay.attempt == locator,
            "A second identical admission is an exact replay");
    return locator;
}

struct Resolution {
    std::optional<ArrivalRuleConfiguration> value;
    std::exception_ptr thrown;
    bool closed = false;   // The resolver ended the caller's unit.
    SqliteWorkResult work; // Keeps the writer's sticky first error.
};
// An untouched unit is rolled back, or committed with `commit`.
Resolution resolve(File &f, core::ReceiptId id, bool commit = false) {
    Resolution out;
    out.work = qt_test_support::run_work(
        f.db.writer(),
        [&](auto context) -> QVariant {
            const auto session = context.begin();
            try {
                out.value.emplace(resolve_arrival_rule_configuration(session, id));
            } catch (...) {
                out.thrown = std::current_exception();
            }
            try {
                (void)session.execute({"SELECT 1", {}});
                if (commit)
                    session.commit();
                else
                    session.rollback();
            } catch (const SqliteWorkFailure &failure) {
                out.closed = failure.error() == WorkError::session_closed;
            }
            return 1;
        },
        10000);
    return out;
}
void expect(File &f, core::ReceiptId id, Resolved status,
            const core::RuleConfigurationInput *expected = nullptr) {
    const auto r = resolve(f, id);
    if (r.thrown)
        std::rethrow_exception(r.thrown);
    require(r.value->status == status && !r.closed &&
                r.value->configuration.has_value() == (expected != nullptr) &&
                (!expected || same(r.value->configuration->data(), *expected)),
            "The resolver returns the expected outcome and leaves the session untouched");
}
// A writer limit also rolls back and stays the unit's first error, so a refusal
// that follows a fetch the budget refused (X16) shows as result_limit.
void expect_stored_failure(File &f, core::ReceiptId id, bool receipt_row = false) {
    const auto r = resolve(f, id);
    require(r.thrown != nullptr, "Stored invalid data throws");
    require(r.work.transaction == TransactionOutcome::rolled_back &&
                r.work.error != WorkError::result_limit,
            "The refusal follows a known rollback, not a writer result limit");
    try {
        std::rethrow_exception(r.thrown);
    } catch (const RetentionFailure &failure) {
        require(!receipt_row && failure.error() == RetentionError::invalid_stored_data && r.closed,
                "Retained-row refusal is invalid_stored_data after a known rollback");
    } catch (const SqliteReceiptStorageFailure &failure) {
        require(receipt_row &&
                    failure.reason() == SqliteReceiptStorageReason::invalid_stored_data && r.closed,
                "Receipt-row refusal is the shipped invalid_stored_data after a known rollback");
    }
}

// Raw SQL on a separate connection while the writer is idle, with CHECK
// constraints and foreign keys off.
void corrupt(File &f, const QString &sql, const QVariantList &bindings) {
    const auto path =
        f.db.rows("SELECT file FROM pragma_database_list WHERE name='main'").front().front();
    // Declared first, so it removes the connection on every exit, including a
    // failed require, after the query and database handles below are destroyed.
    struct Remove {
        ~Remove() { QSqlDatabase::removeDatabase("api-036-raw"); }
    } remove;
    auto raw = QSqlDatabase::addDatabase("QSQLITE", "api-036-raw");
    raw.setDatabaseName(path.toString());
    require(raw.open(), "The raw corruption connection opens");
    QSqlQuery query(raw);
    require(query.exec("PRAGMA ignore_check_constraints=ON") &&
                query.exec("PRAGMA foreign_keys=OFF") && query.prepare(sql),
            "The raw corruption statement prepares");
    for (const auto &value : bindings)
        query.addBindValue(value);
    require(query.exec() && query.numRowsAffected() == 1, "The raw corruption changes one row");
}

void paths() {
    QTest::addColumn<int>("path");
    for (int path = 0; path < 2; ++path)
        QTest::newRow(path_names[path]) << path;
}
} // namespace

class Api036IntakeTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void x1Resolved_data() { paths(); }
    void x1Resolved() {
        QFETCH(int, path);
        check([&] {
            File f;
            const auto a = configuration("A");
            const auto r1 =
                commit(f, arrival({.key = "k1", .config = "A", .document = rcf1(a)}), Path(path));
            expect(f, r1.receipt, Resolved::resolved, &a);
        });
    }

    // The Review hold and acceptance belong to RULES-007 (#776); the resolver
    // keeps R2's arrival configuration after B is in force for later receipts.
    void x2LaterConfigurationNeverResolvesEarlierReceipt() {
        check([] {
            File f;
            const auto a = configuration("A"), b = configuration("B", {rule("T", "v2")});
            const auto r2 = commit(f, arrival({.key = "k2", .config = "A", .document = rcf1(a)}),
                                   Path::managed);
            const auto later = commit(f, arrival({.key = "k6", .config = "B", .document = rcf1(b)}),
                                      Path::managed);
            expect(f, r2.receipt, Resolved::resolved, &a);
            expect(f, later.receipt, Resolved::resolved, &b);
        });
    }

    void x3RetryKeepsOriginalConfiguration_data() { paths(); }
    void x3RetryKeepsOriginalConfiguration() {
        QFETCH(int, path);
        check([&] {
            File f;
            const auto a = configuration("A"), b = configuration("B", {rule("T", "v2")});
            const auto r1 =
                commit(f, arrival({.key = "k1", .config = "A", .document = rcf1(a)}), Path(path));
            const auto retry = commit(
                f,
                arrival({.key = "k2", .config = "B", .document = rcf1(b), .id = "k1", .ms = 9000}),
                Path(path));
            require(retry == intake::AttemptLocator{r1.receipt, 2} &&
                        f.db.rows("SELECT disposition FROM main.subathon_receipt_attempts "
                                  "WHERE ordinal=2") == SqlRows{{1}},
                    "Attempt 2 under B is a retry of R1");
            expect(f, r1.receipt, Resolved::resolved, &a);
        });
    }

    void x4OpaqueDocumentNotRecorded_data() { paths(); }
    void x4OpaqueDocumentNotRecorded() {
        QFETCH(int, path);
        check([&] {
            File f;
            const auto r3 =
                commit(f, arrival({.key = "k3", .config = "A", .document = "cfg"}), Path(path));
            expect(f, r3.receipt, Resolved::not_recorded);
        });
    }

    // The SRC1 fixture of X19; its resolution is X5.
    void x5ReferenceSrc1NotRecorded() {
        check([] {
            File f;
            const auto r4 = commit(f, shipped("k4"), Path::recovery);
            expect(f, r4.receipt, Resolved::not_recorded);
        });
    }

    void x6InnerRefMismatch_data() { paths(); }
    void x6InnerRefMismatch() {
        QFETCH(int, path);
        check([&] {
            File f;
            const auto b = rcf1(configuration("B"));
            refuse(f, arrival({.key = "k1", .config = "A", .document = b}), Path(path),
                   Status::wrong_document_role);
        });
    }

    void x7InvalidRcf1Offered_data() {
        QTest::addColumn<int>("path");
        QTest::addColumn<int>("document");
        for (int path = 0; path < 2; ++path)
            for (int kind = 0; kind < 3; ++kind)
                QTest::addRow("%s-%s", path_names[path], invalid_names[kind]) << path << kind;
    }
    void x7InvalidRcf1Offered() {
        QFETCH(int, path);
        QFETCH(int, document);
        check([&] {
            File f;
            const auto bytes = invalid(Invalid(document), "A");
            refuse(f, arrival({.key = "k1", .config = "A", .document = bytes}), Path(path),
                   Status::wrong_document_role);
        });
    }

    // Recovery refuses before prepare, at the MCA1 decode (intake_recovery_codec.cpp:102-106).
    void x8Rcf1InContextRole_data() { paths(); }
    void x8Rcf1InContextRole() {
        QFETCH(int, path);
        check([&] {
            File f;
            const auto a = rcf1(configuration("A"));
            auto item = arrival({.key = "k1", .config = "A", .document = a});
            item.managed.context->document = a;
            refuse(f, item, Path(path),
                   Path(path) == Path::managed ? Status::wrong_document_role : Status::conflict);
        });
    }

    void x8bSra1ConfigurationUnchanged_data() { paths(); }
    void x8bSra1ConfigurationUnchanged() {
        QFETCH(int, path);
        check([&] {
            File f;
            refuse(f, arrival({.key = "k1", .config = "A", .document = "SRA1observation"}),
                   Path(path), Status::conflict);
        });
    }

    void x9SameRefOtherBytes_data() { paths(); }
    void x9SameRefOtherBytes() {
        QFETCH(int, path);
        check([&] {
            File f;
            const auto a = rcf1(configuration("A"));
            const auto other = rcf1(configuration("A", {rule("T", "v2")}));
            (void)commit(f, arrival({.key = "k1", .config = "A", .document = a}), Path(path));
            refuse(f, arrival({.key = "k2", .config = "A", .document = other}), Path(path),
                   Status::conflict);
        });
    }

    // Rule 4's stored refusals besides X16: validation, another ref, a dangling FK.
    void x10StoredRcf1Invalid_data() {
        QTest::addColumn<int>("corruption");
        QTest::newRow("fails-validation") << 0;
        QTest::newRow("other-ref") << 1;
        QTest::newRow("dangling-row") << 2;
    }
    void x10StoredRcf1Invalid() {
        QFETCH(int, corruption);
        check([&] {
            File f;
            const auto r5 = commit(
                f, arrival({.key = "k5", .config = "A", .document = rcf1(configuration("A"))}),
                Path::managed);
            if (corruption == 2)
                corrupt(f, "DELETE FROM main.subathon_retained_configurations WHERE reference=?",
                        {QByteArray("A")});
            else
                corrupt(
                    f,
                    "UPDATE main.subathon_retained_configurations SET document=? "
                    "WHERE reference=?",
                    {corruption == 0 ? invalid(Invalid::no_trigger, "A") : rcf1(configuration("B")),
                     QByteArray("A")});
            expect_stored_failure(f, r5.receipt);
        });
    }

    // The fitting arrival also admits an L-byte RCF1 (X11).
    void x12ArrivalClosure_data() { paths(); }
    void x12ArrivalClosure() {
        QFETCH(int, path);
        check([&] {
            File f;
            const qsizetype free = Path(path) == Path::managed ? 40946 : 53225;
            refuse(f, maximal(Path(path), free + 1), Path(path), Status::intake_limit);
            const auto fits = maximal(Path(path), free);
            (void)commit(f, fits, Path(path));
            const auto selected = fixture::read_missing(f.db, [&](const auto &session) {
                return intake::inspect(session,
                                       {fits.managed.scope, fits.managed.intake_ref, false, true});
            });
            require(selected.status == intake::SelectionStatus::selected &&
                        selected.entries.size() == 1,
                    "inspect(exact) selects the fitting arrival");
        });
    }

    void x14MissingReceipt() {
        check([] {
            File f;
            expect(f, core::ReceiptId{99}, Resolved::missing_receipt);
        });
    }

    void x15NoOfferedDocument() {
        check([] {
            File f;
            auto item = arrival({.key = "k1", .config = "cfg", .document = {}});
            item.managed.configuration.reset(); // The stored "cfg" document is opaque.
            const auto r = commit(f, item, Path::managed);
            expect(f, r.receipt, Resolved::not_recorded);
        });
    }

    // A unit budget of L fails any fetch of the L + 1 stored bytes; TEXT keeps the
    // RCF1 length prefix's NUL at offset 4, where SQLite length() stops.
    void x16StoredOverLimit_data() {
        QTest::addColumn<bool>("text");
        QTest::newRow("blob") << false;
        QTest::newRow("text-with-nul") << true;
    }
    void x16StoredOverLimit() {
        QFETCH(bool, text);
        check([&] {
            File f;
            const auto r =
                commit(f, arrival({.key = "k1", .config = "A", .document = "cfg"}), Path::managed);
            corrupt(f,
                    QString("UPDATE main.subathon_retained_configurations SET document=%1 "
                            "WHERE reference=?")
                        .arg(text ? "CAST(? AS TEXT)" : "?"),
                    {invalid(Invalid::over_limit, "A"), QByteArray("A")});
            auto limits = fixture::profile();
            limits.result_value_bytes = L;
            f.db.reopen(limits);
            expect_stored_failure(f, r.receipt);
        });
    }

    // 944.18 / K03 (V944B-4): a non-RCF1 BLOB of L + 1 bytes is not_recorded, since
    // r5 rule 4 sets no size condition for it. K03 lets the shipped receipt read
    // fetch it, so the normal fixture budget applies; the unit stays untouched and
    // commits without a writer result limit.
    void x16OpaqueOverLimitNotRecorded() {
        check([] {
            File f;
            const auto r =
                commit(f, arrival({.key = "k1", .config = "A", .document = QByteArray(L + 1, 'o')}),
                       Path::managed);
            const auto out = resolve(f, r.receipt, true);
            if (out.thrown)
                std::rethrow_exception(out.thrown);
            require(out.value->status == Resolved::not_recorded && !out.value->configuration &&
                        !out.closed && out.work.transaction == TransactionOutcome::committed &&
                        out.work.error != WorkError::result_limit,
                    "The over-L opaque document is not_recorded in an untouched, committed unit");
        });
    }

    void x17RecoveryRuleFlagRcf1() {
        check([] {
            File f;
            // An unrelated rule precedes the matching (T, v1).
            const auto a = configuration("A", {rule("S", "v9"), rule("T", "v1")});
            const auto r = replayed(
                f, arrival(
                       {.key = "k1", .config = "A", .document = rcf1(a), .rule = Rule{"T", "v1"}}));
            expect(f, r.receipt, Resolved::resolved, &a);
        });
    }

    // r5 rule 1: one rule must carry both the ref and the revision. The split pair
    // has each value on a different rule.
    void x18RecoveryRuleFlagNoSuchRule_data() {
        QTest::addColumn<int>("rules");
        QTest::newRow("T-only-at-v2") << 0;
        QTest::newRow("no-T") << 1;
        QTest::newRow("split-pair") << 2;
    }
    void x18RecoveryRuleFlagNoSuchRule() {
        QFETCH(int, rules);
        check([&] {
            File f;
            const std::vector<std::vector<core::RuleDefinition>> sets{
                {rule("T", "v2")}, {rule("U", "v1")}, {rule("T", "v2"), rule("U", "v1")}};
            const auto a = rcf1(configuration("A", sets[rules]));
            refuse(f, arrival({.key = "k1", .config = "A", .document = a, .rule = Rule{"T", "v1"}}),
                   Path::recovery, Status::conflict);
        });
    }

    void x19RecoveryRuleFlagSrc1Unchanged() {
        check([] {
            File f;
            (void)replayed(f, shipped("k1"));
        });
    }

    // 944.17: the receipt read runs on every non-throwing path, so a valid RCF1
    // does not hide the corrupt receipt row.
    void k01MalformedReceiptRow_data() {
        QTest::addColumn<bool>("rcf1_document");
        QTest::newRow("opaque-cfg") << false;
        QTest::newRow("valid-rcf1") << true;
    }
    void k01MalformedReceiptRow() {
        QFETCH(bool, rcf1_document);
        check([&] {
            File f;
            const auto document = rcf1_document ? rcf1(configuration("A")) : QByteArray("cfg");
            const auto r = commit(f, arrival({.key = "k1", .config = "A", .document = document}),
                                  Path::managed);
            corrupt(f, "UPDATE main.subathon_receipts SET actor_id='text' WHERE receipt_id=?",
                    {encode_receipt_uint64(r.receipt.value)});
            expect_stored_failure(f, r.receipt, true);
        });
    }
};

QTEST_GUILESS_MAIN(Api036IntakeTests)
#include "intake_tests.moc"
