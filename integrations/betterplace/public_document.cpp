// SPDX-License-Identifier: GPL-3.0-or-later
#include "polling_private.hpp"

#include <QByteArrayView>
#include <QJsonValue>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <map>

namespace subathon::betterplace::detail {
namespace {
using Failure = PollFailure;
using Text = std::string_view;
using Integer = std::int64_t;

void require(bool condition, Failure reason = Failure::invalid_document) {
    if (!condition)
        throw reason;
}

bool digit(char c) { return '0' <= c && c <= '9'; }

// Keep number lexemes intact. A DOM that coerces 1e2 to 100 or merges duplicate
// members would erase information required to validate the selected fields.
struct Value {
    enum Kind { null, boolean, number, string, object, array } kind{null};
    Text token;
    std::string decoded;
    std::map<std::string, Value, std::less<>> fields;
    std::vector<Value> items;

    const Value &field(Text key) const {
        require(kind == object);
        static const Value missing;
        const auto it = fields.find(key);
        return it == fields.end() ? missing : it->second;
    }

    Integer integer() const {
        require(kind == number && digit(token.front()));
        Integer n{};
        const auto end = token.data() + token.size();
        const auto parsed = std::from_chars(token.data(), end, n);
        require(parsed.ec == std::errc{} && parsed.ptr == end);
        return n;
    }

    std::optional<Integer> optional_integer() const {
        if (kind == null)
            return {};
        return integer();
    }

    std::string id() const {
        const auto &key = field("id");
        require(key.integer() > 0);
        return std::string(key.token);
    }
};

class Document {
  public:
    explicit Document(Text body) : rest(body) {}

    Value read() {
        require(QByteArrayView(rest.data(), static_cast<qsizetype>(rest.size())).isValidUtf8());
        auto root = value(0);
        whitespace();
        require(rest.empty() && root.kind == Value::object);
        return root;
    }

  private:
    Text rest;
    unsigned remaining = 8192;

    void charge() {
        require(remaining != 0, Failure::resource_limit);
        --remaining;
    }
    char peek() const { return rest.empty() ? '\0' : rest.front(); }
    void whitespace() {
        while (peek() == ' ' || peek() == '\n' || peek() == '\r' || peek() == '\t')
            rest.remove_prefix(1);
    }
    bool take(char c) {
        if (peek() != c)
            return false;
        rest.remove_prefix(1);
        return true;
    }

    // Qt decodes just the delimited string, after checking JSON escapes and controls.
    std::string string() {
        const auto start = rest;
        require(take('"'));
        while (!take('"')) {
            require(static_cast<unsigned char>(peek()) >= 0x20);
            if (take('\\')) {
                require(Text{"\"\\/bfnrtu"}.find(peek()) != Text::npos);
                if (take('u')) {
                    require(rest.size() >= 4);
                    unsigned unit{};
                    const auto parsed = std::from_chars(rest.data(), rest.data() + 4, unit, 16);
                    require(parsed.ec == std::errc{} && parsed.ptr == rest.data() + 4);
                    rest.remove_prefix(4);
                    continue;
                }
            }
            rest.remove_prefix(1);
        }
        const auto length = static_cast<qsizetype>(start.size() - rest.size());
        const auto result = QJsonValue::fromJson(QByteArrayView(start.data(), length));
        const auto decoded = result.toString();
        require(result.isString() && decoded.isValidUtf16());
        return decoded.toStdString();
    }

    void digits() {
        require(digit(peek()));
        while (digit(peek()))
            rest.remove_prefix(1);
    }
    Text number() {
        const auto start = rest;
        take('-');
        if (!take('0'))
            digits();
        if (take('.'))
            digits();
        if (take('e') || take('E')) {
            if (!take('+'))
                take('-');
            digits();
        }
        return start.substr(0, start.size() - rest.size());
    }

