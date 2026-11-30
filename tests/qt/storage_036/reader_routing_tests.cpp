// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-036 (#867), contract r4 (PR #948 body). Each reader family that knows
// only steps up to 21 runs its normal entry on populated v21 stores (P), their W1
// v22 and private v23 successors (S22, S23), forged heads opened at head 0 (Fa,
// Fb, Fc, H21) and refused heads (D, U, I). P, S22 and S23 share one v21 literal.
//
// Intended red (C867-1): S22 and S23 of every entry except E1 contradictory, and
// E1 dense on Fc22, Fc23 and H21, where main reads the empty X1 marker as legacy
// (867.4). All else passes on main. E1 dense is a non-reversal original, so it
// never reaches X8 (grouped_time). No cell expects a second-header refusal (C867-2).
//
// Correction 867.5: §4 (PR #948 body l.191) 'its lifecycle is ready' reads as
// 'its lifecycle is admitted by W1 (Ready or Finished)'; populated P stores
// reach that state through the shipped owner (867.5).
// E7 (rate overrides) is tests PR 2 (867.10), with V867T-4.
#include "../rate_override_removal/fixture.hpp"
#include "../storage_003/protected_predecessor_fixture.hpp"
#include "../storage_027/command_fixture.hpp"
#include "../support/sqlite_live_financial_refunds_fixture.hpp"
#include "../support/sqlite_modifier_activations_fixture.hpp"
#include "fake_ops02_update_hold.hpp"
#include "owner_checks.hpp"
#include "sqlite_successor_catalog.hpp"
#ifdef SUBATHON_RATES_015_V24
#include "../rates_015/v24_entry.hpp"
#endif
#include "sqlite_terminal_partition.hpp"
#include "sqlite_v23_rebuild.hpp"

#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>
#include <map>
#include <subathon/server/delivery_jobs.hpp>

namespace {
using namespace storage_027_fixture;
namespace s3 = storage_003_fixture;
namespace live = live_financial_refund_fixture;
namespace rm = removal_test;
namespace m = modifier_activation_fixture;
namespace sd = subathon::server::detail;
namespace tp = subathon::server::terminal_partition;
using sd::testing::FakeOps02UpdateHoldIssuer;
using Owned = std::unique_ptr<s3::DisposableFile>;

#ifdef SUBATHON_RATES_015_V24
// RATES-015 (#872) R7-R13: S24 is S23 advanced through SuccessorAdvanceAccess. Its cells expect
// the routed S23 values, then the v24 history row (contract rate-sync-publication-v1.md r2).
namespace st {
enum Id { P, S22, S23, S24, Fa22, Fa23, Fb22, Fb23, Fc22, Fc23, H21, D, U, I, count };
constexpr int routed = S24;
} // namespace st
constexpr const char *store_names[]{"P",    "S22",  "S23",  "S24", "Fa22", "Fa23", "Fb22",
                                    "Fb23", "Fc22", "Fc23", "H21", "D",    "U",    "I"};
#else
namespace st {
enum Id { P, S22, S23, Fa22, Fa23, Fb22, Fb23, Fc22, Fc23, H21, D, U, I, count };
constexpr int routed = S23; // the last store whose cells expect the v21 literal
}
constexpr const char *store_names[]{"P",    "S22",  "S23", "Fa22", "Fa23", "Fb22", "Fb23",
                                    "Fc22", "Fc23", "H21", "D",    "U",    "I"};
#endif
// The populated v21 stores: A and G (STORAGE-027 producer), E (bundle, modifier and
// rate owners) and two live financial stores: a held (F1) or closed (F2) refund.
enum Base { base_a, base_g, base_e, base_f1, base_f2, base_count };
using Stores = std::map<int, Owned>;

template <class Body> void detached(const QString &path, Body body) {
    const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        require(db.open(), "Open a detached fixture connection");
        QSqlQuery q(db);
        body(q);
    }
    QSqlDatabase::removeDatabase(name);
}

void alter(const s3::DisposableFile &file, const QString &sql, bool rows = true) {
    detached(file.path(), [&](QSqlQuery &q) {
        require(q.exec(sql) && (!rows || q.numRowsAffected() >= 1), "Fixture edit: " + sql);
    });
}

Owned copy_of(const s3::DisposableFile &file) {
    auto copy = std::make_unique<s3::DisposableFile>();
    file.copy_to(*copy);
    return copy;
}

// A stopped WAL-mode copy of a live owner's committed state.
Owned snapshot(const QString &live_path) {
    auto copy = std::make_unique<s3::DisposableFile>();
    detached(live_path, [&](QSqlQuery &q) {
        require(q.exec(QString("VACUUM INTO '%1'").arg(copy->path())), "Snapshot the live store");
    });
    detached(copy->path(), [](QSqlQuery &q) {
        require(q.exec("PRAGMA journal_mode=WAL") && q.next() && q.value(0) == "wal",
                "Snapshot keeps the writer's journal mode");
    });
    return copy;
}

// Shipped W1 advance of a stopped populated v21 store (#834).
void advance_v22(const s3::DisposableFile &file) {
    const auto probe = s3::probe_stopped(file, s3::setup_profile);
    require(probe.disposition == sd::ClockPreOpenResult::Disposition::candidate && probe.witness,
            "W1 pre-open admits the populated v21 store");
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open W1 owner");
    s3::expect_guarded_v22_advance(writer, s3::compiled_successor(), *probe.witness);
    s3::shutdown_writer(writer);
    s3::expect_rows(s3::read_stopped(file, s3::select_history, 23), s3::expected_history(22),
                    "S22 has the exact sealed v22 history");
}

