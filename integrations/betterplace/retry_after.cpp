// SPDX-License-Identifier: GPL-3.0-or-later
#include "polling_private.hpp"

#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>
#include <charconv>
#include <limits>

namespace subathon::betterplace::detail {
namespace {
using Integer = std::int64_t;
constexpr Integer maximum = std::numeric_limits<Integer>::max();
constexpr RetryAfter unresolved{{}, true};

// HTTP-date accepts IMF-fixdate and the two obsolete forms. Never consult the
// machine clock, time zone or current locale when qualifying a provider wait.
RetryAfter date_wait(std::string_view field, std::optional<Integer> receipt) {
    static const QRegularExpression imf(QStringLiteral(
        R"(\A([A-Za-z]{3}), ([0-9]{2}) ([A-Za-z]{3}) ([0-9]{4}) ([0-9]{2}):([0-9]{2}):([0-9]{2}) GMT\z)"));
    static const QRegularExpression rfc850(QStringLiteral(
        R"(\A([A-Za-z]+), ([0-9]{2})-([A-Za-z]{3})-([0-9]{2}) ([0-9]{2}):([0-9]{2}):([0-9]{2}) GMT\z)"));
    static const QRegularExpression asctime(QStringLiteral(
        R"(\A([A-Za-z]{3}) ([A-Za-z]{3}) ([ 0-9][0-9]) ([0-9]{2}):([0-9]{2}):([0-9]{2}) ([0-9]{4})\z)"));
    if (field.size() > 33)
        return {};
    const auto text = QString::fromLatin1(field.data(), static_cast<qsizetype>(field.size()));
    auto match = imf.match(text);
    bool short_year = false;
    bool year_last = false;
    if (!match.hasMatch()) {
        match = rfc850.match(text);
        short_year = match.hasMatch();
        if (!short_year) {
            match = asctime.match(text);
            if (!match.hasMatch())
                return {};
            year_last = true;
        }
    }
    const auto locale = QLocale::c();
    const auto weekday_format = short_year ? QLocale::LongFormat : QLocale::ShortFormat;
    int weekday = 1, month = 1;
    while (weekday <= 7 && locale.dayName(weekday, weekday_format) != match.capturedView(1))
        ++weekday;
    while (month <= 12 &&
           locale.monthName(month, QLocale::ShortFormat) != match.capturedView(year_last ? 2 : 3))
        ++month;
    const int day = match.capturedView(year_last ? 3 : 2).toInt();
    int year = match.capturedView(year_last ? 7 : 4).toInt();
    const int time_index = year_last ? 4 : 5;
    const int hour = match.capturedView(time_index).toInt();
    const int minute = match.capturedView(time_index + 1).toInt();
    const int second = match.capturedView(time_index + 2).toInt();
    const bool leap = hour == 23 && minute == 59 && second == 60;
    const QTime time(hour, minute, second);
    if (weekday > 7 || (!leap && !time.isValid()) ||
        !QDate::isValid(short_year ? 2000 + year : year, month, day))
        return {};
    if (short_year) {
        if (!receipt)
            return unresolved;
        const auto pivot = QDateTime::fromMSecsSinceEpoch(*receipt, QTimeZone::UTC).addYears(50);
        if (!pivot.isValid() || pivot.date().year() < 1 || pivot.date().year() > 10049)
            return unresolved;
        year += (pivot.date().year() / 100) * 100;
        const QDate candidate(year, month, day);
        // A leap second follows every representable time on the pivot day.
        if (candidate > pivot.date() ||
            (candidate == pivot.date() && (leap || time > pivot.time())))
            year -= 100;
    }
    const QDate date(year, month, day);
    if (!date.isValid() || date.dayOfWeek() != weekday)
        return {};
    if (!receipt)
        return unresolved;
    if (leap) {
        // UTC midnight proves the preceding leap second has elapsed. Earlier
        // receipts cannot establish its delay on a millisecond clock.
        const auto received = QDateTime::fromMSecsSinceEpoch(*receipt, QTimeZone::UTC);
        return received.isValid() && received.date() > date ? RetryAfter{0} : unresolved;
    }
    const Integer target = QDateTime(date, time, QTimeZone::UTC).toMSecsSinceEpoch();
    if (target <= *receipt)
        return {0};
    if (*receipt < 0 && target > maximum + *receipt)
        return unresolved;
    return {target - *receipt};
}
} // namespace

RetryAfter retry_after(const PublicFrame &frame, std::optional<Integer> receipt) {
    std::optional<std::string_view> field;
    for (const auto &[name, value] : frame.headers) {
        if (QByteArrayView(name.data(), static_cast<qsizetype>(name.size()))
                .compare("Retry-After", Qt::CaseInsensitive) != 0)
            continue;
        if (field)
            return {};
        field = value;
    }
    if (!field)
        return {};
    const auto first = field->find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return {};
    const auto text = field->substr(first, field->find_last_not_of(" \t") - first + 1);
    if (!std::ranges::all_of(text, [](char ch) { return ch >= '0' && ch <= '9'; }))
        return date_wait(text, receipt);
    Integer seconds{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), seconds);
    if (parsed.ec != std::errc{} || seconds > maximum / 1000)
        return unresolved;
    return {seconds * 1000};
}
} // namespace subathon::betterplace::detail
