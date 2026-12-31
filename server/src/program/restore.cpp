// SPDX-License-Identifier: GPL-3.0-or-later
#include "restore.hpp"

#include "sqlite_migration_inspection.hpp"

#include <QDir>
#include <QFileInfo>
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace subathon::server::program {
namespace {
constexpr qsizetype reference_bytes = 32;
constexpr auto decision_form = "RC1";

bool same(const StoredInstallationFacts &a, const StoredInstallationFacts &b) {
    return a.current.installation_ref == b.current.installation_ref &&
           a.current.session_epoch_ref == b.current.session_epoch_ref &&
           a.revision_ref == b.revision_ref;
}

// The greatest receipt, empty without receipts. The allocator must agree with it.
QByteArray highest_receipt(const SqliteWorkSession &session) {
    const auto rows = session.execute(
        {"SELECT last_allocated,(SELECT max(receipt_id) FROM main.subathon_receipts) FROM "
         "main.subathon_receipt_allocator WHERE singleton=1",
         {}});
    if (rows.size() != 1 || rows.front()[0].isNull() != rows.front()[1].isNull() ||
        rows.front()[0].toByteArray() != rows.front()[1].toByteArray())
        throw std::runtime_error("The receipts and their allocator disagree");
    return rows.front()[0].toByteArray();
}

// Both kinds of milestone groups take their positions from one queue.
qint64 highest_group(const SqliteWorkSession &session) {
    return session
        .execute({"SELECT max(coalesce((SELECT max(queue_order) FROM "
                  "main.subathon_milestone_groups),0),coalesce((SELECT max(queue_order) FROM "
                  "main.subathon_milestone_edit_occurrences),0))",
                  {}})
        .front()
        .front()
        .toLongLong();
}
} // namespace

RestoreFolder restore_folder(const QString &database) {
    const QFileInfo file(database);
    const auto real = file.canonicalFilePath();
    auto folder = real.isEmpty() ? file.dir().canonicalPath() : QFileInfo(real).path();
    if (folder.isEmpty()) // Its parent is missing too. Only the path itself is left.
        folder = QDir::cleanPath(file.absolutePath());
    const auto name = QFileInfo(folder).fileName();
    if (name.startsWith("restore-unfinished-"))
        return {RestoreFolder::Kind::unfinished, {}};
    const QString start = "restored-";
    const auto digits = name.sliced(name.startsWith(start) ? start.size() : name.size());
    if (digits.size() != 2 * reference_bytes || !std::ranges::all_of(digits, [](QChar c) {
            return QStringView(u"0123456789abcdef").contains(c);
        }))
        return {};
    return {RestoreFolder::Kind::restored, QByteArray::fromHex(digits.toLatin1())};
}

std::optional<RestoreRow> newest_restore(const SqliteWorkSession &session) {
    if (!detail::CatalogWriterAccess::verified_release(session) &&
        !detail::CatalogWriterAccess::verified_v36(session) &&
        !detail::CatalogWriterAccess::verified_v37(session) &&
        !detail::CatalogWriterAccess::verified_v38(session))
        throw std::runtime_error("The store is not release 1, v36, v37 or v38");
    // Opening the store has checked the constraints of the table and its reference to the marker.
    const auto rows = session.execute(
        {"SELECT ordinal,restore_ref,restored_utc_ms,highest_receipt,highest_group,"
         "decision_ref IS NOT NULL,NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_clearances "
         "WHERE marker_ref=restore_ref) FROM main.subathon_restores ORDER BY ordinal DESC LIMIT 1",
         {}});
    if (rows.isEmpty())
        return {};
    const auto &row = rows.front();
    return RestoreRow{row[0].toLongLong(),  row[1].toByteArray(), row[2].toLongLong(),
                      row[3].toByteArray(), row[4].toLongLong(),  row[5].toBool(),
                      row[6].toBool()};
}

bool restore_decided(const SqliteWorkSession &session, const QByteArray &restore_ref) {
    const auto start = decision_form + restore_ref;
    return !session
                .execute({"SELECT 1 FROM main.subathon_restores r JOIN "
                          "main.subathon_rule_chain_clearances c ON c.marker_ref=r.restore_ref AND "
                          "c.decision_ref=r.decision_ref WHERE r.ordinal=(SELECT max(ordinal) FROM "
                          "main.subathon_restores) AND r.restore_ref=? AND "
                          "length(r.decision_ref)=? AND substr(r.decision_ref,1,?)=? AND NOT "
                          "EXISTS(SELECT 1 FROM main.subathon_restore_markers WHERE marker_ref NOT "
                          "IN (SELECT marker_ref FROM main.subathon_rule_chain_clearances))",
                          {restore_ref, start.size() + reference_bytes, start.size(), start}})
                .isEmpty();
}

QByteArray decide_restore(const SqliteWorkSession &session, const QByteArray &restore_ref,
                          const QByteArray &revision, const std::string &account, qint64 utc_ms) {
    const auto decision = decision_form + restore_ref + revision;
    (void)session.execute(
        {"UPDATE main.subathon_restores SET decision_ref=?,actor_ref=?,decided_utc_ms=? WHERE "
         "ordinal=(SELECT max(ordinal) FROM main.subathon_restores) AND restore_ref=? AND "
         "decision_ref IS NULL",
         {decision, QByteArray::fromStdString(account), utc_ms, restore_ref}});
    (void)session.execute(
        {"INSERT INTO main.subathon_rule_chain_clearances(marker_ref,decision_ref) SELECT "
         "marker_ref,? FROM main.subathon_restore_markers WHERE marker_ref NOT IN (SELECT "
         "marker_ref FROM main.subathon_rule_chain_clearances)",
         {decision}});
    if (!restore_decided(session, restore_ref))
        throw std::runtime_error("The decision is not proved");
    return decision;
}

std::optional<RestoreFacts> restore_facts(const SqliteWorkSession &session,
                                          const std::string &installation) {
    auto newest = newest_restore(session);
    const auto stored = SqliteAccountSessionUnit(session, {}).read_installation(installation);
    if (const auto *failure = std::get_if<AccountSessionReadFailure>(&stored)) {
        if (*failure == AccountSessionReadFailure::missing)
            return {};
        throw AccountSessionStorageFailure(*failure);
    }
    return RestoreFacts{std::get<StoredInstallationFacts>(stored), std::move(newest),
                        highest_receipt(session), highest_group(session)};
}

bool mark_restored(SqliteWriter &writer, const RestoreFacts &expected, const RestoreMark &mark) {
    if (mark.restore_ref.size() != reference_bytes || !mark.utc_ms ||
        mark.epoch == expected.installation.current.session_epoch_ref ||
        (expected.newest && expected.newest->contradicts_itself()))
        return false;
    const qint64 last = expected.newest ? expected.newest->ordinal : 0;
    if (last == std::numeric_limits<qint64>::max())
        return false;
    // Everything that returns early or throws here rolls the whole transaction back.
    const auto work = writer.run_idle_owner_work([&](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        const auto found = restore_facts(session, expected.installation.current.installation_ref);
        if (!found || !same(found->installation, expected.installation) ||
            found->newest != expected.newest ||
            found->highest_receipt != expected.highest_receipt ||
            found->highest_group != expected.highest_group)
            return {};
        // An epoch that any stored sign-in has captured could let it in again.
        if (!session
                 .execute({"SELECT 1 FROM main.subathon_account_sessions WHERE "
                           "installation_epoch_ref=? LIMIT 1",
                           {QByteArray::fromStdString(mark.epoch)}})
                 .isEmpty())
            return {};
        // It refuses an empty epoch and an empty or unchanged revision itself.
        if (SqliteAccountSessionUnit(session, {})
                .replace_installation_epoch(expected.installation, mark.epoch, mark.revision) !=
            LifecycleWriteResult::staged)
            return {};
        (void)session.execute({"INSERT INTO main.subathon_restore_markers(marker_ref) VALUES(?)",
                               {mark.restore_ref}});
        (void)session.execute(
            {"INSERT INTO main.subathon_restores(ordinal,restore_ref,restored_utc_ms,"
             "highest_receipt,highest_group) VALUES(?,?,?,?,?)",
             {last + 1, mark.restore_ref, *mark.utc_ms,
              found->highest_receipt.isEmpty() ? QVariant() : QVariant(found->highest_receipt),
              found->highest_group}});
        session.commit();
        return last + 1;
    });
    return work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
           work.value == QVariant(last + 1);
}
} // namespace subathon::server::program
