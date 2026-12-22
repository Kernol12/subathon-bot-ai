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
    Grants(std::string, Submit, Sources) {}
    Prepared prepare(Projection, std::string_view) const override { return Answer::unavailable; }
    void check(Projection, const Presentation &, Reply reply) override {
        reply(Answer::unavailable);
    }
    void issue(Projection, Deliver deliver) { deliver({}); }
};
} // namespace subathon::server::overlay