// #609's private stopped v23 owner with the test hold issuer (storage_021).
void advance_v23(const s3::DisposableFile &file) {
    auto inspected = sd::inspect_v22_pre_open(file.path(), s3::setup_profile);
    require(std::holds_alternative<sd::V22PreOpenWitness>(inspected), "Authentic v22 donor");
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open v23 owner");
    const auto result = s3::collect_migration<MigrationResult>([&](auto done) {
        return sd::enqueue_v23_rebuild(
            std::get<sd::V22PreOpenWitness>(inspected), FakeOps02UpdateHoldIssuer::issue(),
            sd::V23RebuildAccess::acquire(writer), {}, {}, std::move(done));
    });
    s3::expect_current(result, 23, 1);
    s3::shutdown_writer(writer);
    s3::expect_v23_inspection(file, MigrationReason::none);
}

#ifdef SUBATHON_RATES_015_V24
// The committed advance closes the writer; without the v24 entry it stays open at v23 and
// closes here, so the S24 cells fail at their v24 history check.
void advance_v24(const s3::DisposableFile &file) {
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open S23");
    (void)s3::collect_migration<MigrationResult>([&](auto done) {
        return sd::testing::SuccessorAdvanceFixture::enqueue(writer, {}, std::move(done));
    });
}
#endif

// U (C872-3, by the 03.9 pattern of #872): the history gains every sealed successor entry,
// then one unknown row past the highest, so U stays an unsupported head as entries land.
void append_past_list(const s3::DisposableFile &file) {
    int version = 23;
    detached(file.path(), [&](QSqlQuery &q) {
        const auto insert = [&](const QString &id, const QByteArray &digest) {
            require(q.prepare("INSERT INTO subathon_migration_history VALUES(?,?,?)"),
                    "Prepare one appended history row");
            q.addBindValue(version);
            q.addBindValue(id);
            q.addBindValue(digest);
            require(q.exec() && q.numRowsAffected() == 1, "Append one history row");
        };
        for (const auto &entry : sd::sqlite_successor_catalog().entries) {
            require(entry.version == ++version, "Sealed successor entries are consecutive");
            insert(QString::fromUtf8(entry.id.data(), qsizetype(entry.id.size())),
                   QByteArray::fromHex(QByteArray(entry.step_sha256_hex.data(),
                                                  qsizetype(entry.step_sha256_hex.size()))));
        }
        ++version;
        insert(QStringLiteral("unknown-future-head"), QByteArray(32, '\0'));
    });
}

constexpr auto forged_step1 =
    "UPDATE subathon_migration_history SET content_sha256=zeroblob(32) WHERE version=1";
constexpr auto foreign_header = "UPDATE subathon_catalog SET store_identity='foreign.store'";

// All stores of one family, from the stopped populated v21 store P (§4).
Stores derive(Owned p) {
    Stores out;
    out[st::S22] = copy_of(*p);
    advance_v22(*out[st::S22]);
    out[st::S23] = copy_of(*out[st::S22]);
    advance_v23(*out[st::S23]);
#ifdef SUBATHON_RATES_015_V24
    out[st::S24] = copy_of(*out[st::S23]);
    advance_v24(*out[st::S24]);
#endif
    for (const auto top : {st::S22, st::S23}) {
        const int fa = top == st::S22 ? st::Fa22 : st::Fa23, fb = fa + 2, fc = fa + 4;
        out[fa] = copy_of(*out[top]); // 21 rows, top kept: head 0 by row count
        alter(*out[fa], "DELETE FROM subathon_migration_history WHERE version BETWEEN 2 AND "
                        "(SELECT max(version)-20 FROM subathon_migration_history)");
        out[fb] = copy_of(*out[top]); // head 0 by the step-1 digest
        alter(*out[fb], forged_step1);
        out[fc] = copy_of(*out[fb]); // V867-1: no qualifying header row either
        alter(*out[fc], foreign_header);
    }
    out[st::H21] = copy_of(*p);
    alter(*out[st::H21], foreign_header);
    out[st::D] = copy_of(*out[st::S22]); // catalog_mismatch
    alter(*out[st::D], "UPDATE subathon_migration_history SET content_sha256=zeroblob(32) "
                       "WHERE version=22");
    out[st::U] = copy_of(*out[st::S23]); // unsupported_version
    append_past_list(*out[st::U]);
    out[st::I] = copy_of(*out[st::S22]); // schema_mismatch: one family table's DDL
    alter(*out[st::I], "ALTER TABLE subathon_milestone_groups ADD COLUMN drift INTEGER", false);
    out[st::P] = std::move(p);
    return out;
}

// One committed unit. A family exception escapes after the writer's rollback.
template <class Body> void in_unit(SqliteWriter &writer, Body body) {
    std::exception_ptr problem;
    const auto result = qt_test_support::run_work(
        writer,
        [&](auto context) -> QVariant {
            const auto session = context.begin();
            try {
                body(session);
                session.commit();
            } catch (...) {
                problem = std::current_exception();
                throw;
            }
            return 1;
        },
        10000);
    if (problem)
        std::rethrow_exception(problem);
    finance::normal(result);
}

