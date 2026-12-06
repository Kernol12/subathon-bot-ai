// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001 (#333) tests PR4: the #270-backed GrantStore (C333-ADAPTER) on a real SqliteWriter
// over the production credential manifest (v16) and a real provisioned #270 key. Only the
// AuthorityPort is a fake (PR #960 G-1). The test thread owns the writer; adapter calls run on
// a worker thread (the authorization thread). Synthetic values only.
#include "../support/credential_key_fixture.hpp"
#include "../support/restart_store_copy.hpp"
#include "vectors.hpp"
#include <QFile>
#include <QThread>
#include <atomic>
#include <subathon/server/detail/twitch_sqlite_grant_store.hpp>
#include <subathon/server/sqlite_credential_catalog.hpp>
#include <subathon/server/sqlite_migrations.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace twitch_sql {
using namespace twitch_test;
namespace srv = subathon::server;
using qt_test_support::require;
inline constexpr int timeout = 20000;

// Records contract "Scope and slots": {installation_ref, twitch, connector_ref,
// InstallationSubject, slot}.
inline constexpr std::string_view installation = "inst-1";
inline constexpr std::string_view connector = "twitch-main";
inline std::string_view slot_ref(Slot slot) {
    return slot == Slot::application   ? "twitch.application"
           : slot == Slot::broadcaster ? "twitch.grant.broadcaster"
                                       : "twitch.grant.bot";
}
inline srv::CredentialScope scope_of(Slot slot) {
    return {installation, srv::ConnectorProvider::twitch, connector, srv::InstallationSubject{},
            slot_ref(slot)};
}

// Runs `call` on a new thread while this (owner) thread pumps events. nullopt: no return in
// time; the thread is then left running rather than destroyed.
template <class Call> auto off_owner(Call call) -> std::optional<decltype(call())> {
    using Result = decltype(call());
    auto out = std::make_shared<std::optional<Result>>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    auto *thread = QThread::create([call, out, done]() mutable {
        out->emplace(call());
        done->store(true);
    });
    thread->start();
    if (!QTest::qWaitFor([done] { return done->load(); }, timeout))
        return std::nullopt;
    thread->wait();
    delete thread;
    return std::move(*out);
}

inline ManagementDecision decided(std::string ref, Operation op = Operation::configure_application,
                                  std::optional<GrantRole> role = std::nullopt) {
    return {op, role, "acct-1", "S1", std::move(ref)};
}
inline UnitAuthority unit_authority(Operation op, std::optional<GrantRole> role, bool fresh) {
    UnitAuthority a;
    a.binding = binding();
    a.operation = op;
    a.role = role;
    a.require_fresh = fresh;
    return a;
}

// The fake binding check: records each in_unit call and whether the session it received runs
// SQL (a live unit), then allows (`unit`), denies (nullopt) or throws.
struct FakeUnitAuthority final : AuthorityPort {
    std::optional<ManagementDecision> pre = decided("pre-1"), unit = decided("in-1");
    bool throw_in_unit = false, live_session = false;
    std::atomic<int> current_calls{0}, in_unit_calls{0};
    SessionBinding seen;
    Operation seen_operation{};
    std::optional<GrantRole> seen_role;
    bool seen_fresh = false;
    std::optional<ManagementDecision> current(const SessionBinding &, Operation,
                                              std::optional<GrantRole>, bool) override {
        ++current_calls;
        return pre;
    }
    std::optional<ManagementDecision> in_unit(const srv::SqliteWorkSession &session,
                                              const SessionBinding &b, Operation op,
                                              std::optional<GrantRole> role, bool fresh) override {
        ++in_unit_calls;
        seen = b;
        seen_operation = op;
        seen_role = role;
        seen_fresh = fresh;
        try {
            live_session =
                session.execute({"SELECT count(*) FROM main.subathon_provider_credentials", {}})
                    .size() == 1;
        } catch (...) {
            live_session = false;
        }
        if (throw_in_unit)
            throw std::runtime_error("synthetic in-unit failure");
        return unit;
    }
};

// A peek through an independent #270 repository unit: 0 value, 1 missing, 2 CredentialError.
struct Peek {
    int kind = -1;
    Bytes bytes;
};
using Table = std::vector<std::pair<QByteArray, QByteArray>>; // scope, raw record

