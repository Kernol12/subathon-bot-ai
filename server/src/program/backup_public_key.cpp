// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_public_key.hpp"

// Inert stubs (#1646, handoff 1): no input and no output.
namespace subathon::server::program {
BackupPublicKey read_backup_public_key(const QString &configuration_file) {
    return testing::read_backup_public_key(configuration_file, {});
}

int run_set_backup_key(int, const char *const *) { return testing::set_backup_key({}, {}).code; }

BackupPublicKey testing::read_backup_public_key(const QString &, const SimulatedOwners &) {
    return {BackupPublicKeyStatus::feature_not_implemented};
}

testing::SetBackupKeyResult testing::set_backup_key(const QByteArrayList &,
                                                    const SimulatedOwners &) {
    return {70, {}};
}
} // namespace subathon::server::program