// The family's typed refusal with no value.
template <class Body> void refuses(SqliteWriter &writer, Body body) {
    bool typed = false;
    try {
        in_unit(writer, body);
    } catch (const SqliteBundleStorageFailure &e) {
        typed = e.reason() == SqliteBundleStorageReason::invalid_stored_data;
    } catch (const SqliteHoldStorageFailure &e) {
        typed = e.reason() == SqliteHoldStorageReason::invalid_stored_data;
    } catch (const SqliteModifierStorageFailure &e) {
        typed = e.reason() == SqliteModifierStorageReason::invalid_stored_data;
    }
    require(typed, "The family refuses with invalid_stored_data");
}

using SessionBody = std::function<void(const SqliteWorkSession &)>;
using Call = std::function<void(SqliteWriter &)>;

// One entry: v21 literal (P, S22, S23), refusal (Fa..H21); D, U, I refuse at enqueue.
struct ReaderEntry {
    QByteArray name;
    Base base;
    Call value;
    Call refused;
    bool review{};
    bool writes{}; // value cells commit rows (E7)
};

ReaderEntry reader(const char *name, Base base, SessionBody body) {
    return {name, base, [body](auto &w) { in_unit(w, body); },
            [body](auto &w) { refuses(w, body); }};
}

void reopen_financial(finance::File &file, StorageLimits limits) {
    auto drained = std::make_shared<bool>(false);
    require(file.writer->shutdown([drained] { *drained = true; }) == StorageError::none &&
                QTest::qWaitFor([drained] { return *drained; }, 10000),
            "Financial writer drains before reopening");
    file.observer.reset();
    file.writer.reset();
    file.open(limits);
}

void advance_financial(finance::File &file) {
    const auto manifest = fixture_manifest();
    MigrationLimits limits;
    limits.schema_objects = manifest.steps.back().expected_schema.size();
    reopen_financial(file, predecessor::migration_profile());
    report(migrate(*file.writer, {MigrationMode::advance, manifest, limits, {}}),
           CatalogState::current, 21, 21, 1);
    reopen_financial(file, finance::limits());
}

ApplicationOperationKey review_commit(predecessor::Populated &f, const std::string &key,
                                      const ReviewEntryIntent &entry) {
    auto review = f.service();
    const auto result = f.execute(review, f.bind(key, {entry}, f.preview(review, {entry})));
    expected_row(f.reply(result), 1, ReviewDisposition::committed, ReviewStatus::applied);
    return *f.reply(result).rows[0].outcome->facts->bundle;
}

// The fixture's Review facts, counting policy projections (V867T-1).
struct CountedFacts final : ContributionReviewFacts {
    explicit CountedFacts(ContributionReviewFacts &inner) : inner(inner) {}
    AccessDecision check(const ApplicationReferenceReadView &view,
                         const ReviewAuthorityQuery &query) override {
        return inner.check(view, query);
    }
    std::optional<ReviewPolicyFacts> policy(const ApplicationReferenceReadView &view,
                                            const ReviewSelector &selector) override {
        ++calls;
        return inner.policy(view, selector);
    }
    ContributionReviewFacts &inner;
    int calls = 0;
};

template <class Result>
Result review_call(SqliteWriter &writer, ContributionReviewFacts &facts,
                   std::function<void(ContributionReview &, std::function<void(Result)>)> call,
                   int *policies = nullptr) {
    CountedFacts counted(facts);
    ContributionReview review(writer, counted);
    auto result = await<Result>([&](auto done) { call(review, std::move(done)); });
    if (policies)
        *policies = counted.calls;
    return result;
}

// Review refuses before policy projection or at admission.
template <class Result> Call review_refused(ContributionReviewFacts &facts, auto call) {
    return [&facts, call](auto &w) {
        int policies = -1;
        const auto result = review_call<Result>(w, facts, call, &policies);
        const auto *reason = std::get_if<ReviewRefusal>(&result);
        require(reason && *reason == ReviewRefusal::unavailable && policies == 0,
                "Review is unavailable before policy projection");
    };
}

// Effect identities: request ordinal, unit and requested units.
using Effects = std::vector<std::tuple<std::int64_t, core::RequestedUnit, std::int64_t>>;
Effects effects_of(const std::vector<ApplicationEffect> &effects) {
    Effects out;
    for (const auto &e : effects)
        out.emplace_back(e.request_ordinal, e.unit, e.requested_units);
    return out;
}

// rate_image() over an open unit.
struct SessionRows {
    const SqliteWorkSession &s;
    SqlRows rows(const char *sql) const { return s.execute({sql, {}}); }
};
using RateImage = decltype(rate_fixture::rate_image(std::declval<SessionRows>()));

// The committed delta of rm::expect_transition (rate_override_removal/fixture.hpp:306-333)
// for the temporary removal without an acceptance time: the U revision and M decision
// are appended, the head moves to U and every other row is unchanged.
void expect_removal_delta(RateImage before, RateImage after, const rm::Example &contract) {
    const auto take = [](SqlRows &rows, const SqlRow &row) {
        const auto index = rows.indexOf(row);
        require(index >= 0 && std::ranges::all_of(rows[index],
                                                  [](const QVariant &v) {
                                                      return v.metaType().id() ==
                                                             QMetaType::QByteArray;
                                                  }),
                "The removal appends its exact BLOB row");
        rows.removeAt(index);
    };
    const auto base = rate_fixture::blob(contract.before.snapshot_ref);
    using rate_fixture::blob;
    take(after[0],
         {blob("U"), base, rate_fixture::rsv_format, rate_fixture::snapshot_bytes(contract.after)});
    take(after[2], {blob("M"), blob("I"), blob("Z"), base, blob("U"),
                    QByteArray("subathon.internal.rate-override-removal-intent.v1"),
                    rm::expected_intent(rm::Start::temporary),
                    QByteArray("subathon.internal.rate-override-removal-decision.v1"),
                    rm::expected_audit(rm::Start::temporary, false)});
    require(after[4] == SqlRows{{blob("H"), blob("U")}}, "Exactly one head moves to U");
    before[4] = after[4];
    require(after == before, "Every preexisting rate row is unchanged");
}

