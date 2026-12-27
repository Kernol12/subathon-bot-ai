// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_inside.hpp"

#include "credential_repository_internal.hpp"
#include "live_clock_store.hpp"
#include "setup_sections.hpp"
#include "sqlite_snapshot.hpp"
#include "writer_profile.hpp"

#include <stdexcept>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>

namespace subathon::server::program {
namespace {
using credential_detail::RepositoryAccess;

// Before the first Start: the included file with the saved sections, as Program::bind reads them.
bool ready_to_start(const SqliteWorkSession &session, const std::string &installation,
                    const QByteArray &file) {
    const auto decoded = decode_server_file(file);
    const auto *included = std::get_if<ServerFileConfiguration>(&decoded);
    const auto saved = read_saved_sections(session, installation);
    if (!included || !saved)
        return false;
    const auto applied = apply_saved_sections(*included, saved->timer.document,
                                              saved->rules.document, saved->milestones.document);
    const auto *effective = std::get_if<ServerFileConfiguration>(&applied);
    return effective && effective->milestones.targets.size() <= maximum_saved_milestones &&
           detail::LiveClockStore::sound(session, installation, effective->timer.timer_ref, {});
}

// After it: the retained configuration, which snapshot::check has compared with its rules.
bool started(const SqliteWorkSession &session, const std::string &installation,
             const std::string &configuration_ref, const ServerFileConfiguration &bound) {
    const detail::LiveConfig clock{bound.configuration_ref, bound.timer.config};
    return configuration_ref == bound.configuration_ref &&
           revisions_in_force(session, installation, bound) &&
           detail::LiveClockStore::sound(session, installation, bound.timer.timer_ref, &clock);
}

// The key opens this one saved credential. Its value is erased at once.
bool opens(std::span<const unsigned char> key, const QByteArray &scope, const QByteArray &record) {
    constexpr std::size_t id = RepositoryAccess::file_magic.size(), secret = id + 16;
    if (key.size() != RepositoryAccess::file_size || scope.isEmpty() || record.isEmpty())
        return false;
    const auto value = credential_detail::open_record(
        credential_detail::byte_view(scope), credential_detail::byte_view(record),
        key.subspan(id).first<16>(), key.subspan(secret).first<32>());
    return std::holds_alternative<CredentialValue>(value);
}
} // namespace

MigrationReason check_inside(const BackupInside &backup) {
    return detail::snapshot::check(
        backup.image, backup.bytes, production_profile.writer, backup.opened,
        [&](const SqliteWorkSession &session, const QByteArray &installation,
            const ServerFileConfiguration *bound) {
            const auto id = installation.toStdString();
            const auto stored = SqliteAccountSessionUnit(session, {}).read_installation(id);
            if (std::holds_alternative<AccountSessionReadFailure>(stored))
                return false;
            const auto state = SqliteApplicationBundleStore(session).read_state();
            // The archive includes the file exactly as long as the database does not have it.
            if (state.has_value() != (bound != nullptr) ||
                backup.configuration.isEmpty() != !!bound)
                return false;
            return bound ? started(session, id, state->configuration_ref, *bound)
                         : ready_to_start(session, id, backup.configuration);
        },
        [&](const QByteArray &scope, const QByteArray &record) {
            if (!opens(backup.key, scope, record))
                throw std::runtime_error("A saved credential does not open");
        });
}
} // namespace subathon::server::program
