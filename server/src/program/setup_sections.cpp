// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_sections.hpp"

#include "sqlite_migration_inspection.hpp"

namespace subathon::server::program {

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

// Inert until the code of #1678: it refuses every save and writes nothing.
TimerSave save_timer(const SqliteWorkSession &, const std::string &,
                     const ServerFileConfiguration &, const TimerChange &,
                     std::unique_ptr<const ServerFileConfiguration> &) {
    return TimerSave::unavailable;
}

} // namespace subathon::server::program