// Every field of an effect and of its components (sqlite_application_bundle.hpp:157-175).
auto effect_fields(const ApplicationEffect &e) {
    std::vector<std::tuple<ApplicationComponentKind, std::int64_t, std::optional<std::string>>>
        parts;
    for (const auto &c : e.components)
        parts.emplace_back(c.kind, c.units, c.target_ref);
    return std::tuple(e.request_ordinal, e.arithmetic_role, e.unit, e.exact_requested_units,
                      e.requested_units, e.rounding_residual, e.maximum_main_ms, e.deficit_policy,
                      e.deficit_disposition, e.application_explanation, parts);
}

// The disclosed preview members a routed reader must keep, effects in full.
bool same_preview(const ReviewPreviewFacts &a, const ReviewPreviewFacts &b) {
    const auto shape = [](const ReviewPreviewFacts &f) {
        return std::tie(f.selector, f.basis, f.may_decide, f.may_apply, f.blockers, f.occurrences);
    };
    return shape(a) == shape(b) && a.reached_deficit.has_value() == b.reached_deficit.has_value() &&
           std::ranges::equal(a.prospective_effects, b.prospective_effects, {}, effect_fields,
                              effect_fields);
}
} // namespace

class Storage036ReaderRoutingTests final : public QObject {
    Q_OBJECT

    std::unique_ptr<Populated> a, g;
    std::unique_ptr<predecessor::Populated> e;
    std::array<std::unique_ptr<live::Fixture>, 2> fins;
    std::array<Stores, base_count> stores;
    std::vector<ReaderEntry> entries;

    // A: SAR2 origin with its group, held edit B with its job, pending edit C. At
    // v21 the application group is released, B's slot replaced and B stopped.
    void build_a() {
        a = std::make_unique<Populated>(ProducerOptions{.third_target = true, .hold_edit = true});
        (void)a->add_third_occurrence();
        const auto eligible = a->seed("eligible", Case::positive());
        advance_fixture(a->db);
        const auto released = finance::completed<MilestoneReleaseCompletion>([&](auto done) {
            return release_milestone_head(a->db.writer(), Populated::app_occurrence,
                                          std::move(done));
        });
        require(released.disposition == MilestoneReleaseDisposition::released,
                "The application head is released");
        Authority owner;
        const auto replacing = replace(*a);
        const auto bound = bind_replace(a->db, owner, replacing);
        const auto replaced = commit(a->db, owner, replacing, Disposition::committed, bound.get());
        (void)commit(a->db, owner, stop("stop-held-edit", edited(*a)), Disposition::committed);
        stores[base_a] = derive(snapshot(a->db.path()));

        auto &facts = a->facts;
        using Preview = ContributionReview::PreviewResult;
        const auto preview = [eligible](ContributionReview &r, std::function<void(Preview)> done) {
            r.preview({principal, {eligible}}, "synthetic", std::move(done));
        };
        // The one disclosed row of a preview, or null.
        const auto row = [](const Preview &result) -> const ReviewPreviewFacts * {
            const auto *rows = std::get_if<std::vector<ReviewPreviewRow>>(&result);
            return rows && rows->size() == 1 && rows->front().ordinal == 1 && rows->front().facts
                       ? &*rows->front().facts
                       : nullptr;
        };
        // P's preview through the shipped v21 reader is the oracle (867.11).
        const auto v21 = [&] {
            const auto copy = copy_of(*stores[base_a].at(st::P));
            SqliteWriter writer;
            require(writer.open(copy->path(), s3::setup_profile) == StorageError::none,
                    "Open P for the v21 preview");
            const auto result = review_call<Preview>(writer, facts, preview);
            s3::shutdown_writer(writer);
            require(row(result) && row(result)->selector == eligible.selector,
                    "P discloses the eligible row");
            return *row(result);
        }();
        // Store A's finished timer keeps only the score request as an effect: the
        // policy lists micro-points as a finished sibling (producer_fixture.hpp:64-67).
        entries.push_back(
            {"E2 preview", base_a,
             [&facts, preview, row, v21](auto &w) {
                 int policies = 0;
                 const auto result = review_call<Preview>(w, facts, preview, &policies);
                 const auto *f = row(result);
                 require(f && policies == 1 && same_preview(*f, v21) && f->may_apply &&
                             effects_of(f->prospective_effects) ==
                                 Effects{{2, core::RequestedUnit::micro_points, 7}},
                         "Preview projects policy once and keeps P's applicable row");
             },
             review_refused<Preview>(facts, preview), true});
        using Result = ContributionReview::Result;
        const auto key = a->review_command.key;
        const auto original = a->original;
        const auto lookup = [key](ContributionReview &r, std::function<void(Result)> done) {
            r.lookup(key, principal, "synthetic", std::move(done));
        };
        entries.push_back(
            {"E2 lookup", base_a,
             [&facts, lookup, original](auto &w) {
                 // Keep the reply alive: Case::reply returns a reference into it.
                 const auto result = review_call<Result>(w, facts, lookup);
                 const auto &rows = Case::reply(result).rows;
                 // Journaled ordinals read as existing (contribution_review_journal.hpp:426).
                 require(rows.size() == 1 && rows[0].ordinal == 1 &&
                             rows[0].disposition == ReviewDisposition::existing &&
                             rows[0].outcome && rows[0].outcome->status == ReviewStatus::applied &&
                             rows[0].outcome->facts && rows[0].outcome->facts->bundle &&
                             finance::same(*rows[0].outcome->facts->bundle, original),
                         "Lookup selects the committed journal and its SAR2 bundle");
             },
             review_refused<Result>(facts, lookup), true});
        // pending() drops released groups (milestone_detail.hpp:259-262) and stopped
        // ones not independently held (sqlite_milestone_groups.cpp:292-303), in queue
        // order (:601-689): held, stopped B then pending C. Base G carries the
        // interruption flag's distinction (E3 interrupted).
        entries.push_back(reader("E3 pending", base_a, [](const auto &s) {
            const auto pending = SqliteMilestoneGroupStore(s).pending();
            require(pending.size() == 2 && pending[0].group.occurrence == edit::b &&
                        pending[1].group.occurrence == edit::c,
                    "Held, stopped B then pending C; the released group is gone");
        }));
        entries.push_back(reader("E3 stranded", base_a, [](const auto &s) {
            const auto page = SqliteDeliveryJobStore(s).stranded({}, 8);
            require(page.attempts.empty() && !page.next_after, "No stranded delivery attempt");
        }));
        // A journaled command replays. Preview stops at the journal; read decodes the
        // stored MSR1 result, which has no disposition, as replay
        // (sqlite_milestone_interruption.cpp:683-684, :593-611, :613-617).
        entries.push_back(reader("E4 preview", base_a, [replacing](const auto &s) {
            Authority authority;
            const auto preview = preview_milestone_replacement(s, authority, replacing);
            const auto *saved = std::get_if<Disposition>(&preview);
            require(saved && *saved == Disposition::replay, "Preview replays the saved replace");
        }));
        entries.push_back(reader("E4 read", base_a, [replacing, replaced](const auto &s) {
            Authority authority;
            auto read = read_command(s, authority, replacing);
            require(read.disposition == Disposition::replay, "Read replays the replacement");
            read.disposition = Disposition::committed;
            require(read == replaced, "Replay returns the committed members");
        }));
    }

