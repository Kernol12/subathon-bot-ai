// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "assembly_fixture.hpp"
#include "program/milestone_read.hpp"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace progress_test {
using namespace assembly;
using namespace subathon::server;
namespace ms = subathon::server::program::milestone;

inline QJsonDocument example(const QString &name) {
    QFile file(QStringLiteral(MILESTONE_EXAMPLES "/milestone-progress-") + name + ".json");
    require(file.open(QIODevice::ReadOnly), "open package example");
    auto doc = QJsonDocument::fromJson(file.readAll());
    require(doc.isObject() && doc.object().size() == 7, "complete example");
    return doc;
}

// P §6: t, a and b, then generated increasing targets for the boundary rows.
// Keep the sample's timer rule and replace only the milestone track.
inline QByteArray configuration(int count = 2) {
    QFile sample(API_009A_SAMPLE);
    require(sample.open(QIODevice::ReadOnly), "sample");
    auto root = QJsonDocument::fromJson(sample.readAll()).object();
    QJsonArray targets;
    for (int i = 1; i <= count; ++i) {
        const auto id = i == 1 ? QString("a") : i == 2 ? QString("b") : QString::number(i);
        targets.append(
            QJsonObject{{"milestone_ref", id}, {"target_points", QString::number(i * 1000)}});
    }
    root["milestones"] = QJsonObject{{"track_ref", "t"}, {"targets", targets}};
    return QJsonDocument(root).toJson();
}

// #1793. `bytes` as revision 3 with these names for the targets of so many points.
inline QByteArray named(QByteArray bytes,
                        const std::vector<std::pair<QByteArray, QString>> &targets) {
    const auto edit = [&](const QByteArray &from, const QByteArray &to) {
        require(bytes.count(from) == 1, "one place to change");
        bytes.replace(from, to);
    };
    edit("\"revision\": 2", "\"revision\": 3");
    for (const auto &[points, name] : targets) {
        const auto target = "\"target_points\": \"" + points + '"';
        edit(target, target + ", \"name\": \"" + name.toUtf8() + '"');
    }
    return bytes;
}
inline bool decodes(const QByteArray &bytes) {
    return std::holds_alternative<ServerFileConfiguration>(decode_server_file(bytes));
}
// The two bodies of #1793 for a progress body: these names, "" for null, and no times.
inline std::string detailsOf(const QJsonDocument &progress, const QStringList &names) {
    auto body = progress.object();
    QJsonArray targets;
    for (const auto &value : body["milestones"].toArray()) {
        auto target = value.toObject();
        const auto name = names.value(targets.size());
        target["name"] = name.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(name);
        target["reached_utc_ms"] = QJsonValue::Null;
        targets.append(target);
    }
    body["milestones"] = targets;
    return QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
}
inline std::string labelOf(const QJsonDocument &progress, const QString &next) {
    auto body = progress.object();
    body["next_name"] = next.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(next);
    return QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
}
// The example before the first milestone, right after the Start.
inline QJsonDocument started() {
    auto zero = example("before-first").object();
    zero["score_micro_points"] = "0";
    zero["remaining_micro_points"] = "1000000000";
    return QJsonDocument(zero);
}

inline ServerFileConfiguration settings(int count = 2) {
    auto resolution = decode_server_file(configuration(count));
    require(std::holds_alternative<ServerFileConfiguration>(resolution), "valid track");
    return std::get<ServerFileConfiguration>(std::move(resolution));
}

inline ApplicationStateSnapshot snapshotOf(const ServerFileConfiguration &file,
                                           std::int64_t score) {
    ApplicationStateSnapshot head{};
    head.token = "head";
    head.configuration_ref = file.configuration_ref;
    head.balances = {{ApplicationBalanceKind::score, "t", score}};
    return head;
}

inline const std::vector<api_negotiation::Header> headers{{"Cache-Control", "no-store"},
                                                          {"Content-Type", "application/json"},
                                                          {"X-Content-Type-Options", "nosniff"}};
inline void success(const ms::Reply &reply, const QJsonDocument &expected) {
    QCOMPARE(reply.status, 200);
    QVERIFY(reply.headers == headers);
    QCOMPARE(QJsonDocument::fromJson(QByteArray::fromStdString(reply.body)), expected);
}
inline void refusal(const ms::Reply &reply, int status = 503) {
    QCOMPARE(reply.status, status);
    QVERIFY(reply.headers == headers);
    QCOMPARE(reply.body,
             std::string(status == 403 ? R"({"code":"not_authorized","correlation_id":null})"
                                       : R"({"code":"unavailable","correlation_id":null})"));
}
} // namespace progress_test
