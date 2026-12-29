// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007 §3 rows (RULES-008 #1026): raw reads of one chain's vN rows and the small writes
// the host makes outside a unit, on the caller's session. No decoding happens here; the host
// bounds and decodes documents (§4 Reads). Shared by the host and the testing seam.
#include <QByteArray>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <subathon/core/rule_chain.hpp>
#include <subathon/server/retained_exact_valuation.hpp>
#include <subathon/server/sqlite_writer.hpp>
#include <variant>
#include <vector>

namespace subathon::server::rule_chain_state::store {
namespace chain = core::rule_chain;

struct StoredRoot {
    std::string normalized_occurrence;
    std::string admission;
    chain::ChainProfile profile;
    std::string first_unit;
};
struct StoredEvent {
    chain::AdmittedEvent event;
    core::ReceiptId receipt;
    std::string unit;
};
struct StoredUnit {
    std::string unit;
    std::uint32_t sequence = 0;
    chain::UnitPurpose purpose = chain::UnitPurpose::event_pass;
    std::string anchor;
    core::ReceiptId receipt;
    std::string operation_scope;
    std::string operation_ref;
    std::optional<std::int64_t> pass_format; // The pass codec; read, never assumed (V1026b1-5).
    std::optional<QByteArray> pass_document;
    bool receipt_stored = false; // The row of `receipt` exists; no foreign key secures it.
};
struct StoredAttempt {
    std::string unit;
    chain::UnitPurpose purpose = chain::UnitPurpose::event_pass;
    std::string anchor;
    std::optional<core::ReceiptId> receipt;
};
struct StoredClosure {
    std::string unit;
    int kind = 0;
    std::optional<std::string> decision;
};
struct StoredEnd {
    int kind = 0;
    std::optional<std::string> decision;
};
struct StoredCancellation {
    std::string event;
    int kind = 0;
    std::optional<std::string> unit;
};
struct StoredOccurrence {
    std::string source_unit;
    std::string occurrence;
    std::uint32_t ordinal = 0;
    std::string parent;
    std::string unit;
    int disposition = 0;
    std::optional<std::string> event;
    std::optional<std::string> capture;
};
struct StoredCutoff {
    std::string last_event;
    int reason = 0;
    std::string unit;
};
struct StoredCapture {
    std::string configuration_ref;
    QByteArray document;
};
// The plan of the first credit: its exact value and the cells that repeat a part of it (#1971).
struct StoredCredit {
    RetainedExactValuationDocument value;
    core::ReceiptMoney money;
    std::string resolution;
    std::string snapshot; // The key of the snapshot row, not the name inside its document. Empty
                          // for a rate entered by hand (#1967), which has no such row.
};
// #1957: the plan of a root in the file currency with frozen comparison rates: its money, the key
// that it names and the whole context under that key.
struct StoredComparison {
    core::ReceiptMoney money;
    std::string key;
    std::string document;
};

// Every row of one chain (installation_ref, root_ref), each table in key order.
struct StoredChain {
    chain::ChainKey key;
    std::optional<StoredRoot> root;
    std::vector<StoredEvent> events; // Ordinal order.
    std::vector<StoredUnit> units;   // Sequence order.
    std::vector<StoredAttempt> attempts;
    std::vector<StoredClosure> closures;
    std::vector<StoredEnd> ends;
    std::vector<StoredCancellation> cancellations;
    std::vector<StoredOccurrence> occurrences;
    std::optional<StoredCutoff> cutoff;
    std::map<std::string, StoredCapture> captures;    // By capture_ref.
    std::map<std::string, QByteArray> configurations; // By configuration_ref, as referenced.
    // #1962, #1967: only for a root in RCC2 or RCC3.
    std::optional<std::variant<StoredCredit, StoredComparison>> credit;
};

[[nodiscard]] QByteArray bytes(const std::string &value);
[[nodiscard]] std::string text(const QVariant &cell);

// Throws std::runtime_error on a cell that does not decode (a malformed stored row).
// With `attempts` false the rows of attempts and closures, whose number has no bound, stay out.
// With `credit` false `credit` stays out, for a read that does not select the chain.
[[nodiscard]] StoredChain read_chain(const SqliteWorkSession &, const chain::ChainKey &,
                                     bool attempts = true, bool credit = true);
// Root refs of the installation's chains: a roots row, or an attempt without one.
[[nodiscard]] std::vector<std::string> chain_roots(const SqliteWorkSession &,
                                                   const std::string &installation);
// The refs with a roots row that a listing has to read in full (#1622), in the same order, from one
// statement that decodes nothing. It leaves out only a chain whose rows prove that it is terminal
// (§6 step 3): an operator's End, or no open work, no gap, no contradiction and no missing row that
// a foreign key does not already secure. `uncertified` is MilestonePort::uncertified_roots():
// those roots stay in the list unless they ended. Without that answer every stored root is listed.
[[nodiscard]] std::vector<std::string>
unfinished_roots(const SqliteWorkSession &, const std::string &installation,
                 const std::optional<std::vector<std::string>> &uncertified);
// The refs of attempts without a roots row, in the same order, without the first units of reviewed
// contributions (phase 3), whose history the host does not list (#1611). At most two statements.
// Only a root proven to be one is left out.
[[nodiscard]] std::vector<std::string> first_units(const SqliteWorkSession &,
                                                   const std::string &installation);
// The root bound to a normalized occurrence, if any (§3 _roots UNIQUE).
[[nodiscard]] std::optional<std::string>
root_for_occurrence(const SqliteWorkSession &, const std::string &installation,
                    const std::string &normalized_occurrence);
// An original application operation exists for the receipt (§6 VerifiedNew, C6).
[[nodiscard]] bool receipt_has_operation(const SqliteWorkSession &, core::ReceiptId);
// A first-unit attempt for the receipt that has neither a unit nor a closure row (C24).
[[nodiscard]] bool receipt_has_open_attempt(const SqliteWorkSession &,
                                            const std::string &installation, core::ReceiptId);
[[nodiscard]] std::uint32_t attempt_count(const SqliteWorkSession &, const chain::ChainKey &);
[[nodiscard]] std::uint32_t unit_count(const SqliteWorkSession &, const chain::ChainKey &);
[[nodiscard]] std::uint32_t closure_count(const SqliteWorkSession &, const chain::ChainKey &);
// Restore markers without a clearance (§6 step 2).
[[nodiscard]] bool uncleared_marker(const SqliteWorkSession &);

void insert_attempt(const SqliteWorkSession &, const chain::ChainKey &, const std::string &unit,
                    chain::UnitPurpose, const std::string &anchor,
                    std::optional<core::ReceiptId> receipt,
                    const std::optional<std::string> &normalized_occurrence);
void insert_closure(const SqliteWorkSession &, const chain::ChainKey &, const std::string &unit,
                    int kind, const std::optional<std::string> &decision);

} // namespace subathon::server::rule_chain_state::store
