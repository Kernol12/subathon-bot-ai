// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "local_moment.hpp"
#include <QJsonObject>
#include <QTimeZone>
#include <QVariantList>
#include <optional>

// What the pages of held and of credited support share, defined in review_model.cpp. A line is as
// in ReviewModel::rows. No lines: a value is not as the contract says.
namespace subathon::desktop {
std::optional<quint64> number(const QJsonValue &value);      // a canonical decimal string
std::optional<qint64> signedNumber(const QJsonValue &value); // the same with a sign
bool isAmount(const QString &text);                          // of money, as it was received
bool matches(const QString &text, const char *form);         // as a whole
QVariant line(const QString &caption, const QString &word, const QString &text = {});
// The kind, the amount, the name and the arrival of one contribution.
QVariantList linesOfSupport(const QJsonObject &row, const QTimeZone &zone);
QVariantList linesOfTotals(const QJsonObject &totals);
bool isFraction(const QJsonObject &fraction, int digits); // with two positive parts
QString decimalOf(const QJsonObject &fraction);
QString failureOf(const struct HttpReply &reply);
QString newOperation(); // the ID of one more command
} // namespace subathon::desktop