// A disposable copy of the migrated template with a writer, a #270 key, the fake authority and
// the adapter under test.
class Store final {
  public:
    explicit Store(const QString &migrated, srv::StorageLimits limits = {}, bool open = true)
        : path(dir.filePath("store.sqlite")) {
        require(dir.isValid() && QFile::copy(migrated, path), "Disposable copy of the template");
        const auto key_path = keys.file();
        credential_test_support::KeyFixture::write(key_path);
        auto provisioned = credential_test_support::provision_path(key_path);
        require(std::holds_alternative<srv::CredentialKey>(provisioned),
                "Synthetic key provisions");
        key.emplace(std::get<srv::CredentialKey>(std::move(provisioned)));
        writer = std::make_unique<srv::SqliteWriter>();
        if (open)
            reopen(limits);
        else
            make_adapter();
    }
    ~Store() {
        adapter.reset();
        if (writer && writer_open) {
            auto stopped = std::make_shared<bool>(false);
            if (writer->shutdown([stopped] { *stopped = true; }) == srv::StorageError::none)
                (void)QTest::qWaitFor([stopped] { return *stopped; }, timeout);
        }
    }
    // A restart: new writer and adapter over the same file and key.
    void reopen(srv::StorageLimits limits = {}) {
        adapter.reset();
        writer = std::make_unique<srv::SqliteWriter>();
        writer_open = writer->open(path, limits) == srv::StorageError::none;
        require(writer_open, "Writer opens the migrated copy");
        make_adapter();
    }
    // A restart after an uncertain outcome: reopen on a complete copy (restart_store_copy.hpp).
    void restart() {
        adapter.reset();
        writer.reset();
        path = restart_store::copy(path);
        reopen();
    }
    template <class Body> srv::SqliteWorkResult unit(Body body) {
        return qt_test_support::run_work(
            *writer,
            [body](srv::SqliteWorkContext context) -> QVariant {
                const auto session = context.begin();
                body(session);
                session.commit();
                return 1;
            },
            timeout);
    }
    void seed(Slot slot, const Bytes &value) {
        const srv::CredentialKey &k = *key;
        const auto work = unit([&k, slot, value](const srv::SqliteWorkSession &s) {
            require(std::holds_alternative<srv::CredentialStaged>(
                        srv::CredentialRepository(s, k).stage_put(scope_of(slot), value)),
                    "Seed staged");
        });
        require(work.transaction == srv::TransactionOutcome::committed, "Seed committed");
    }
    Peek peek(Slot slot) {
        auto held = std::make_shared<std::optional<srv::CredentialLoadResult>>();
        const srv::CredentialKey &k = *key;
        const auto work = unit([&k, slot, held](const srv::SqliteWorkSession &s) {
            held->emplace(srv::CredentialRepository(s, k).load(scope_of(slot)));
        });
        require(held->has_value(), "Peek loaded");
        Peek out;
        out.kind = static_cast<int>((*held)->index());
        if (auto value = srv::finish_credential_load(std::move(*held), work))
            out.bytes = bytes_of(value->bytes());
        return out;
    }
    Table table() const {
        srv::SqliteReader reader;
        require(reader.open(path) == srv::StorageError::none, "Independent reader opens");
        const auto read = reader.read(
            {"SELECT scope,record FROM main.subathon_provider_credentials ORDER BY scope", {}});
        require(read.error == srv::StorageError::none, "Independent read");
        Table out;
        for (const auto &row : read.rows)
            out.emplace_back(row.at(0).toByteArray(), row.at(1).toByteArray());
        return out;
    }
    // Flips the last byte (inside the AEAD tag) of the only stored record, through SQL.
    void corrupt_only_record() {
        auto rows = table();
        require(rows.size() == 1, "Exactly one stored record to corrupt");
        auto record = rows.front().second;
        record[record.size() - 1] = static_cast<char>(record.back() ^ 0x01);
        const auto scope = rows.front().first;
        const auto work = unit([scope, record](const srv::SqliteWorkSession &s) {
            (void)s.execute({"UPDATE main.subathon_provider_credentials SET record=? WHERE scope=?",
                             {record, scope}});
        });
        require(work.transaction == srv::TransactionOutcome::committed, "Corruption committed");
    }
    StageOutcome stage(const std::vector<SlotGuard> &guards, const std::vector<SlotWrite> &writes,
                       std::optional<UnitAuthority> check = std::nullopt) {
        auto out = off_owner([&] { return adapter->stage(guards, writes, check); });
        require(out.has_value(), "stage returns");
        return std::move(*out);
    }
    LoadResult load(std::vector<Slot> wanted) {
        auto out = off_owner([&] { return adapter->load(wanted); });
        require(out.has_value(), "load returns");
        return std::move(*out);
    }

    QTemporaryDir dir;
    QString path;
    credential_test_support::KeyFixture keys;
    std::optional<srv::CredentialKey> key;
    std::unique_ptr<srv::SqliteWriter> writer;
    bool writer_open = false;
    FakeUnitAuthority authority;
    std::unique_ptr<SqliteGrantStore> adapter;

  private:
    void make_adapter() {
        adapter = std::make_unique<SqliteGrantStore>(*writer, *key, std::string(installation),
                                                     std::string(connector), authority);
    }
};

inline SlotGuard guard(Slot slot, const Bytes *bytes) {
    SlotGuard g;
    g.slot = slot;
    if (bytes)
        g.bytes = std::span<const unsigned char>(*bytes);
    return g;
}
inline SlotWrite put(Slot slot, const Bytes &bytes) { return {slot, bytes}; }
// The entry for `slot` when the result lists that slot exactly once (V1097-3), else nullptr.
inline const LoadedSlot *entry_of(const LoadResult &result, Slot slot) {
    const auto *got = std::get_if<std::vector<LoadedSlot>>(&result);
    if (!got || std::ranges::count(*got, slot, &LoadedSlot::slot) != 1)
        return nullptr;
    return &*std::ranges::find(*got, slot, &LoadedSlot::slot);
}
inline const SecretBytes *value_of(const LoadResult &result, Slot slot) {
    const auto *entry = entry_of(result, slot);
    return entry ? std::get_if<SecretBytes>(&entry->value) : nullptr;
}
inline bool loaded_as(const LoadResult &result, Slot slot, std::size_t index) {
    const auto *entry = entry_of(result, slot);
    return entry && entry->value.index() == index;
}
// The result lists exactly the requested slots, each once (V1097-3). `wanted` must name each
// slot once; a repeated slot never matches (V1097-5).
inline bool holds_exactly(const LoadResult &result, std::initializer_list<Slot> wanted) {
    const auto *got = std::get_if<std::vector<LoadedSlot>>(&result);
    return got && got->size() == wanted.size() && std::ranges::all_of(wanted, [&](Slot slot) {
               return std::ranges::count(wanted, slot) == 1 && entry_of(result, slot);
           });
}
} // namespace twitch_sql
