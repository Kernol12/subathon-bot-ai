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

// The one spelling of a pair in its row (§3).
QByteArray encode(const BackupSettings &settings) {
    return R"({"interval_hours":")" + QByteArray::number(settings.interval_hours) +
           R"(","keep":")" + QByteArray::number(settings.keep) + "\"}";
}
// nullopt: not that spelling, or out of range. Without a row the defaults.
std::optional<BackupSettings> decode_backups(const SavedSection &saved) {
    if (saved.revision == 0)
        return BackupSettings{};
    const auto object = QJsonDocument::fromJson(saved.document).object();
    const BackupSettings settings{object["interval_hours"].toString().toInt(),
                                  object["keep"].toString().toInt(), saved.revision};
    if (!settings.in_range() || encode(settings) != saved.document)
        return {};
    return settings;
}

// One new row of a checked save.
void append(const SqliteWorkSession &session, const std::string &installation,
            const QString &section, std::int64_t revision, const QByteArray &document,
            const std::string &account_ref, std::int64_t utc_ms) {
    (void)session.execute({"INSERT INTO main.subathon_setup_sections "
                           "VALUES(?,?,?,CAST(? AS TEXT),?,?)",
                           {QByteArray::fromStdString(installation), section, qlonglong(revision),
                            document, QByteArray::fromStdString(account_ref), qlonglong(utc_ms)}});
}

// The newest row of one section. nullopt: it is damaged.
std::optional<SavedSection> newest(const SqliteWorkSession &session, const QByteArray &installation,
                                   const QString &section) {
    const QString row = " FROM main.subathon_setup_sections WHERE installation_ref=? AND "
                        "section=? ORDER BY revision DESC LIMIT 1";
    // Its types and lengths come first, so that damage and too little capacity stay apart.
    const auto checked = session.execute(
        {"SELECT CASE WHEN typeof(revision)='integer' AND revision>0 AND typeof(document)='text' "
         "AND length(CAST(document AS BLOB)) BETWEEN 1 AND 262144 AND typeof(account_ref)='blob' "
         "AND length(account_ref) BETWEEN 1 AND 4096 AND typeof(saved_utc_ms)='integer' AND "
         "saved_utc_ms>=0 THEN revision ELSE 0 END,length(CAST(document AS BLOB))" +
             row,
         {installation, section}});
    if (checked.empty())
        return SavedSection{};
    const auto revision = checked.front()[0].toLongLong();
    if (revision == 0)
        return {};
    session.preflight_result(1, 8 + checked.front()[1].toLongLong());
    const auto rows =
        session.execute({"SELECT CAST(document AS BLOB)" + row, {installation, section}});
    return SavedSection{revision, rows.front().front().toByteArray()};
}
} // namespace

std::optional<SavedSections> read_saved_sections(const SqliteWorkSession &session,
                                                 const std::string &installation) {
    const auto id = QByteArray::fromStdString(installation);
    if ((!detail::CatalogWriterAccess::verified_release(session) &&
         !detail::CatalogWriterAccess::verified_v35(session) &&
         !detail::CatalogWriterAccess::verified_v36(session) &&
         !detail::CatalogWriterAccess::verified_v37(session) &&
         !detail::CatalogWriterAccess::verified_v38(session)) ||
        session.execute({"SELECT 1 FROM main.subathon_account_installation WHERE singleton=1 AND "
                         "installation_ref=?",
                         {id}})
                .size() != 1)
        return {};
    // In the primary key every other name sorts before, between or after the six known ones.
    const auto unknown = session.execute(
        {"SELECT EXISTS(SELECT 1 FROM main.subathon_setup_sections WHERE installation_ref=? AND "
         "section<'backups') OR EXISTS(SELECT 1 FROM main.subathon_setup_sections WHERE "
         "installation_ref=? AND section>'backups' AND section<'live_rules') OR EXISTS(SELECT 1 "
         "FROM main.subathon_setup_sections WHERE installation_ref=? AND section>'live_rules' AND "
         "section<'milestones') OR EXISTS(SELECT 1 FROM main.subathon_setup_sections WHERE "
         "installation_ref=? AND section>'milestones' AND section<'rules') OR EXISTS(SELECT 1 FROM "
         "main.subathon_setup_sections WHERE installation_ref=? AND section>'rules' AND "
         "section<'streamelements') OR EXISTS(SELECT 1 FROM main.subathon_setup_sections WHERE "
         "installation_ref=? AND section>'streamelements' AND section<'timer') OR EXISTS(SELECT 1 "
         "FROM main.subathon_setup_sections WHERE installation_ref=? AND section>'timer')",
         {id, id, id, id, id, id, id}});
    if (unknown.front().front().toLongLong() != 0)
        return {};
    auto timer = newest(session, id, "timer");
    if (!timer)
        return {};
    auto rules = newest(session, id, "rules");
    if (!rules)
        return {};
    auto milestones = newest(session, id, "milestones");
    if (!milestones)
        return {};
    auto streamelements = newest(session, id, "streamelements");
    if (!streamelements)
        return {};
    const auto pair = newest(session, id, "backups");
    const auto backups = pair ? decode_backups(*pair) : std::nullopt;
    if (!backups)
        return {};
    return SavedSections{std::move(*timer), std::move(*rules), std::move(*milestones),
                         std::move(*streamelements), *backups};
}

