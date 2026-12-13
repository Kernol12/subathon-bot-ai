// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sqlite_v23_rebuild.hpp"

#include <QStringList>

namespace subathon::server::detail::testing {

// One-shot fault armed for the next rebuild on one disposable path.
struct V23NegativeSpecimen final {
    enum class Phase {
        before_history,      // FK orphan before the history INSERT
        after_history,       // FK orphan after the history INSERT
        busy_contender,      // second connection holds RESERVED through the owner BEGIN
        off_readback,        // TEXT '0' for the FK readback after OFF
        off_and_on_readback, // as off_readback, then TEXT '1' for the first FK ON readback
        mutate_copy,         // after the copy: change one staging value
        omit_copy,           // after the copy: delete one staging row
        extra_copy,          // after the copy: insert one staging row under a new rowid
        committed_restore,   // TEXT '1' for the first FK ON readback after COMMIT
        throw_rebuild,       // std::runtime_error instead of the copy INSERT, inside BEGIN
        throw_restore,       // std::runtime_error instead of the first FK ON after COMMIT
        rolled_back_restore, // as mutate_copy, then TEXT '1' for the first FK ON after ROLLBACK
        busy_commit,         // a reader holds SHARED through the owner COMMIT (STORAGE-047)
    };

    V23NegativeSpecimen(QString path, Phase phase);
    ~V23NegativeSpecimen();
    V23NegativeSpecimen(const V23NegativeSpecimen &) = delete;
    V23NegativeSpecimen &operator=(const V23NegativeSpecimen &) = delete;

    const QString path;
    const Phase phase;
    QStringList attempts;
    qsizetype injection_after{};
    bool orphan_verified{};
    bool foreign_keys_restored{};
    // Typed readback faults applied, and the attempt index of the first.
    int readback_faults{};
    qsizetype fault_at{-1};
    // Attempt index of the one-shot std::runtime_error, if thrown.
    qsizetype thrown_at{-1};
    bool contender_locked{};
    // Keyed counts after a copy fault: missing, extra and changed policy_ref rows.
    QList<qlonglong> keyed;
};

// Wraps the fenced real writer port only in the negative executable.
class V23NegativeOwner final {
  public:
    explicit V23NegativeOwner(V23OwnerConnection &owner);
    ReadResult read(const QString &sql);
    V23OwnerConnection::Control transaction(V23OwnerConnection::Transaction operation);
    QString path() const { return owner_.path(); }
    void before_history();

  private:
    void inject_orphan();
    void inject_copy_fault();
    void fault_readback(ReadResult &result);

    V23OwnerConnection &owner_;
    V23NegativeSpecimen *const specimen_;
};

} // namespace subathon::server::detail::testing