    // G: an unheld Stop of the application group, then edit B released behind
    // it (the STORAGE-027 stopped-origin path, readers_tests.cpp:293-372).
    void build_g() {
        g = std::make_unique<Populated>();
        advance_fixture(g->db);
        Authority owner;
        (void)commit(g->db, owner,
                     stop("stop-unheld-application", application(*g), QueueChoice::continue_queue),
                     Disposition::committed);
        struct Release final : MilestoneEditReleaseAuthority {
            bool allows(const SqliteWorkSession &, const MilestoneTrackKey &,
                        const MilestoneOccurrenceKey &occurrence) override {
                return occurrence == edit::b;
            }
        };
        const auto released = finance::completed<MilestoneReleaseCompletion>([&](auto done) {
            return release_milestone_head(g->db.writer(), Populated::edit_occurrence,
                                          std::make_shared<Release>(), std::move(done));
        });
        require(released.disposition == MilestoneReleaseDisposition::released,
                "Edit B is released behind the stopped application group");
        stores[base_g] = derive(snapshot(g->db.path()));
        // pending() drops the stopped group no decision holds only with the
        // interruption flag (sqlite_milestone_groups.cpp:292-303, milestone_detail.hpp:
        // 177-205) and the released edit always (sqlite_milestone_groups.cpp:400-404).
        entries.push_back(reader("E3 interrupted", base_g, [](const auto &s) {
            require(SqliteMilestoneGroupStore(s).pending().empty(),
                    "The unheld stopped group and the released edit are not pending");
        }));
    }