std::optional<SavedSection> newest_live_rules(const SqliteWorkSession &session,
                                              const std::string &installation) {
    return newest(session, QByteArray::fromStdString(installation), "live_rules");
}
void append_live_rules(const SqliteWorkSession &session, const std::string &installation,
                       std::int64_t revision, const QByteArray &document,
                       const std::string &account_ref, std::int64_t utc_ms) {
    append(session, installation, "live_rules", revision, document, account_ref, utc_ms);
}

std::optional<SavedRevisions> revisions_in_force(const SqliteWorkSession &session,
                                                 const std::string &installation,
                                                 const ServerFileConfiguration &current) {
    const auto saved = read_saved_sections(session, installation);
    if (!saved)
        return {};
    // The sections in force, applied again, give the same bytes. Without any the settings
    // themselves come back.
    const auto applied =
        apply_saved_sections(current, saved->timer.document, saved->rules.document,
                             saved->milestones.document, saved->streamelements.document);
    const auto *same = std::get_if<ServerFileConfiguration>(&applied);
    if (!same || same->file_document != current.file_document)
        return {};
    return SavedRevisions{saved->timer.revision, saved->rules.revision, saved->milestones.revision,
                          saved->streamelements.revision};
}

TimerSave save_timer(const SqliteWorkSession &session, const std::string &installation,
                     const ServerFileConfiguration &current, const TimerChange &change,
                     std::unique_ptr<const ServerFileConfiguration> &next) {
    const auto revisions = revisions_in_force(session, installation, current);
    if (!revisions)
        return TimerSave::unavailable;
    const auto revision = revisions->timer;
    if (SqliteApplicationBundleStore(session).read_state() || revision != change.expected_revision)
        return TimerSave::conflict;
    if (revision == std::numeric_limits<std::int64_t>::max() || !change.utc_ms)
        return TimerSave::unavailable;
    const auto document = encode(change.timer, current.timer.timer_ref);
    auto applied = apply_saved_timer(current, document);
    auto *effective = std::get_if<ServerFileConfiguration>(&applied);
    if (!effective) // file and timer together are too large
        return TimerSave::unavailable;
    // Allocated before the write, so that the publication after the commit cannot fail.
    auto settings = std::make_unique<const ServerFileConfiguration>(std::move(*effective));
    append(session, installation, "timer", revision + 1, document, change.account_ref,
           *change.utc_ms);
    next = std::move(settings);
    return TimerSave::staged;
}

std::optional<BackupSettings> read_saved_backups(const SqliteWorkSession &session,
                                                 const std::string &installation,
                                                 const ServerFileConfiguration &file) {
    const auto saved = read_saved_sections(session, installation);
    if (!saved || std::holds_alternative<SavedSectionDamaged>(apply_saved_sections(
                      file, saved->timer.document, saved->rules.document,
                      saved->milestones.document, saved->streamelements.document)))
        return {};
    return saved->backups;
}

