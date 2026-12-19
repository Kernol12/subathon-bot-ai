// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-882 (#882) shared fixture for the intake rows of docs/contracts/connector-intake-holds-v1.md
// §6 and its order file §D. Every intake row runs api_006's fixture on the production fresh head
// (fresh_head_fixture.hpp), activated through #811 as acct_012 does, so the store is at the
// compiled head. Origin O is the fixture's (P, A), O′ is (P, B) and every identity lives in
// stream S under role "delivery" and namespace "N" (api_006 item()). Expected values come from
// the contract, the order file, PR #1155's examples table and the rulings, never from a run.
#include "../api_006/boundary_fixture.hpp"
#include "../support/fresh_head_fixture.hpp"

#include <subathon/server/connector_intake_recovery.hpp>
#include <subathon/server/modifier_capture.hpp>
#include <subathon/server/reference_capture_values.hpp>

#include <QCryptographicHash>

namespace api_882 {
using namespace api_006_fixture;
namespace recovery = intake::recovery;
using S = intake::IntakeStatus;
using HR = intake::HoldReason;
using MS = intake::ManagedStatus;
using QS = intake::QuarantineStatus;
using M = intake::CatchUpMode;
using P = intake::Phase;
using Kind = intake::ManagedKind;
using Adm = intake::IntakeAdmission;
using Hold = std::optional<HR>;

// Values (case table "Values"): namespace ns and its near miss ns′.
inline const std::string ns = "synthetic.transaction";
inline const std::string ns2 = "synthetic.transaction2";
inline core::ReceiptLinkReference pay(std::string id, std::string space = ns) {
    return {std::move(space), std::move(id)};
}
// "1" followed by `zeros` zero digits: grammatical, 1 + zeros bytes.
inline QByteArray one_zeros(int zeros) { return "1" + QByteArray(zeros, '0'); }
// The 600-byte malformed token of O9b: "1.2.3" and 595 zeros.
inline QByteArray malformed600() { return "1.2.3" + QByteArray(595, '0'); }
inline QByteArray sha256(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

// The receipt namespace of an item in stream S (api_006 validate(): scope stream, role and
// namespace, each BE32-length framed).
inline QByteArray receipt_namespace(const QByteArray &role = "delivery") {
    return frame("S") + frame(role) + frame("N");
}
inline core::ReceiptIdentity identity(const QByteArray &id, const QByteArray &account = "A") {
    return {{"P", account.toStdString()}, receipt_namespace().toStdString(), id.toStdString()};
}

// Creation-eligible individual support without activity (a proved disjoint partition, as
// policy_tests.cpp:408-413), key `key`, identity `id`, after the first cut ("10").
inline intake::Item support(QByteArray key, QByteArray id,
                            std::optional<core::ReceiptLinkReference> payment = {},
                            QByteArray amount = "12.34") {
    auto i = item(std::move(key), "12");
    i.identifier = std::move(id);
    i.activity.reset();
    i.disjointness_proof = "proved-partition";
    i.facts.money = core::ReceiptMoney{amount.toStdString(), "CHF"};
    i.facts.payment_reference = std::move(payment);
    return i;
}
// Audit-only support: no verified activity and an empty disjointness proof (E17).
inline intake::Item audit_support(QByteArray key, QByteArray id,
                                  std::optional<core::ReceiptLinkReference> payment) {
    auto i = support(std::move(key), std::move(id), std::move(payment), "4.2");
    i.disjointness_proof.clear();
    return i;
}
// A confirmation of a verified activity (policy_tests.cpp:1001-1005).
inline intake::Item confirmation(QByteArray key, QByteArray id,
                                 std::optional<core::ReceiptLinkReference> payment) {
    auto i = item(std::move(key), "12");
    i.identifier = std::move(id);
    i.role = "confirmation";
    i.kind = ContributionObservationKind::confirmation;
    i.evidence = core::PaymentEvidence::confirmed;
    i.facts.payment_reference = std::move(payment);
    return i;
}

// An AmountOverflow for identity `id` in O (main §6 G), arrival 8000 on the "L" context.
inline intake::AmountOverflow
overflow(QByteArray key, QByteArray id, QByteArray amount,
         std::optional<core::ReceiptLinkReference> payment = pay("tx-9")) {
    return {std::move(key),    identity(id), std::move(payment),
            std::move(amount), "CHF",        {8000, "connection", "cfg", "arrival-L"}};
}

// One whole hold row, every column in DDL order after the scope.
inline SqlRow hold0(const QByteArray &key, const QByteArray &receipt) {
    return {QByteArray("install"),
            QByteArray("P"),
            QByteArray("A"),
            QByteArray("S"),
            key,
            0,
            receipt,
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{}};
}
inline SqlRow hold1(const intake::AmountOverflow &o) {
    const auto amount = o.amount;
    return {QByteArray("install"),
            QByteArray("P"),
            QByteArray("A"),
            QByteArray("S"),
            o.key,
            1,
            QVariant{},
            QByteArray::fromStdString(o.identity.origin.provider),
            QByteArray::fromStdString(o.identity.origin.source_account),
            QByteArray::fromStdString(o.identity.identifier_namespace),
            QByteArray::fromStdString(o.identity.opaque_id),
            o.payment ? QVariant(QByteArray::fromStdString(o.payment->identifier_namespace))
                      : QVariant{},
            o.payment ? QVariant(QByteArray::fromStdString(o.payment->opaque_id)) : QVariant{},
            qint64(o.arrival.server_timestamp_utc_ms),
            QByteArray::fromStdString(o.arrival.connection_ref),
            QByteArray::fromStdString(o.arrival.configuration_ref),
            QByteArray::fromStdString(o.arrival.modifier_context_ref),
            o.currency,
            qint64(amount.size()),
            amount.first(std::min<qsizetype>(amount.size(), 512)),
            sha256(amount)};
}
// Read rows against expected rows: Qt returns typed NULLs (882.18 T2, api_006's rule).
inline bool operator==(const std::optional<SqlRows> &read, const SqlRows &expected) {
    return read && storage::matches_sql_rows(*read, expected);
}
// One whole registry row: naming a receipt, or a reason-1 hold's key.
inline SqlRow key_receipt(const std::string &id, const QByteArray &receipt,
                          const std::string &space = ns, const QByteArray &account = "A") {
    return {QByteArray("P"),
            account,
            QByteArray::fromStdString(space),
            QByteArray::fromStdString(id),
            receipt,
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{},
            QVariant{}};
}
inline SqlRow key_hold(const std::string &id, const QByteArray &intake_ref) {
    return {QByteArray("P"),
            QByteArray("A"),
            QByteArray::fromStdString(ns),
            QByteArray::fromStdString(id),
            QVariant{},
            QByteArray("install"),
            QByteArray("P"),
            QByteArray("A"),
            QByteArray("S"),
            intake_ref};
}

// The rows each refusal compares: hold, registry, receipt, attempt and entry counts. A table
// the store lacks reads -1, so a row run below the v28 head can never pass a count check.
struct Counts {
    qint64 holds, keys, receipts, attempts, entries;
    bool operator==(const Counts &) const = default;
};

// api_006's fixture on the production fresh head, activated (acct_012 live_v26 without its
// head pin: the head is the fixture's).
struct Holds : Fixture {
    // `activated` false leaves activation to the row (E12 and R7 lanes, order rows' cuts).
    explicit Holds(M mode = M::review, bool activated = true)
        : Fixture(fresh_head_fixture::production()) {
        store.head(80000, 0, 90);
        if (activated)
            require(activate(baseline(mode)).status == S::committed,
                    "Precondition: the qualified first-connect cut commits");
    }
    // B rows (CD-4): api_006's default store below head 28, the store the moved policy row left.
    struct Below {};
    Holds(Below, M mode, bool activated) {
        if (activated)
            require(activate(baseline(mode)).status == S::committed,
                    "Precondition: the qualified first-connect cut commits");
    }

    // The committed source fence of a scope (policy_tests.cpp live_source).
    intake::Selection selection(const intake::Scope &scope = source.scope) {
        const auto row = head(scope);
        return {
            scope,
            {row[0].toLongLong(), row[1].toLongLong(), row[2].toLongLong(), row[3].toByteArray()},
            source.profile};
    }
    intake::IntakeResult send(const intake::Command &command,
                              const intake::Scope &scope = source.scope) {
        return submit(command, selection(scope));
    }
    intake::IntakeResult inspect(const QByteArray &key) {
        return submit(intake::Inspect{key}, selection());
    }

    bool has(const char *table) {
        return store.db.rows("SELECT count(*) FROM main.sqlite_schema WHERE type='table' AND "
                             "name=?",
                             {QString::fromLatin1(table)}) == SqlRows{{1}};
    }
    // Every hold row, ordered by key; empty when the table is absent (below v28).
    std::optional<SqlRows> holds() {
        if (!has("subathon_intake_holds"))
            return {};
        return store.db.rows(
            "SELECT installation,provider,account,stream,intake_ref,reason,receipt_id,"
            "origin_provider,origin_account,identifier_namespace,opaque_id,payment_namespace,"
            "payment_opaque_id,arrival_ms,connection_ref,configuration_ref,modifier_context_ref,"
            "currency,amount_length,amount_head,amount_sha256 FROM main.subathon_intake_holds "
            "ORDER BY intake_ref");
    }
    std::optional<SqlRows> keys() {
        if (!has("subathon_intake_payment_keys"))
            return {};
        return store.db.rows(
            "SELECT origin_provider,origin_account,payment_namespace,payment_opaque_id,"
            "receipt_id,installation,provider,account,stream,intake_ref FROM "
            "main.subathon_intake_payment_keys ORDER BY origin_account,payment_namespace,"
            "payment_opaque_id");
    }
    qint64 count(const char *table) {
        if (!has(table))
            return -1;
        return store.db.rows(QString("SELECT count(*) FROM main.") + table)
            .front()
            .front()
            .toLongLong();
    }
    Counts counts() {
        return {count("subathon_intake_holds"), count("subathon_intake_payment_keys"),
                count("subathon_receipts"), count("subathon_receipt_attempts"),
                count("subathon_intake_entries")};
    }
    // The receipt ID of the identity with opaque ID `id` in O, or an empty value.
    QByteArray receipt(const QByteArray &id, const QByteArray &account = "A") {
        const auto rows = store.db.rows(
            "SELECT receipt_id FROM main.subathon_receipts WHERE source_account=? AND opaque_id=?",
            {account, id});
        return rows.size() == 1 ? rows.front().front().toByteArray() : QByteArray{};
    }
    qint64 contributions(const QByteArray &receipt_id) {
        return store.db
            .rows("SELECT count(*) FROM main.subathon_contributions WHERE original_receipt_id=?",
                  {receipt_id})
            .front()
            .front()
            .toLongLong();
    }
    qint64 attempts_of(const QByteArray &receipt_id) {
        return store.db
            .rows("SELECT count(*) FROM main.subathon_receipt_attempts WHERE receipt_id=?",
                  {receipt_id})
            .front()
            .front()
            .toLongLong();
    }
    // Claim, applied effect and job counts; "credit 0" for a row is an unchanged triple.
    std::array<qint64, 3> credit() {
        return {count("subathon_app_claims"), count("subathon_app_effects"),
                count("subathon_app_jobs")};
    }

    // One storage call in its own writer unit, as api_036 admit() runs it.
    template <class Call> auto unit(Call call) {
        std::optional<decltype(call(std::declval<const SqliteWorkSession &>()))> result;
        const auto work = qt_test_support::run_work(
            store.db.writer(),
            [&](auto context) -> QVariant {
                const auto session = context.begin();
                result = call(session);
                return 1;
            },
            10000);
        require(result.has_value(), "The storage entry point returns a typed result");
        return std::pair{*result, work};
    }
};

// O′'s scope (account B) and the lanes a row adds there beside O's primary lane: a non-primary
// mirror (policy_tests.cpp:401-404) or an aggregate lane (policy_tests.cpp:479-484).
inline intake::Scope account_b() {
    auto scope = source.scope;
    scope.account = "B";
    return scope;
}
enum class Lane { mirror, aggregate };
inline void activate_with(Holds &f, Lane lane, M mode = M::review) {
    auto policy = baseline(mode);
    if (lane == Lane::mirror)
        policy.members.append({account_b(), "individual", "main", "overlap", false, "mirror"});
    else
        policy.members.append({account_b(), "aggregate", "progression", "aggregate-disjoint", true,
                               "aggregate-only"});
    require(f.activate(policy).status == S::committed,
            "Precondition: the policy with the extra lane in O′ commits");
}
// An open catch-up gap with history O, as policy_tests.cpp gap() without a prior item; the
// returned page is rebound from O. `f` must be unactivated.
inline intake::Page open_catch_up(Holds &f) {
    f.history.upper = "11";
    require(f.activate(baseline()).status == S::committed,
            "Precondition: the first-connect cut commits");
    f.checkpoint();
    f.history.upper = "14";
    f.gap_observed = 7000;
    require(f.send(intake::OpenGap{"G", 7000}).status == S::committed,
            "Precondition: the gap commits");
    require(f.send(intake::BeginHistory{
                       "O", intake::HistoryPurpose::catch_up, QByteArray("G"), {}, {}, {}})
                    .status == S::committed,
            "Precondition: catch-up history O begins");
    return f.catch_up_page();
}

// The valid 600-byte overflowing token of the E14 note and O1.
inline const QByteArray T = one_zeros(599);
// Fills `n` reason-1 rows in `scope` (C1, C2): store state, each row with its own identity
// and the fixture's retained configuration and context.
inline void seed_overflows(Holds &f, const intake::Scope &scope, int n, const char *row) {
    require(f.has("subathon_intake_holds"), row);
    f.store.db.write([&](const auto &s) {
        for (int i = 0; i < n; ++i) {
            const QByteArray id = scope.stream + "-" + QByteArray::number(i);
            (void)s.execute(
                {"INSERT INTO main.subathon_intake_holds(installation,provider,account,stream,"
                 "intake_ref,reason,origin_provider,origin_account,identifier_namespace,opaque_id,"
                 "arrival_ms,connection_ref,configuration_ref,modifier_context_ref,currency,"
                 "amount_length,amount_head,amount_sha256) VALUES(?,?,?,?,?,1,?,?,?,?,8000,?,?,?,?,"
                 "600,?,?)",
                 {scope.installation, scope.provider, scope.account, scope.stream, "seed-" + id,
                  QByteArray("P"), scope.account, receipt_namespace(), id, QByteArray("connection"),
                  QByteArray("cfg"), QByteArray("arrival-L"), QByteArray("CHF"), T.first(512),
                  sha256(T)}});
        }
    });
    require(f.count("subathon_intake_holds") % 256 == 0, "Precondition: the seeded rows exist");
}
// A copy of O's source row under another stream, with no member lane (C2, O12).
inline intake::Scope copy_source(Holds &f, const QByteArray &stream) {
    auto scope = source.scope;
    scope.stream = stream;
    f.store.db.write([&](const auto &s) {
        (void)s.execute({"INSERT INTO main.subathon_intake_sources SELECT installation,provider,"
                         "account,?,epoch,generation,revision,policy_revision,baseline_state,cut,"
                         "frontier,document FROM main.subathon_intake_sources WHERE account=? "
                         "AND stream=?",
                         {stream, QByteArray("A"), QByteArray("S")}});
    });
    f.registry.bind(scope, "g3");
    return scope;
}

// A storage-level arrival in the shape of the shipped recovery fixtures (api_036/intake_tests.cpp
// arrival() and shipped(), after api_030/recovery_tests.cpp:30-104): stream S, namespace
// frame(S, R, support), a verified activity of its own, the reference-path SRC1 configuration
// "A" and an MCA1 context. admit_managed ignores the ARD1 detail; recovery::admit retains it.
struct Arrival {
    intake::ManagedInput managed;
    RetainedDocument detail;
};
inline QByteArray storage_namespace() { return storage::frame_fields({"S", "R", "support"}); }
inline Arrival managed(Holds &f, QByteArray key, QByteArray id, Adm admission, Kind kind,
                       std::optional<core::ReceiptLinkReference> payment = {}) {
    const auto bytes = [](const std::string &value) { return QByteArray::fromStdString(value); };
    const std::string context = "ctx-" + key.toStdString();
    const std::string detail_key = "detail-" + key.toStdString();
    const core::ReceiptIdentity receipt_identity{
        {"P", "A"}, storage_namespace().toStdString(), id.toStdString()};
    const core::ReceiptArrival original{8000, "connection", "A", context};
    const auto observed = prepare_modifier_arrival(
        {receipt_identity, original, {"event", "event", {}}, {}}, {262144, 262144, 65536});
    require(std::holds_alternative<PreparedModifierArrival>(observed),
            "The modifier owner prepares the MCA1 arrival context");
    const VerifiedActivityLink activity{{{"P", "A"}, "shared-link-" + id.toStdString(), "activity"},
                                        "verification"};
    ReferenceConfiguration c;
    c.configuration_ref = "A";
    c.policy_revision_ref = "policy";
    c.synthetic_origin = {"P", "A"};
    c.receipt_namespace = storage_namespace().toStdString();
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
    QByteArray detail("ARD1\1", 5);
    detail += storage::frame_fields({"install", "P", "A", "S", key, "A", bytes(context)});
    detail += storage::be64(8000);
    detail += char(1) + storage::frame_fields({bytes(activity.identity.identifier_namespace),
                                               bytes(activity.identity.opaque_id),
                                               bytes(activity.verification_ref)});
    detail += char(1) + storage::frame_fields({"connection"});
    detail += char(1) + storage::be64(1000);
    const bool eligible = admission == Adm::creation_eligible_verified_support;
    detail.append(static_cast<char>(admission));
    detail.append(char(1)); // Accept the provider report.
    if (eligible)
        detail.append(char(0)); // Live origin.
    detail += storage::frame_fields({"decision", "reported support"});
    detail.append(char(0));                     // No ARD1 rule binding.
    detail.append(QByteArray::fromHex("0201")); // Resolved valuation with its revision.
    detail += storage::frame_fields({"VL"}) + char(1) + storage::frame_fields({"quoted-rate"});
    core::ReceiptFacts facts{kind == Kind::confirmation ? "confirmation" : "support",
                             1,
                             1000,
                             {},
                             {},
                             core::ReceiptMoney{"20.00", "EUR"},
                             std::move(payment),
                             {}};
    return {{source.scope,
             key,
             "normalized-" + key,
             QByteArray("ARC1\1", 5) + storage::frame_fields({bytes(detail_key)}),
             {receipt_identity, facts, original},
             activity,
             admission,
             std::nullopt,
             RetainedDocument{{RetainedKind::configuration, "A"},
                              encode_reference_configuration(c).document,
                              {}},
             std::get<PreparedModifierArrival>(observed).retained,
             f.selection().fence,
             {},
             kind},
            {{RetainedKind::arrival_context, detail_key}, detail, ConfigurationReference{"A"}}};
}

enum class Entry { managed, recovery };
// One admission through admit_managed or a fresh recovery::admit, in its own writer unit.
inline std::pair<intake::ManagedResult, SqliteWorkResult>
admit(Holds &f, const Arrival &a, Entry entry, const std::function<bool()> &before_commit = {}) {
    return f.unit([&](const SqliteWorkSession &session) {
        return entry == Entry::managed
                   ? intake::admit_managed(session, a.managed, before_commit)
                   : recovery::admit(session, a.managed, a.detail, before_commit);
    });
}
// The receipt ID of a storage-level identity, or an empty value.
inline QByteArray storage_receipt(Holds &f, const QByteArray &id) {
    const auto rows = f.store.db.rows(
        "SELECT receipt_id FROM main.subathon_receipts WHERE identifier_namespace=? AND "
        "opaque_id=?",
        {storage_namespace(), id});
    return rows.size() == 1 ? rows.front().front().toByteArray() : QByteArray{};
}

// G's identity in the storage-level namespace, so a managed arrival can name it (P3, P7, P12).
inline intake::AmountOverflow storage_overflow(QByteArray key, QByteArray id) {
    auto g = overflow(std::move(key), id, T);
    g.identity.identifier_namespace = storage_namespace().toStdString();
    return g;
}
// A live unidentified item at `key` for quarantine (P8, L9 and the sweep).
inline intake::QuarantineEntry unidentified(Holds &f, QByteArray key, QByteArray normalized = "u") {
    return {source.scope,   std::move(key), std::move(normalized),
            "unidentified", 8000,           f.selection().fence};
}
// One stage_quarantine (or preflight_quarantine) call in its own writer unit, which commits.
inline QS quarantine(Holds &f, const intake::QuarantineEntry &entry, bool preflight = false) {
    return f
        .unit([&](const SqliteWorkSession &session) {
            const auto status = preflight ? intake::preflight_quarantine(session, entry)
                                          : intake::stage_quarantine(session, entry);
            session.commit();
            return status;
        })
        .first;
}

} // namespace api_882