    // E: a dense SAR1 original from v20, two SAR2 originals, modifiers and rates; at v21
    // one SAR2 record loses terminal ordinal 1, so its mask contradicts its rows.
    void build_e() {
        e = std::make_unique<predecessor::Populated>();
        install_protected(*e);
        const auto dense = review_commit(*e, "dense", e->seed("dense", Case::positive()));
        require(e->db.rows("SELECT format_ref,substr(document,1,4) FROM main.subathon_app_results "
                           "WHERE operation_ref=?",
                           {QByteArray::fromStdString(dense.operation_ref)}) ==
                    SqlRows{{QByteArray("subathon.internal.application-result.v1"),
                             QByteArray("SAR1")}},
                "The owner commits a dense SAR1 original");
        const std::vector requests{finance::request(finance::Unit::milliseconds, 20, "main"),
                                   finance::request(finance::Unit::micro_points, 15, "score"),
                                   finance::request(finance::Unit::whole_count, 1, "count")};
        const auto first = e->seed("terminal", requests, false, true);
        const auto second = e->seed("terminal-2", requests, false, true);
        auto &policy = *e->facts.current;
        policy.timer.hard_end_utc_ms = 50;
        policy.clock.paused = true;
        policy.clock.utc_now_ms = 50;
        policy.finished_siblings = std::vector{finance::Unit::micro_points};
        const auto tagged = review_commit(*e, "terminal", first);
        const auto contradictory = review_commit(*e, "terminal-2", second);
        e->db.write([](const auto &s) {
            const SqliteModifierActivationStore store(s);
            require(store.append_definition(m::old_definition, {}) ==
                            SqliteModifierDefinitionRevision{m::old_definition, 1} &&
                        store.activate("D", "z-old", {}, {"I", "j0", m::moderator, {}})
                                .revision_to_append == m::initial_instance &&
                        store.checkpoint_remaining({"I", "j0"}, "j1", 180000).instance ==
                            m::checkpointed_instance &&
                        store.append_definition(m::new_definition, "z-old") ==
                            SqliteModifierDefinitionRevision{m::new_definition, 2},
                    "Modifier owner commits active and predecessor revisions");
        });
        const auto example = rm::example(rm::Start::temporary);
        for (const auto &input : example.introductions)
            e->db.write([&](const auto &s) {
                const SqliteRateOverrideUnit rates(s);
                rate_fixture::Authority source(rm::permitted());
                const auto preview =
                    rates.preview(source, rate_fixture::literal_rate_trust(), input, example.basis);
                const auto *p = std::get_if<RateEditPreview>(&preview);
                require(p && std::holds_alternative<RateReceiptSelection>(rates.save(
                                 source, rate_fixture::literal_rate_trust(), p->edit, *p, p->basis,
                                 [] { return std::optional<std::int64_t>{0}; })),
                        "Rate owner saves each introduction");
            });
        advance_fixture(e->db);
        predecessor::mutate(
            e->db,
            "DELETE FROM main.subathon_review_terminal_requests WHERE operation_scope=? "
            "AND operation_ref=? AND request_ordinal=1",
            {QByteArray::fromStdString(contradictory.operation_scope),
             QByteArray::fromStdString(contradictory.operation_ref)});
        stores[base_e] = derive(snapshot(e->db.path()));

        // Case::positive() requests 4 ms and 7 micro-points, both physical effects.
        entries.push_back(reader("E1 dense", base_e, [dense](const auto &s) {
            const auto b = SqliteApplicationBundleStore(s).lookup(dense);
            using core::RequestedUnit;
            require(b && finance::same(b->intent.operation, dense) &&
                        effects_of(b->effects) == Effects{{1, RequestedUnit::milliseconds, 4},
                                                          {2, RequestedUnit::micro_points, 7}},
                    "Dense SAR1 history keeps its operation and both effects");
        }));
        entries.push_back(reader("E1 tagged", base_e, [tagged](const auto &s) {
            const auto b = SqliteApplicationBundleStore(s).lookup(tagged);
            require(b && b->effects.size() == 1 && b->effects[0].request_ordinal == 2 &&
                        b->result.document.endsWith(QByteArray::fromHex("0000000300000002010002")),
                    "SAR2 read keeps its two no-effect terminal ordinals");
        }));
        const SessionBody contradicted = [contradictory](const auto &s) {
            (void)SqliteApplicationBundleStore(s).lookup(contradictory);
        };
        entries.push_back({"E1 contradictory", base_e,
                           [contradicted](auto &w) { refuses(w, contradicted); },
                           [contradicted](auto &w) { refuses(w, contradicted); }});
        entries.push_back(reader("E6 definition", base_e, [](const auto &s) {
            const SqliteModifierActivationStore store(s);
            require(store.current_definition("D") ==
                            SqliteModifierDefinitionRevision{m::new_definition, 2} &&
                        store.definition_revision("z-old") ==
                            SqliteModifierDefinitionRevision{m::old_definition, 1},
                    "Head and retained definition keep exact captured factors");
        }));
        entries.push_back(reader("E6 instance", base_e, [](const auto &s) {
            const SqliteModifierActivationStore store(s);
            using Op = ModifierInstanceOperation;
            constexpr auto live_lifetime = ModifierInstanceLifetime::live;
            require(
                store.live_instance("D") ==
                        SqliteModifierInstanceRevision{
                            m::checkpointed_instance, 2, Op::checkpoint, {}, live_lifetime, {}} &&
                    store.instance_revision("j0") ==
                        SqliteModifierInstanceRevision{
                            m::initial_instance, 1, Op::activation, "z-old", live_lifetime, {}},
                "Live and prior instance keep exact duration and provenance");
        }));
        // E7 on the reviewed temporary removal (rate_override_removal/oracle.hpp): the
        // v21 head, preview and receipt, then the committed row delta read after COMMIT.
        // The forged heads refuse head, preview and the valid save alike (V867T-4).
        const auto expected = example.expected_preview();
        const auto removal = [example, expected](auto &w) {
            RateImage before, after;
            in_unit(w, [&](const auto &s) { before = rate_fixture::rate_image(SessionRows{s}); });
            in_unit(w, [&](const auto &s) {
                const SqliteRateOverrideUnit unit(s);
                rm::expect_snapshot(unit.head(), example.before);
                rate_fixture::Authority source(rm::permitted());
                const auto trust = rate_fixture::literal_rate_trust();
                const auto previewed =
                    unit.preview_removal(source, trust, expected.edit, expected.basis);
                const auto *p = std::get_if<RateRemovalPreview>(&previewed);
                require(p && source.reads == 1 &&
                            rm::edit_fields(p->edit) == rm::edit_fields(expected.edit),
                        "Removal preview resolves current authority once (V867P2-1)");
                rm::expect_basis(p->basis, expected.basis);
                rm::expect_proposal(p->proposal, expected.proposal);
                // As expect_saved (fixture.hpp:270-272): the save authorizes once with its
                // own authority and samples once for the new acceptance (T867P2-1).
                rate_fixture::Authority saver(rm::permitted());
                int samples = 0;
                const auto saved = unit.save_removal(saver, trust, p->edit, *p, p->basis, [&] {
                    ++samples;
                    return std::optional<std::int64_t>{};
                });
                const auto *receipt = std::get_if<RateRemovalReceiptSelection>(&saved);
                require(receipt != nullptr && saver.reads == 1 && samples == 1,
                        "The removal stages its receipt, authorized and sampled once");
                rm::expect_receipt(*receipt, RateReceiptOrigin::newly_staged, expected);
            });
            in_unit(w, [&](const auto &s) {
                after = rate_fixture::rate_image(SessionRows{s});
                rm::expect_snapshot(SqliteRateOverrideUnit(s).head(), example.after);
            });
            expect_removal_delta(before, after, example);
        };
        const auto unavailable = [expected](auto &w) {
            // Both entries validate, authorize, then build RateRows
            // (sqlite_rate_overrides.cpp:1383-1418): one authority read each and no
            // sample, as expect_save_refusal (fixture.hpp:275-288). head() takes no
            // authority.
            in_unit(w, [&](const auto &s) {
                const SqliteRateOverrideUnit unit(s);
                rate_fixture::Authority previewer(rm::permitted()), saver(rm::permitted());
                const auto trust = rate_fixture::literal_rate_trust();
                bool sampled = false;
                const auto refused = [](const auto &result) {
                    const auto *r = std::get_if<RateStoreRefusal>(&result);
                    return r && *r == RateStoreRefusal::unavailable;
                };
                require(refused(unit.head()) &&
                            refused(unit.preview_removal(previewer, trust, expected.edit,
                                                         expected.basis)) &&
                            refused(unit.save_removal(saver, trust, expected.edit, expected,
                                                      expected.basis,
                                                      [&] {
                                                          sampled = true;
                                                          return std::optional<std::int64_t>{};
                                                      })) &&
                            previewer.reads == 1 && saver.reads == 1 && !sampled,
                        "Head, removal preview and save are unavailable after authorizing once "
                        "each, unsampled");
            });
        };
        entries.push_back({"E7 rates", base_e, removal, unavailable, false, true});
    }