TimerSave save_backups(const SqliteWorkSession &session, const std::string &installation,
                       const ServerFileConfiguration &file, const BackupSettings &current,
                       const BackupsChange &change, std::optional<BackupSettings> &next) {
    const auto saved = read_saved_backups(session, installation, file);
    if (!saved || *saved != current)
        return TimerSave::unavailable;
    if (current.revision != change.expected_revision)
        return TimerSave::conflict;
    if (current.revision == std::numeric_limits<std::int64_t>::max() || !change.utc_ms ||
        *change.utc_ms < 0)
        return TimerSave::unavailable;
    auto settings = change.settings;
    settings.revision = current.revision + 1;
    append(session, installation, "backups", settings.revision, encode(settings),
           change.account_ref, *change.utc_ms);
    next = settings;
    return TimerSave::staged;
}

std::optional<RulesSave> refused_base(const SqliteWorkSession &session,
                                      const ServerFileConfiguration &current,
                                      const std::string &configuration_ref,
                                      std::int64_t expected_revision, std::int64_t revision) {
    if (SqliteApplicationBundleStore(session).read_state() ||
        configuration_ref != current.configuration_ref || expected_revision != revision)
        return RulesSave::conflict;
    if (revision == std::numeric_limits<std::int64_t>::max()) // no revision is left
        return RulesSave::unavailable;
    return {};
}

// Both saves of a change. `counter` is the revision of `section`.
static RulesSave save_section(const char *section, std::int64_t SavedRevisions::*counter,
                              const SqliteWorkSession &session, const std::string &installation,
                              const ServerFileConfiguration &current, const RulesChange &change,
                              const RulesCheck &check,
                              std::unique_ptr<const ServerFileConfiguration> &next) {
    const auto revisions = revisions_in_force(session, installation, current);
    if (!revisions)
        return RulesSave::unavailable;
    if (const auto refused = refused_base(session, current, change.configuration_ref,
                                          change.expected_revision, (*revisions).*counter))
        return *refused;
    if (!change.utc_ms || *change.utc_ms < 0)
        return RulesSave::unavailable;
    // Allocated before the write, as in save_timer.
    RulesCandidate candidate;
    if (const auto checked = check(candidate); checked != RulesSave::staged)
        return checked;
    append(session, installation, section, (*revisions).*counter + 1, candidate.document,
           change.account_ref, *change.utc_ms);
    next = std::move(candidate.settings);
    return RulesSave::staged;
}

RulesSave save_rules(const SqliteWorkSession &session, const std::string &installation,
                     const ServerFileConfiguration &current, const RulesChange &change,
                     const RulesCheck &check,
                     std::unique_ptr<const ServerFileConfiguration> &next) {
    return save_section("rules", &SavedRevisions::rules, session, installation, current, change,
                        check, next);
}
RulesSave save_milestones(const SqliteWorkSession &session, const std::string &installation,
                          const ServerFileConfiguration &current, const RulesChange &change,
                          const RulesCheck &check,
                          std::unique_ptr<const ServerFileConfiguration> &next) {
    return save_section("milestones", &SavedRevisions::milestones, session, installation, current,
                        change, check, next);
}

std::optional<ChannelRow> next_channel(const ServerFileConfiguration &current, std::int64_t saved,
                                       std::string_view channel) {
    if (saved != 0 && current.streamelements_channel_id == channel)
        return ChannelRow{saved, {}, {}};
    if (saved == std::numeric_limits<std::int64_t>::max())
        return {};
    ChannelRow row{
        saved + 1, QByteArray::fromStdString(encode_streamelements(current, channel)), {}};
    auto applied = apply_saved_sections(current, {}, {}, {}, row.document);
    auto *effective = std::get_if<ServerFileConfiguration>(&applied);
    if (!effective)
        return {};
    row.settings = std::make_unique<const ServerFileConfiguration>(std::move(*effective));
    return row;
}
void append_channel(const SqliteWorkSession &session, const std::string &installation,
                    const ChannelRow &row, const std::string &account_ref, std::int64_t utc_ms) {
    append(session, installation, "streamelements", row.revision, row.document, account_ref,
           utc_ms);
}

} // namespace subathon::server::program
