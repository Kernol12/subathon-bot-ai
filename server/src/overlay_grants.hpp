// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <subathon/server/sqlite_writer.hpp>

#include <array>
#include <cstdint>
#include <string_view>
#include <variant>

namespace subathon::server::overlay {
enum class Projection : unsigned char { timer = 1, progress = 2 };
enum class Answer { permit, deny, unavailable };
using Bytes = std::array<unsigned char, 32>;
struct Presentation {
    Projection projection;
    Bytes digest;
};
using Prepared = std::variant<Presentation, Answer>;
using Reply = std::function<void(Answer)>;
// Borrowed for the duration of the call. An empty view means unavailable.
using Deliver = std::function<void(std::string_view)>;
using Clock = std::function<std::optional<std::int64_t>(SqliteWorkContext &)>;
using Submit = std::function<StorageError(SqliteWriter::Work, SqliteWriter::WorkCompletion)>;

struct Sources {
    Clock utc;
    std::function<bool(Bytes &)> random{};
    std::function<bool()> crypto_ready{};
};

// #1649: one overlay's link as the store has it (overlay-grants-v1 §4).
enum class State { none, active, revoked };
struct Link {
    State state = State::none;
    std::int64_t generation = 0;
    std::optional<std::int64_t> changed_utc_ms{};
};
// One account action (§5). `account` and `operation` are the raw reference bytes, `expected` the
// generation that the client saw. A written action raises it by one.
struct Action {
    Projection projection;
    std::string account, operation;
    std::int64_t expected = 0;
};
enum class Change { written, unchanged, conflict, unavailable };

// A decimal from "0" to the highest int64 without sign or leading zeros, otherwise nullopt.
std::optional<std::int64_t> decimal(std::string_view) noexcept;
// Writes the token of §2 with its terminating zero. The caller wipes `out`.
void write_token(const Bytes &raw, char (&out)[69]);

// #982 borrows only this port. Prepare synchronously, then check on the owner
// before observation and again after each yield. No permit survives a yield.
class Verifier {
  public:
    virtual ~Verifier() = default;
    virtual Prepared prepare(Projection, std::string_view) const = 0;
    virtual void check(Projection, const Presentation &, Reply) = 0;
};

// The composition keeps this installation binding alive through writer drain.
// One completion per request, synchronous unavailable on refused admission.
class Grants final : public Verifier {
  public:
    Grants(std::string, Submit, Sources);
    Prepared prepare(Projection, std::string_view) const override;
    void check(Projection, const Presentation &, Reply) override;
    void issue(Projection, Deliver);
    // #1649: inside the caller's writer unit, after its owner check. nullopt: damaged store. The
    // caller rolls back on Change::unavailable, commits otherwise and wipes the raw bytes.
    std::optional<Link> link(const SqliteWorkSession &, Projection) const;
    Change issue(SqliteWorkContext &, const SqliteWorkSession &, const Action &, Bytes &raw) const;
    Change revoke(SqliteWorkContext &, const SqliteWorkSession &, const Action &) const;

  private:
    // One account action: compares, writes the pair and leaves the outcome to the caller.
    Change act(SqliteWorkContext &, const SqliteWorkSession &, const Action &, Bytes *raw) const;
    std::string installation_;
    Submit submit_;
    Sources sources_;
};
} // namespace subathon::server::overlay
