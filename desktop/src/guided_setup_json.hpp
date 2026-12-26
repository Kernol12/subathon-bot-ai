// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/negotiate_client.hpp"

#include <QLocale>
#include <QVariantMap>
#include <memory>

namespace subathon::desktop::guided {

struct Status {
    QVariantMap fields;
    qint64 initial;
    std::optional<qint64> maximum;
    QStringList blockers;
    bool started;
    QVariantMap display(const QLocale &locale) const;
};

struct Trial {
    QString reason;
    QString bits, matched;
    qint64 change{}, after{}, score{};
    bool limited{};
    QVariantMap display(const QLocale &locale) const;
};

// H:MM:SS, with milliseconds where there are some; a change has its sign.
QString duration(qint64 value, const QLocale &locale, bool delta = false);
bool validBits(const QString &bits);
std::unique_ptr<Status> status(const HttpReply &reply);
std::unique_ptr<Trial> trial(const HttpReply &reply, const QString &bits);
bool failure(const HttpReply &reply, int status, const QString &code);

} // namespace subathon::desktop::guided
