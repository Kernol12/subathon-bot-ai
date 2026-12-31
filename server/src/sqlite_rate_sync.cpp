// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_rate_sync.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_rate_override_codec.hpp"
#include <QDate>
#include <QRegularExpression>
#include <algorithm>
#include <concepts>
#include <tuple>

namespace subathon::server::rate_sync {
namespace {
using rate_sql::blob;
constexpr std::string_view magic = "RFS1";
constexpr auto one_row = "FROM main.subathon_rate_sync_state WHERE installation_ref=?";

void need(bool ok, Refusal refusal = Refusal::invalid) {
    if (!ok)
        throw refusal;
}

// §3, the field order once for both directions. `Io` is Writer or Reader below. Only the Reader
// changes the state, the Writer takes it as const.
template <class T, class U>
concept As = std::same_as<std::remove_const_t<T>, U>;
template <class T>
concept Scalar = std::integral<T> || std::is_enum_v<T>;
// An enum, a flag and a family tag take one byte on every platform.
template <Scalar T> constexpr int width = std::is_enum_v<T> || As<T, bool> ? 1 : sizeof(T);

bool engage(auto &value, bool set) {
    if constexpr (requires { value.emplace(); })
        if (set)
            value.emplace();
    return set;
}
template <class T> void field(auto &io, T &value) {
    if constexpr (As<T, Ref>)
        io.text(value, 256);
    else if constexpr (requires { value.has_value(); }) {
        bool set = value.has_value();
        io.put(set);
        if (engage(value, set))
            field(io, *value);
    } else if constexpr (requires { io.put(value); })
        io.put(value);
    else
        layout(io, value);
}
void fields(auto &io, auto &...values) { (field(io, values), ...); }
void list(auto &io, auto &values, std::size_t most) {
    io.size(values, most);
    for (auto &value : values)
        field(io, value);
}
void work(auto &io, auto &value) { io.text(value, 248); }

void layout(auto &, As<std::monostate> auto &) {}
void layout(auto &io, As<Tick> auto &v) { fields(io, v.epoch, v.ms); }
void layout(auto &io, As<Clock> auto &v) { fields(io, v.utc, v.tick); }
void layout(auto &io, As<Delay> auto &v) { fields(io, v.ms, v.start); }
void layout(auto &io, As<Job> auto &v) {
    fields(io, v.generation, v.configuration, v.list, v.past_day);
    io.size(v.quotes, 255);
    for (auto &code : v.quotes)
        io.code(code);
    fields(io, v.origin, v.reason);
}
void layout(auto &io, As<OpenJob> auto &v) { fields(io, v.job, v.attempt, v.expected_head); }
void layout(auto &io, As<Failure> auto &v) { fields(io, v.attempt, v.at, v.kind); }
void layout(auto &io, As<Waits> auto &v) {
    std::uint8_t mask = v.relative.has_value() | v.absolute_utc.has_value() << 1 |
                        v.unreadable.has_value() << 2 | v.embargo.has_value() << 3 |
                        v.unresolved_date.has_value() << 4;
    io.put(mask);
    need(mask < 32);
    const auto wait = [&](int bit, auto &value) {
        if (engage(value, mask >> bit & 1))
            fields(io, value->attempt, value->value);
    };
    wait(0, v.relative), wait(1, v.absolute_utc), wait(2, v.unreadable), wait(3, v.embargo),
        wait(4, v.unresolved_date);
}
void layout(auto &io, As<Success> auto &v) {
    work(io, v.work);
    fields(io, v.attempt, v.at, v.observation, v.head, v.decision);
}
void layout(auto &io, As<Rebase> auto &v) {
    work(io, v.work);
    fields(io, v.open, v.at);
    list(io, v.observations, 16);
}
void layout(auto &io, As<Decision> auto &v) {
    bool publication = v.result.index() == 1;
    io.put(publication);
    if constexpr (requires { v.result = Publication{}; })
        if (publication)
            v.result = Publication{};
    std::visit([&](auto &result) { io.put(result); }, v.result);
    fields(io, v.reason, v.attempt, v.eligible_utc);
}
void layout(auto &io, As<LastWork> auto &v) {
    work(io, v.work);
    field(io, v.prior);
    io.text(v.command, 16384);
    field(io, v.decision);
}
void layout(auto &io, As<LastIntent> auto &v) {
    fields(io, v.producer, v.key, v.expected);
    io.text(v.command, 8192);
    field(io, v.decision);
}
void layout(auto &io, As<State> auto &v) {
    fields(io, v.source, v.list, v.generation, v.configuration, v.interval, v.fetch_threshold,
           v.publication_threshold, v.anchor, v.next, v.activation, v.unanchored, v.revision,
           v.issued, v.uncertain, v.sent);
    list(io, v.pending, 2);
    list(io, v.open, 2);
    fields(io, v.last_failure, v.status, v.status_reason, v.retry_step, v.retry, v.waits, v.history,
           v.success, v.rebase, v.last_work, v.last_intent);
}

// The last enumerator of each list, found by its type.
constexpr std::tuple last{Source::frankfurter_ecb_eur, Origin::recovery,
                          Reason::transient,           Disposition::conflict,
                          Publication::indeterminate,  History::succeeded,
                          Status::unchanged,           FailureKind::invalid_proposal};
// A bound throws `limit` before its value is copied. Any other fault only clears `valid`, so that
// every bound comes before the other rules. check() proves the rules that join fields.
struct Writer {
    QByteArray out;
    bool valid = true;
    template <Scalar T> void put(const T &value) {
        if constexpr (std::is_enum_v<T>)
            valid &= value >= T{} && value <= std::get<T>(last);
        for (int shift = 8 * width<T>; shift > 0;)
            out += static_cast<char>(static_cast<std::uint64_t>(value) >> (shift -= 8));
    }
    void put(const Day &value) {
        const QDate date(int(value.year()), int(unsigned(value.month())),
                         int(unsigned(value.day())));
        valid &= date.isValid() && date.year() >= 1 && date.year() <= 9999;
        out += date.toString(Qt::ISODate).toLatin1();
    }
    void code(const std::string &value) {
        valid &= value.size() == 3 && value != "EUR" &&
                 std::ranges::all_of(value, [](char c) { return c >= 'A' && c <= 'Z'; });
        out += blob(std::string_view(value).substr(0, 3));
    }
    void text(const std::string &value, std::size_t most) {
        size(value, most);
        valid &= !value.empty();
        out += blob(value);
    }
    void size(const auto &values, std::size_t most) {
        need(values.size() <= most, Refusal::limit);
        put(std::uint32_t(values.size()));
    }
};
// Reads the layout only. The result has to encode to the same bytes again, which proves the rest.
struct Reader {
    std::string_view rest;
    std::string_view take(std::size_t size) {
        need(size <= rest.size());
        const auto bytes = rest.substr(0, size);
        rest.remove_prefix(size);
        return bytes;
    }
    template <Scalar T> void put(T &value) {
        std::uint64_t read = 0;
        for (const unsigned char byte : take(width<T>))
            read = read << 8 | byte;
        need(!std::same_as<T, bool> || read < 2);
        value = static_cast<T>(read);
    }
    void put(Day &value) {
        const auto date = QDate::fromString(QString::fromLatin1(blob(take(10))), Qt::ISODate);
        need(date.isValid());
        value = std::chrono::year(date.year()) / date.month() / date.day();
    }
    void code(std::string &value) { value = take(3); }
    void text(std::string &value, std::size_t most) {
        size(value, most);
        value = take(value.size());
    }
    void size(auto &values, std::size_t most) {
        std::uint32_t count = 0;
        put(count);
        need(count <= most);
        values.resize(count);
    }
};

void each_job(const State &s, auto visit) {
    std::ranges::for_each(s.pending, visit);
    std::ranges::for_each(s.open, visit, &OpenJob::job);
    if (s.rebase)
        visit(s.rebase->open.job);
}
// Which reason and attempt each result has, in the order of its list.
bool can_save(const Decision &d) {
    enum Form { never, any, reason, attempt };
    constexpr Form dispositions[]{any, attempt, never, any, reason, reason, never};
    constexpr Form publications[]{never,  never,  attempt, attempt, attempt, reason,
                                  reason, reason, reason,  reason,  never,   never};
    const auto *disposition = std::get_if<Disposition>(&d.result);
    const auto form = disposition ? dispositions[int(*disposition)]
                                  : publications[int(std::get<Publication>(d.result))];
    const bool reasoned = d.reason != Reason::none;
    return form == any || (form == reason && reasoned) ||
           (form == attempt && !reasoned && d.attempt);
}

// §3, bit 4: the form that frankfurter_rates.cpp leaves unresolved without a time of receipt. The
// day has to exist in 20YY. The schedule finds the century and only then compares the weekday.
bool short_year_date(const std::string &text) {
    static const QRegularExpression form(
        "\\A(?:Sun|Mon|Tues|Wednes|Thurs|Fri|Satur)day, "
        "(\\d\\d)-(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)-(\\d\\d) "
        "(?:(?:[01]\\d|2[0-3]):[0-5]\\d:[0-5]\\d|23:59:60) GMT\\z");
    const auto match = form.match(QString::fromLatin1(text));
    const auto month =
        QStringLiteral("JanFebMarAprMayJunJulAugSepOctNovDec").indexOf(match.captured(2));
    return match.hasMatch() && QDate::isValid(2000 + match.captured(3).toInt(), int(month) / 3 + 1,
                                              match.captured(1).toInt());
}

// §4, the rules that join fields. The Writer has accepted each value.
void check(const State &s) {
    const auto attempt = [&s](std::optional<Number> n) { need(!n || (*n > 0 && *n <= s.issued)); };
    const auto attempts = [&](const auto &...items) {
        (attempt(items ? std::optional(items->attempt) : std::nullopt), ...);
    };
    // One list is in this order. An absent day comes first: the latest rates precede a past day.
    const auto key = [](const Job &j) {
        return std::tie(j.generation, j.configuration, j.list, j.past_day, j.quotes);
    };
    const auto lasts = [](const auto &delay) { return !delay || delay->ms >= 0; };
    const auto &waits = s.waits;

    need(s.generation > 0 && s.configuration > 0 && s.revision > 0 && s.interval > 0);
    need(s.fetch_threshold >= 0 && s.publication_threshold >= 0 && lasts(s.unanchored) &&
         lasts(s.retry));
    need(!waits.relative || waits.relative->value.ms >= 0);
    need(!waits.unreadable || waits.unreadable->value.ms >= 3'600'000); // One attempt per hour.

    need(s.anchor.has_value() == s.next.has_value());
    // The unsigned difference is exact even where a signed one would overflow.
    need(!s.anchor || (*s.next > *s.anchor && !s.unanchored &&
                       (Number(*s.next) - Number(*s.anchor)) % Number(s.interval) == 0));

    need(s.uncertain <= s.issued && s.sent <= s.issued - s.uncertain &&
         s.open.size() <= s.uncertain);
    need(s.pending.size() < 2 || key(s.pending[0]) < key(s.pending[1]));
    need(s.open.size() < 2 ||
         (key(s.open[0].job) < key(s.open[1].job) && s.open[0].attempt != s.open[1].attempt));
    each_job(s, [&s](const Job &j) {
        need(j.generation > 0 && j.generation <= s.generation && j.configuration > 0 &&
             j.configuration <= s.configuration && !j.quotes.empty());
        need(std::ranges::adjacent_find(j.quotes, std::greater_equal{}) == j.quotes.end());
    });

    std::ranges::for_each(s.open, attempt, &OpenJob::attempt);
    attempts(s.last_failure, s.success, s.rebase ? &s.rebase->open : nullptr, waits.relative,
             waits.absolute_utc, waits.unreadable, waits.embargo, waits.unresolved_date,
             &s.last_work.decision, s.last_intent ? &s.last_intent->decision : nullptr);
    need(!s.rebase || !s.rebase->observations.empty());
    need(!waits.unresolved_date || short_year_date(waits.unresolved_date->value));

    const auto is = [&s](auto... any) { return ((s.status == any) || ...); };
    need((s.history == History::succeeded) == s.success.has_value());
    need(s.success || !is(Status::changed, Status::unchanged));
    need(s.last_failure || !is(Status::failed));
    need(s.rebase || !is(Status::stale));
    need(!s.open.empty() || !is(Status::open));
    need(is(Status::failed, Status::held) == (s.status_reason != Reason::none));
    need(s.retry_step <= 4 && (!s.retry || s.retry_step > 0));

    need(s.last_work.prior == s.revision - 1 && can_save(s.last_work.decision));
    need(!s.last_intent ||
         (s.last_intent->expected < s.revision && can_save(s.last_intent->decision)));
}

// The lists come last, so that a broken state never looks like one of a newer currency list.
QByteArray encode(const State &state, std::span<const Day> lists) {
    Writer writer{blob(magic)};
    layout(writer, state);
    need(writer.valid);
    check(state);
    const auto known = [lists](const auto &item) {
        need(std::ranges::find(lists, item.list) != lists.end(), Refusal::unsupported);
    };
    known(state);
    each_job(state, known);
    return writer.out;
}
State decode(const QByteArray &bytes, std::span<const Day> lists) try {
    const auto text = rate_sql::view(bytes);
    if (!text.starts_with(magic))
        throw text.starts_with("RFS") && text.size() > 3 && text[3] > '1' && text[3] <= '9'
            ? Refusal::unsupported
            : Refusal::corrupt;
    State state;
    Reader reader{text.substr(magic.size())};
    layout(reader, state);
    need(reader.rest.empty() && encode(state, lists) == bytes);
    return state;
} catch (Refusal refusal) {
    throw refusal == Refusal::unsupported ? refusal : Refusal::corrupt;
}

// A change is proved whole before the store is asked.
QByteArray proved(const QByteArray &installation, std::span<const Day> lists, Number expected,
                  const State &proposed) {
    need(installation.size() <= 4096 && expected != UINT64_MAX, Refusal::limit);
    auto bytes = encode(proposed, lists);
    need(proposed.last_work.prior == expected);
    return bytes;
}

using Stored = std::pair<QByteArray, State>;
// The size comes first, so that a missing row, a damaged row and too little remaining capacity
// stay different answers.
std::optional<Stored> read(const SqliteWorkSession &session, const QByteArray &installation,
                           std::span<const Day> lists) {
    need(installation.size() <= 4096, Refusal::limit);
    need(!installation.isEmpty());
    need((detail::CatalogWriterAccess::verified_release(session) ||
          detail::CatalogWriterAccess::verified_v34(session) ||
          detail::CatalogWriterAccess::verified_v35(session) ||
          detail::CatalogWriterAccess::verified_v36(session) ||
          detail::CatalogWriterAccess::verified_v37(session) ||
          detail::CatalogWriterAccess::verified_v38(session)) &&
             session.execute({"SELECT 1 FROM main.subathon_account_installation WHERE "
                              "singleton=1 AND installation_ref=?",
                              {installation}})
                     .size() == 1,
         Refusal::unavailable);
    const auto size = session.execute(
        {QString("SELECT CASE WHEN typeof(document)='blob' AND length(document) BETWEEN 1 AND "
                 "65536 THEN length(document) ELSE 0 END ") +
             one_row,
         {installation}});
    if (size.empty())
        return {};
    const auto length = size.front().front().toLongLong();
    need(size.size() == 1 && length > 0, Refusal::corrupt);
    session.preflight_result(1, 8 + length);
    const auto rows = session.execute({QString("SELECT document ") + one_row, {installation}});
    need(rows.size() == 1, Refusal::corrupt);
    const auto bytes = rows.front().front().toByteArray();
    return Stored{bytes, decode(bytes, lists)};
}
} // namespace

std::variant<Missing, State, Refusal> read_state(const SqliteWorkSession &session,
                                                 const QByteArray &installation,
                                                 std::span<const Day> lists) try {
    if (auto stored = read(session, installation, lists))
        return std::move(stored->second);
    return Missing{};
} catch (Refusal refusal) {
    return refusal;
}

std::variant<Saved, Refusal> save_state(const SqliteWorkSession &session,
                                        const QByteArray &installation, std::span<const Day> lists,
                                        Number expected, const State &proposed) try {
    const auto bytes = proved(installation, lists, expected, proposed);
    const auto stored = read(session, installation, lists);
    if (stored && stored->first == bytes)
        return Saved::identical;
    need(expected == (stored ? stored->second.revision : 0), Refusal::conflict);
    const auto &work = proposed.last_work.work;
    const auto reused = [&work](const auto &kept) { return kept && kept->work == work; };
    need(!stored || !(reused(&stored->second.last_work) || reused(stored->second.success) ||
                      reused(stored->second.rebase)),
         Refusal::conflict);
    // Inserts the first row or replaces exactly the bytes that were read.
    (void)session.execute(
        {"INSERT INTO main.subathon_rate_sync_state(installation_ref,document) VALUES(?,?) "
         "ON CONFLICT(installation_ref) DO UPDATE SET document=excluded.document WHERE document=?",
         {installation, bytes, stored ? stored->first : QByteArray()}});
    if (session.execute({"SELECT changes()", {}}).front().front().toLongLong() != 1)
        detail::CatalogWriterAccess::refuse_closure(session);
    return Saved::staged;
} catch (Refusal refusal) {
    return refusal;
}

std::variant<Resolved, Refusal> resolve_save(const SqliteWorkSession &session,
                                             const QByteArray &installation,
                                             std::span<const Day> lists,
                                             const std::optional<State> &prior,
                                             const State &proposed) try {
    const auto after = proved(installation, lists, prior ? prior->revision : 0, proposed);
    const auto before = prior ? std::optional(encode(*prior, lists)) : std::nullopt;
    const auto stored = read(session, installation, lists);
    if (stored && stored->first == after)
        return Resolved::applied;
    need(stored ? before == stored->first : !before, Refusal::conflict);
    return Resolved::unapplied;
} catch (Refusal refusal) {
    return refusal;
}
} // namespace subathon::server::rate_sync
