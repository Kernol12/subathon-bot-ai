// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDate>
#include <QJsonValue>
#include <QLocale>
#include <QTimeZone>

#include <optional>

// Moments of the server on the calendar of the owner, for the pages Time and Rules. They are
// defined in time_setup_model.cpp.
namespace subathon::desktop {

// A moment on the calendar of a zone, or nothing if that is not known.
struct LocalTime {
    QDate date;
    QString clock, offset;
};
std::optional<LocalTime> localTime(qint64 utc, const QTimeZone &zone);

// "15 March 2027, 20:00 (UTC+1)", in German with a point after the day. Empty without a moment.
QString inWords(const QJsonValue &utc, const QTimeZone &zone, const QLocale &locale);

// What the two inputs of a moment stand for, null if both are empty, or which of them, "timeDate"
// or "timeClock", is wrong and why.
struct EndEntry {
    QJsonValue utc;
    const char *field = nullptr, *why = nullptr;
};
EndEntry endEntry(const QString &date, const QString &clock, const QTimeZone &zone);

} // namespace subathon::desktop