    Value value(unsigned depth) {
        charge();
        whitespace();
        Value out;
        if (peek() == '{' || peek() == '[') {
            require(depth < 24, Failure::resource_limit);
            const bool object = peek() == '{';
            const char close = object ? '}' : ']';
            out.kind = object ? Value::object : Value::array;
            rest.remove_prefix(1);
            whitespace();
            if (!take(close)) {
                do {
                    if (object) {
                        charge();
                        whitespace();
                        auto key = string();
                        whitespace();
                        require(take(':'));
                        auto [field, inserted] = out.fields.try_emplace(std::move(key));
                        require(inserted);
                        field->second = value(depth + 1);
                    } else {
                        out.items.push_back(value(depth + 1));
                    }
                    whitespace();
                } while (take(','));
                require(take(close));
            }
        } else if (peek() == '"') {
            out.kind = Value::string;
            out.decoded = string();
        } else if (rest.starts_with("null")) {
            rest.remove_prefix(4);
        } else if (rest.starts_with("true") || rest.starts_with("false")) {
            out.kind = Value::boolean;
            rest.remove_prefix(peek() == 't' ? 4 : 5);
        } else {
            out.kind = Value::number;
            out.token = number();
        }
        return out;
    }
};

int decimal(Text text) {
    require(!text.empty() && text.size() <= 4 && std::ranges::all_of(text, digit));
    int result = 0;
    for (const char c : text)
        result = 10 * result + (c - '0');
    return result;
}

// Only a calendar instant with an explicit zone can supply a source timestamp.
Integer confirmed_at(Text text) {
    using namespace std::chrono;
    require(text.size() >= 20 && text[4] == '-' && text[7] == '-' && text[10] == 'T' &&
            text[13] == ':' && text[16] == ':');
    const int y = decimal(text.substr(0, 4));
    const auto date = year{y} / decimal(text.substr(5, 2)) / decimal(text.substr(8, 2));
    const int hour = decimal(text.substr(11, 2));
    const int minute = decimal(text.substr(14, 2));
    const int second = decimal(text.substr(17, 2));
    require(y > 0 && date.ok() && hour < 24 && minute < 60 && second < 60);
    text.remove_prefix(19);
    int fraction = 0;
    if (text.front() == '.') {
        text.remove_prefix(1);
        const auto count = text.find_first_not_of("0123456789");
        require(count >= 1 && count <= 3);
        fraction = decimal(text.substr(0, count)) * (count == 1 ? 100 : count == 2 ? 10 : 1);
        text.remove_prefix(count);
    }
    int offset = 0;
    if (text != "Z") {
        require((text.size() == 6 || text.size() == 5 || text.size() == 3) &&
                (text[0] == '+' || text[0] == '-') && (text.size() != 6 || text[3] == ':'));
        const int h = decimal(text.substr(1, 2));
        const int m = text.size() == 3 ? 0 : decimal(text.substr(text.size() - 2));
        require(h < 24 && m < 60);
        offset = (h * 60 + m) * (text[0] == '-' ? -1 : 1);
    }
    const auto utc = sys_days{date} + hours{hour} + minutes{minute - offset} + seconds{second} +
                     milliseconds{fraction};
    return utc.time_since_epoch().count();
}

PublicOpinion opinion(const Value &row, const PublicPollSelection &selection) {
    PublicOpinion result{row.id(), row.field("donated_amount_in_cents").optional_integer(), {}};
    auto &facts = result.observation.facts;
    facts.event_type = opinion_type;
    facts.schema_version = 1;
    const auto &time = row.field("confirmed_at");
    if (time.kind != Value::null) {
        require(time.kind == Value::string);
        facts.source_timestamp_utc_ms = confirmed_at(time.decoded);
    }
    const auto &author = row.field("author");
    if (author.kind != Value::null) {
        const auto &name = author.field("name");
        require(name.kind == Value::null || name.kind == Value::string);
        require(name.decoded.size() <= 256, Failure::resource_limit);
        if (!name.decoded.empty())
            facts.actor_display_name = name.decoded;
    }
    if (result.donated_amount_in_cents && selection.qualified_currency) {
        const auto cents = *result.donated_amount_in_cents;
        const auto amount = std::to_string(cents / 100) + "." + (cents % 100 < 10 ? "0" : "") +
                            std::to_string(cents % 100);
        facts.money = core::ReceiptMoney{amount, *selection.qualified_currency};
    }
    return result;
}

void check_order(OpinionRound &round, const PublicOpinion &row) {
    require(std::ranges::find(round.ids, row.opinion_id) == round.ids.end(),
            Failure::unproved_page);
    const auto time = row.observation.facts.source_timestamp_utc_ms;
    if (time) {
        if (round.last_known_utc_ms) {
            const auto &last = round.last_timed_id;
            const bool lower = row.opinion_id.size() < last.size() ||
                               (row.opinion_id.size() == last.size() && row.opinion_id < last);
            require(*time < *round.last_known_utc_ms ||
                        (*time == *round.last_known_utc_ms && lower),
                    Failure::unproved_page);
        }
        round.last_known_utc_ms = time;
        round.last_timed_id = row.opinion_id;
    }
    round.ids.push_back(row.opinion_id);
}

OpinionPage project_page(const Value &root, const PublicPollSelection &selection,
                         std::optional<Integer> utc, std::optional<OpinionRound> &round) {
    const auto &data = root.field("data");
    require(data.kind == Value::array);
    require(data.items.size() <= page_limit, Failure::resource_limit);
    const auto page = root.field("current_page").integer();
    const auto size = root.field("per_page").integer();
    const auto count = root.field("total_entries").integer();
    const auto pages = root.field("total_pages").integer();
    const auto offset = root.field("offset").integer();
    require(page == selection.page && size == selection.per_page, Failure::unproved_page);
    // The admitted page and size are at most 4 and 16. Avoid count + size - 1 overflow.
    require(offset == (page - 1) * size &&
                (count == 0 ? page == 1 && pages <= 1
                            : pages == 1 + (count - 1) / size && page <= pages) &&
                static_cast<Integer>(data.items.size()) == std::min(size, count - offset),
            Failure::unproved_page);

    OpinionRound next{page, size, count, pages, {}, {}, {}, selection};
    if (round) {
        require(round->page == page - 1 && round->ids.size() == static_cast<std::size_t>(offset) &&
                    round->per_page == size && round->total_entries == count &&
                    round->total_pages == pages,
                Failure::unproved_page);
        next = *round;
        next.page = page;
    } else {
        require(page == 1, Failure::unproved_page);
    }
    OpinionPage result{selection, utc, {}, RoundStatus::complete};
    for (const auto &item : data.items) {
        result.rows.push_back(opinion(item, selection));
        check_order(next, result.rows.back());
    }
    if (page < pages && page < static_cast<Integer>(round_limit)) {
        result.round = RoundStatus::more;
        round = std::move(next);
    } else {
        if (page < pages)
            result.round = RoundStatus::round_limit;
        round.reset();
    }
    return result;
}
} // namespace

PollResult project(const PublicPollSelection &selection, Text body, std::optional<Integer> utc,
                   std::optional<OpinionRound> &round) {
    try {
        const auto root = Document(body).read();
        if (selection.route == Route::opinions)
            return project_page(root, selection, utc, round);
        require(root.id() == selection.fundraiser_id);
        return DetailObservation{selection, utc,
                                 root.field("donated_amount_in_cents").optional_integer(),
                                 root.field("donations_count").optional_integer()};
    } catch (Failure reason) {
        if (reason == Failure::unproved_page)
            round.reset();
        return reason;
    }
}
} // namespace subathon::betterplace::detail
