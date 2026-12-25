// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_sections.hpp"

#include "sqlite_migration_inspection.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QStringDecoder>
#include <limits>
#include <subathon/server/sqlite_application_bundle.hpp>

namespace subathon::server::program {
namespace {
QJsonValue number(const std::optional<std::int64_t> &value) {
    return value ? QJsonValue(qint64(*value)) : QJsonValue();
}

// The complete timer object of the server file. The caller has refused `confirmation`.
QByteArray encode(const ServerFileTimer &timer, const std::string &timer_ref) {
    const auto &config = timer.config;
    // QString::fromStdString would drop a leading U+FEFF, and the row could never be used.
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::ConvertInitialBom);
    const QString reference = utf8(QByteArrayView(timer_ref));
    const QJsonObject object{
        {"timer_ref", reference},
        {"initial_main_ms", qint64(timer.initial_main_ms)},
        {"maximum_main_ms", number(timer.maximum_main_ms)},
        {"end_mode", config.end_mode == core::TimerEndMode::Immediate ? "immediate" : "grace"},
        {"grace_duration_ms", qint64(config.grace_duration_ms)},
        {"grace_reuse", config.grace_reuse == core::GraceReuse::Shared ? "shared" : "fresh"},
        {"hard_end_utc_ms", number(config.hard_end_utc_ms)}};
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
} // namespace

std::optional<SavedTimer> read_saved_timer(const SqliteWorkSession &session,
                                           const std::string &installation) {
    const auto id = QByteArray::fromStdString(installation);
    if (!detail::CatalogWriterAccess::verified_v35(session) ||
        session.execute({"SELECT 1 FROM main.subathon_account_installation WHERE singleton=1 AND "
                         "installation_ref=?",
                         {id}})
                .size() != 1)
        return {};
    // Every other section name sorts before or after `timer` in the primary key.
    const auto unknown = session.execute(
        {"SELECT EXISTS(SELECT 1 FROM main.subathon_setup_sections WHERE installation_ref=? AND "
         "section<'timer') OR EXISTS(SELECT 1 FROM main.subathon_setup_sections WHERE "
         "installation_ref=? AND section>'timer')",
         {id, id}});
    if (unknown.front().front().toLongLong() != 0)
        return {};
    // Its types and lengths come first, so that damage and too little capacity stay apart.
    const QString newest = " FROM main.subathon_setup_sections WHERE installation_ref=? AND "
                           "section='timer' ORDER BY revision DESC LIMIT 1";
    const auto checked = session.execute(
        {"SELECT CASE WHEN typeof(revision)='integer' AND revision>0 AND typeof(document)='text' "
         "AND length(CAST(document AS BLOB)) BETWEEN 1 AND 262144 AND typeof(account_ref)='blob' "
         "AND length(account_ref) BETWEEN 1 AND 4096 AND typeof(saved_utc_ms)='integer' AND "
         "saved_utc_ms>=0 THEN revision ELSE 0 END,length(CAST(document AS BLOB))" +
             newest,
         {id}});
    if (checked.empty())
        return SavedTimer{};
    const auto revision = checked.front()[0].toLongLong();
    if (revision == 0)
        return {};
    session.preflight_result(1, 8 + checked.front()[1].toLongLong());
    const auto rows = session.execute({"SELECT CAST(document AS BLOB)" + newest, {id}});
    return SavedTimer{revision, rows.front().front().toByteArray()};
}

std::optional<std::int64_t> revision_in_force(const SqliteWorkSession &session,
                                              const std::string &installation,
                                              const ServerFileConfiguration &current) {
    const auto saved = read_saved_timer(session, installation);
    if (!saved)
        return {};
    // The timer in force, applied again, gives the same bytes. Without a saved timer the settings
    // themselves come back.
    const auto applied = apply_saved_timer(current, saved->document);
    const auto *same = std::get_if<ServerFileConfiguration>(&applied);
    if (!same || same->file_document != current.file_document)
        return {};
    return saved->revision;
}

TimerSave save_timer(const SqliteWorkSession &session, const std::string &installation,
                     const ServerFileConfiguration &current, const TimerChange &change,
                     std::unique_ptr<const ServerFileConfiguration> &next) {
    const auto revision = revision_in_force(session, installation, current);
    if (!revision)
        return TimerSave::unavailable;
    if (SqliteApplicationBundleStore(session).read_state() || *revision != change.expected_revision)
        return TimerSave::conflict;
    if (*revision == std::numeric_limits<std::int64_t>::max() || !change.utc_ms)
        return TimerSave::unavailable;
    const auto document = encode(change.timer, current.timer.timer_ref);
    auto applied = apply_saved_timer(current, document);
    auto *effective = std::get_if<ServerFileConfiguration>(&applied);
    if (!effective) // file and timer together are too large
        return TimerSave::unavailable;
    // Allocated before the write, so that the publication after the commit cannot fail.
    auto settings = std::make_unique<const ServerFileConfiguration>(std::move(*effective));
    (void)session.execute(
        {"INSERT INTO main.subathon_setup_sections "
         "VALUES(?,'timer',?,CAST(? AS TEXT),?,?)",
         {QByteArray::fromStdString(installation), qlonglong(*revision + 1), document,
          QByteArray::fromStdString(change.account_ref), qlonglong(*change.utc_ms)}});
    next = std::move(settings);
    return TimerSave::staged;
}

} // namespace subathon::server::program