    // F1: a held refund beside an ordinary hold; F2: then their closures (STORAGE-027).
    // W1 refuses Active, so a bundle-stage application finishes the timer (867.5).
    void build_financial(bool closed) {
        const live::OriginalCredit credited{
            .amount = "10", .requested = 10, .main = 10, .cap_tail = 0, .score = 100, .count = 8};
        auto &fin = fins[closed];
        fin = std::make_unique<live::Fixture>(credited);
        auto &file = fin->file;
        report(migrate(*file.writer,
                       {MigrationMode::advance, connector_intake_repository_manifest(), {}, {}}),
               CatalogState::current, 20, 20, 1);
        reopen_financial(file, finance::limits());
        fin->main("active-main-two", 2);
        const auto original = fin->command("held-refund", "4", 0);
        const auto first = live::accepted(fin->refund(
            original,
            live::quote(
                0, 40, 100, false, live::time(0, {0, 0}, {4, 0}, finance::fraction(4), -4, 0),
                {live::link(finance::CK::score, 2, 2, 0, 0, 40, finance::fraction(2, 5), 40, false),
                 live::link(finance::CK::whole_count, 3, 3, 0, 0, 0, finance::fraction(2, 5),
                            finance::fraction(16, 5), false)})));
        const auto hold = live::require_hold(first, live::HoldReason::deficit, 1, -4, 0);
        const auto ordinary = file.detect(file.ordinary_detection("ordinary-mixed", false));
        const auto both = file.continuation("mixed-refused", hold, {ordinary, hold.locator});
        const ApplicationHoldResolutionBatch batch{
            "ordinary-clear",
            {file.cid},
            both.expected_active,
            {{ordinary.hold_ref, ordinary.version_ref, "v2", finance::document(), {}}},
            "tester",
            "ordinary-clear",
            "Independent ordinary acceptance",
            finance::document(),
            file.ordinary_link(false, ordinary)};
        advance_financial(file);
        const auto finish = [&] {
            fin->move("finish-for-w1",
                      {core::TimerLifecycle::Finished, core::CountdownPhase::Main, 0, 0, false});
        };
        if (!closed) {
            finish();
            stores[base_f1] = derive(snapshot(file.path));
            const auto cid = file.cid;
            entries.push_back(reader("E5 active", base_f1, [cid, hold](const auto &s) {
                const auto held = SqliteFinancialRefundStore(s).active({cid});
                require(held.size() == 1 && finance::same(held[0].locator, hold.locator),
                        "The pending refund keeps its one active hold");
            }));
            entries.push_back(reader("E8 holds", base_f1, [batch](const auto &s) {
                require(SqliteApplicationHoldStore(s).stage_resolution(batch).disposition ==
                            SqliteHoldMutationDisposition::stale_active_set,
                        "An unproven financial closure keeps the active set stale");
            }));
            return;
        }
        require(file.run_reply([&](const auto &s) {
                        return stage_financial_aware_linked_resolution(s, batch);
                    }).disposition == finance::D::ordinary_resolved,
                "Linked resolution closes only the ordinary hold");
        fin->main("fund-after-linked-resolution", 10);
        const auto closure = file.continuation("financial-exact", hold, {hold.locator});
        const auto saved = live::resolved(fin->resolve(closure), closure,
                                          RefundTimerOutcome{finance::TD::applied, {4}});
        finish();
        stores[base_f2] = derive(snapshot(file.path));
        entries.push_back(reader("E5 lookup", base_f2, [original, first](const auto &s) {
            const auto r = SqliteFinancialRefundStore(s).lookup(original.operation);
            require(r && r->timer == first.timer && r->payment_position == first.payment_position,
                    "The held refund keeps its result and payment position");
        }));
        entries.push_back(reader("E5 resolution", base_f2, [closure, saved, hold](const auto &s) {
            const auto r = SqliteFinancialRefundStore(s).lookup_resolution(closure.operation);
            require(r && r->after.token == saved.after.token &&
                        finance::same(r->held.locator, hold.locator),
                    "The closure keeps its after-state and held locator");
        }));
    }

