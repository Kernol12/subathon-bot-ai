// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <functional>
#include <optional>
#include <subathon/server/sqlite_migrations.hpp>
#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server::program {
namespace testing {
class UnfinishedCopyFixture; // Only in tests/qt/api_009a/restore_tests.cpp.
}

// Brings the database of one unfinished, unpublished copy up to this program's schema
// (storage-008-upgrade-v1). Linux, on the Qt owner thread. Everything is private, because nobody
// but the test fixture may call it yet.
//
// The caller holds the private restore-unfinished- folder and its files alone from before the call
// until after it. `database` is the existing absolute path of the store and `from` its schema.
// Whatever the end is, the copy stays unfinished: the step removes, repeats and publishes nothing.
class UnfinishedCopy final {
    friend class testing::UnfinishedCopyFixture;

    // The oldest schema that can be converted. #738 pins it. Until then every conversion refuses.
    static constexpr std::optional<qint32> oldest{};

    enum class End {
        refused,  // Before the database was opened.
        failed,   // Nothing about the copy may be trusted.
        unknown,  // The answer of a commit got lost. This outweighs every other reason.
        verified, // Advanced, verified by a second open, closed and flushed.
    };
    struct Setup { // For tests only. No argument, environment value or file reaches it.
        std::optional<qint32> supported = oldest;
        std::function<void(SqliteWriter &)> opened{}; // After each open, before its run.
    };
    struct Outcome {
        End end = End::refused;
        std::optional<MigrationResult> advance{}, verification{}; // What each run really returned.
    };
    [[nodiscard]] static Outcome run(const QString &database, qint32 from, const Setup &setup);
};
} // namespace subathon::server::program
