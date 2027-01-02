// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_inside.hpp"

#include "credential_repository_internal.hpp"
#include "live_clock_store.hpp"
#include "restore.hpp"
#include "setup_sections.hpp"
#include "sqlite_snapshot.hpp"
#include "writer_profile.hpp"

#include <QStringDecoder>
#include <stdexcept>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>

namespace subathon::server::program {
namespace {
using credential_detail::RepositoryAccess;

// Whether --installation can name it (parse in startup.cpp). A leading U+FEFF is part of the name.
bool selectable(const QByteArray &installation) {
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::ConvertInitialBom);
    const QString text = utf8(installation);
    return !utf8.hasError() && text.toUtf8() == installation && !text.isEmpty() &&
           !text.contains(QChar::Null) && !text.startsWith("--");
}

// Before the first Start: the included file with the saved sections, as Program::bind reads them.
bool ready_to_start(const SqliteWorkSession &session, const std::string &installation,
                    const QByteArray &file) {
    const auto decoded = decode_server_file(file);
    const auto *included = std::get_if<ServerFileConfiguration>(&decoded);
    const auto saved = read_saved_sections(session, installation);
    if (!included || !saved)
        return false;
    const auto applied =
        apply_saved_sections(*included, saved->timer.document, saved->rules.document,
                             saved->milestones.document, saved->streamelements.document);
    const auto *effective = std::get_if<ServerFileConfiguration>(&applied);
    return effective && effective->milestones.targets.size() <= maximum_saved_milestones &&
           read_live_rules(session, installation, nullptr, 0).has_value() &&
           detail::LiveClockStore::sound(session, installation, effective->timer.timer_ref, {});
}

// After it: the retained configuration, which snapshot::check has compared with its rules. A live
// save needs a started event (#1944).
bool started(const SqliteWorkSession &session, const std::string &installation,
             const ApplicationStateSnapshot &state, const ServerFileConfiguration &bound) {
    const detail::LiveConfig clock{bound.configuration_ref, bound.timer.config};
    const auto sections = revisions_in_force(session, installation, bound);
    const auto *start = state.timer.lifecycle != core::TimerLifecycle::Ready ? &bound : nullptr;
    return state.configuration_ref == bound.configuration_ref && sections &&
           read_live_rules(session, installation, start, sections->rules).has_value() &&
           detail::LiveClockStore::sound(session, installation, bound.timer.timer_ref, &clock,
                                         state.balances);
}

// Absent if the key opens this one saved credential. Its value is erased at once.
std::optional<CredentialError> refused(std::span<const unsigned char> key, const QByteArray &scope,
                                       const QByteArray &record) {
    constexpr std::size_t id = RepositoryAccess::file_magic.size(), secret = id + 16;
    if (key.size() != RepositoryAccess::file_size || scope.isEmpty() || record.isEmpty())
        return CredentialError::invalid_record;
    const auto value = credential_detail::open_record(
        credential_detail::byte_view(scope), credential_detail::byte_view(record),
        key.subspan(id).first<16>(), key.subspan(secret).first<32>());
    const auto *error = std::get_if<CredentialError>(&value);
    return error ? std::optional(*error) : std::nullopt;
}
} // namespace

BackupInsideResult check_inside(const BackupInside &backup) {
    bool no_crypto = false, waits = false;
    std::optional<RestoreInside> restore;
    const auto reason = detail::snapshot::check(
        backup.image, backup.bytes, production_profile.writer, backup.opened,
        [&](const SqliteWorkSession &session, const QByteArray &installation,
            const ServerFileConfiguration *bound) {
            if (!selectable(installation))
                return false;
            const auto id = installation.toStdString();
            const auto stored = SqliteAccountSessionUnit(session, {}).read_installation(id);
            if (std::holds_alternative<AccountSessionReadFailure>(stored))
                return false;
            const auto state = SqliteApplicationBundleStore(session).read_state();
            // The archive includes the file exactly as long as the database does not have it.
            if (state.has_value() != (bound != nullptr) ||
                backup.configuration.isEmpty() != !!bound)
                return false;
            const auto newest = newest_restore(session);
            if (newest && newest->contradicts_itself())
                return false;
            waits = newest && !newest->decided;
            if (backup.restore) {
                const auto owner = session.execute(
                    {"SELECT 1 FROM main.subathon_permission_head WHERE installation_ref=?",
                     {installation}});
                restore = {restore_facts(session, id).value(),
                           bound ? bound->file_document : backup.configuration, !owner.isEmpty()};
            }
            return bound ? started(session, id, *state, *bound)
                         : ready_to_start(session, id, backup.configuration);
        },
        [&](const QByteArray &scope, const QByteArray &record) {
            if (const auto error = refused(backup.key, scope, record)) {
                no_crypto = *error == CredentialError::crypto_unavailable;
                throw std::runtime_error("A saved credential does not open");
            }
        });
    if (reason != MigrationReason::none)
        return {reason, no_crypto};
    return {reason, no_crypto, waits, std::move(restore)};
}
} // namespace subathon::server::program