  private slots:
    void initTestCase() {
        try {
            build_a();
            build_g();
            build_e();
            build_financial(false);
            build_financial(true);
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }

    void init() { qt_test_support::fail_on_sql_warnings(); }

    // Base G before routing (867.9): one unreleased application group that a
    // Stop fences and no decision holds or skips; edit B is released.
    void interruptedBaseIsUnheldAndStopped() {
        try {
            require(s3::read_stopped(
                        *stores[base_g].at(st::P),
                        "SELECT (SELECT group_concat(released) FROM subathon_milestone_groups),"
                        "(SELECT group_concat(origin_kind) FROM subathon_milestone_stop_fences),"
                        "(SELECT count(*) FROM subathon_milestone_acceptance_decisions WHERE "
                        "choice<>0)+(SELECT count(*) FROM subathon_milestone_refund_decisions "
                        "WHERE policy<>0),(SELECT group_concat(released) FROM "
                        "subathon_milestone_edit_occurrences)",
                        1) == SqlRows{{"0", "1", 0, "1"}},
                    "G has one unheld stopped application group and a released edit");
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }

    // AC1 (867.4): every shipped-runner store from blank to v21 has a qualifying
    // header and history, so X1 never sees an empty marker; blank v0 has neither.
    void supportedStoresHaveAnX1Marker() {
        using tp::Catalog;
        try {
            for (qint32 version = 0; version <= 21; ++version) {
                s3::DisposableFile file;
                file.create_blank();
                SqliteWriter writer;
                require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                        "Open a blank store");
                if (version > 0) {
                    auto manifest = milestone_slot_interruption_repository_manifest();
                    manifest.steps.resize(version);
                    manifest.supported_starting_versions.resize(version + 1);
                    s3::expect_current(
                        s3::migrate(writer, s3::request(MigrationMode::advance, manifest)), version,
                        version);
                }
                in_unit(writer, [version](const auto &s) {
                    if (version == 0) {
                        require(s.execute({"SELECT count(*) FROM sqlite_schema WHERE name IN "
                                           "('subathon_catalog','subathon_migration_history')",
                                           {}}) == SqlRows{{0}},
                                "A blank store has no catalog tables");
                        return;
                    }
                    require(s.execute({"SELECT (SELECT count(*) FROM subathon_catalog WHERE "
                                       "singleton=1 AND catalog_format=1 AND "
                                       "store_identity='subathon.sqlite-store'),"
                                       "(SELECT count(*) FROM subathon_migration_history)",
                                       {}}) == SqlRows{{1, version}},
                            "One qualifying header row and the full history");
                    const auto expected = version < 19    ? Catalog::legacy
                                          : version == 19 ? Catalog::review
                                          : version == 20 ? Catalog::connector_intake
                                                          : Catalog::interruption;
                    require(tp::catalog(s) == expected, "X1 class at this head");
                });
                s3::shutdown_writer(writer);
            }
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }

    // E1-E8 and E1b: one row per normal entry and store.
    void routing_data() {
        QTest::addColumn<int>("entry");
        QTest::addColumn<int>("store");
        for (std::size_t i = 0; i < entries.size(); ++i)
            for (int s = 0; s < st::count; ++s)
                if (s != st::H21 || entries[i].name.startsWith("E1"))
                    QTest::newRow((entries[i].name + " / " + store_names[s]).constData())
                        << int(i) << s;
    }

    void routing() {
        QFETCH(int, entry);
        QFETCH(int, store);
        try {
            const auto &e = entries[std::size_t(entry)];
            const auto file = copy_of(*stores[e.base].at(store));
            const auto before = file->seal();
            SqliteWriter writer;
            require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
                    "The ordinary writer opens every store");
            std::exception_ptr failure;
            try {
                if (store <= st::routed)
                    e.value(writer);
                else if (store <= st::H21 || e.review)
                    e.refused(writer);
                else
                    require(writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                                StorageError::invalid_work,
                            "The writer refuses ordinary work before any family runs");
            } catch (...) {
                failure = std::current_exception();
            }
            s3::shutdown_writer(writer);
            if (failure)
                std::rethrow_exception(failure);
#ifdef SUBATHON_RATES_015_V24
            if (store == st::S24)
                s3::expect_rows(s3::read_stopped(*file, s3::select_history, 25),
                                rates_015::history24(), "S24 holds the v24 history row");
#endif
            require((store <= st::routed && e.writes) ||
                        (file->seal() == before && !QFileInfo::exists(file->path() + "-journal")),
                    "The stopped file is unchanged");
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }
};

QTEST_GUILESS_MAIN(Storage036ReaderRoutingTests)
#include "reader_routing_tests.moc"
