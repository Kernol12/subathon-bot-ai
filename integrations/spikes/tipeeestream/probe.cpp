// SPDX-License-Identifier: GPL-3.0-or-later
#include "../socket_io/adapter.hpp"

#include <gtest/gtest.h>

namespace {
using namespace socket_io_spike;

constexpr auto open3 = R"(0{"sid":"engine","upgrades":[],"pingInterval":25000,"pingTimeout":5000})";
constexpr auto open4 =
    R"(0{"sid":"engine","upgrades":[],"pingInterval":25000,"pingTimeout":20000,"maxPayload":1000000})";
constexpr auto connect5 = R"(40{"sid":"socket"})";
constexpr auto live = R"(42["new-event",{"event":{
    "type":"donation","id":7,"ref":"seven",
    "created_at":"2000-01-01T01:00:00+0100","inserted_at":"2000-01-01T01:00:03+0100",
    "parameters":{"amount":12,"currency":"EUR"}
}}])";

Adapter joined(Profile profile) {
    Adapter client(profile);
    if (profile == Profile::Eio3Sio4) {
        EXPECT_EQ(client.target(), "/socket.io/?EIO=3&transport=websocket");
        EXPECT_EQ(client.receive(open3), Result(Action::Wait));
        EXPECT_TRUE(client.joinRoom().isEmpty());
        EXPECT_EQ(client.receive("40"), Result(Action::Connected));
        EXPECT_EQ(client.pingDue(), "2");
        EXPECT_EQ(client.receive("3"), Result(Action::Wait));
    } else {
        EXPECT_EQ(client.target(), "/socket.io/?EIO=4&transport=websocket");
        EXPECT_EQ(client.receive(open4), Result(QByteArray("40")));
        EXPECT_TRUE(client.joinRoom().isEmpty());
        EXPECT_EQ(client.receive(connect5), Result(Action::Connected));
        EXPECT_TRUE(client.pingDue().isEmpty());
        EXPECT_EQ(client.receive("2"), Result(QByteArray("3")));
    }
    EXPECT_EQ(client.joinRoom(), R"(42["join-room",{}])");
    return client;
}

QJsonObject replay(Profile profile, QByteArrayView frame = live) {
    const auto result = joined(profile).receive(frame);
    const auto *delivery = std::get_if<Event>(&result);
    if (!delivery) {
        ADD_FAILURE() << "Expected an EVENT";
        return {};
    }
    EXPECT_EQ(delivery->name, "new-event");
    const auto event = delivery->argument.value("event");
    EXPECT_TRUE(event.isObject());
    return event.toObject();
}

TEST(TipeeeStream, Eio3Sio4) {
    const auto event = replay(Profile::Eio3Sio4);
    EXPECT_EQ(event.value("type"), "donation");
    EXPECT_EQ(event.value("id"), 7);
    EXPECT_EQ(event.value("ref"), "seven");
}

TEST(TipeeeStream, Eio4Sio5) {
    const auto event = replay(Profile::Eio4Sio5);
    EXPECT_EQ(event.value("type"), "donation");
    EXPECT_EQ(event.value("id"), 7);
    EXPECT_EQ(event.value("ref"), "seven");
}

TEST(TipeeeStream, MismatchedConnect) {
    Adapter legacy(Profile::Eio3Sio4);
    Adapter modern(Profile::Eio4Sio5);
    ASSERT_EQ(legacy.receive(open3), Result(Action::Wait));
    ASSERT_EQ(modern.receive(open4), Result(QByteArray("40")));
    EXPECT_EQ(legacy.receive(connect5), Result(Action::Rejected));
    EXPECT_EQ(modern.receive("40"), Result(Action::Rejected));
    EXPECT_TRUE(legacy.joinRoom().isEmpty());
    EXPECT_TRUE(modern.joinRoom().isEmpty());
}

TEST(TipeeeStream, MismatchedHeartbeat) {
    EXPECT_EQ(joined(Profile::Eio3Sio4).receive("2"), Result(Action::Rejected));
    EXPECT_EQ(joined(Profile::Eio4Sio5).receive("3"), Result(Action::Rejected));
}

TEST(TipeeeStream, MalformedFramesRequireFreshConnection) {
    for (const auto profile : {Profile::Eio3Sio4, Profile::Eio4Sio5}) {
        for (const auto *frame : {R"(42["new-event",)", R"(42["new-event",[]])"}) {
            auto client = joined(profile);
            EXPECT_EQ(client.receive(frame), Result(Action::Rejected));
            EXPECT_EQ(client.receive(live), Result(Action::Rejected));
        }
    }
}

// These comparisons describe fixture fields only. Scope is local to this provider.
enum class Comparison { OutsideScope, Missing, Equal, Different };

Comparison compare(const QString &leftAccount, const QJsonObject &left, const QString &rightAccount,
                   const QJsonObject &right, const QString &field) {
    const auto type = left.value("type").toString();
    if (leftAccount.isEmpty() || rightAccount.isEmpty() || type.isEmpty() ||
        right.value("type").toString().isEmpty())
        return Comparison::Missing;
    if (leftAccount != rightAccount || type != right.value("type").toString())
        return Comparison::OutsideScope;

    const auto a = left.value(field);
    const auto b = right.value(field);
    const auto present = [](const QJsonValue &value) {
        return value.isDouble() || !value.toString().isEmpty();
    };
    if (!present(a) || !present(b))
        return Comparison::Missing;
    return a == b ? Comparison::Equal : Comparison::Different;
}

// Fake history in scripted order. Select donations before applying offset and limit.
QList<QJsonObject> page(const QByteArray &body, int offset, int limit) {
    const auto rows = QJsonDocument::fromJson(body).object().value("events");
    EXPECT_TRUE(rows.isArray());
    QList<QJsonObject> donations;
    for (const auto &row : rows.toArray()) {
        const auto event = row.toObject();
        if (event.value("type") == "donation")
            donations.append(event);
    }
    return donations.mid(offset, limit);
}

constexpr auto history = R"({"events":[
    {"type":"subscription","id":7,"ref":"seven"},
    {"type":"donation","id":7,"ref":"seven","created_at":"2000-01-01T00:00:00Z",
     "parameters":{"amount":"12.00","currency":"EUR"}},
    {"type":"donation","id":6,"ref":"six"}
]})";

TEST(TipeeeStream, ReconnectAndFilteredOverlap) {
    const auto first = page(history, 0, 1);
    ASSERT_EQ(first.size(), 1);
    EXPECT_EQ(first.front().value("type"), "donation");
    const auto second = page(history, 1, 1);
    ASSERT_EQ(second.size(), 1);
    EXPECT_EQ(second.front().value("id"), 6);

    for (const auto profile : {Profile::Eio3Sio4, Profile::Eio4Sio5}) {
        const auto original = replay(profile);
        const auto repeated = replay(profile);
        EXPECT_EQ(repeated, original);
        for (const auto *field : {"id", "ref"}) {
            EXPECT_EQ(compare("A", repeated, "A", first.front(), field), Comparison::Equal);
            EXPECT_EQ(compare("A", repeated, "B", first.front(), field), Comparison::OutsideScope);
            EXPECT_EQ(compare("A", repeated, "A", second.front(), field), Comparison::Different);
        }
    }

    // Insert a newer donation between two reads. Offset 1 now repeats the first row's ID.
    const auto shifted = page(R"({"events":[
        {"type":"donation","id":8,"ref":"eight"},
        {"type":"donation","id":7,"ref":"seven"},
        {"type":"donation","id":6,"ref":"six"}
    ]})",
                              1, 1);
    ASSERT_EQ(shifted.size(), 1);
    EXPECT_EQ(shifted.front().value("id"), 7);
}

TEST(TipeeeStream, CandidatesCanDisagreeOrBeAbsent) {
    const auto original = replay(Profile::Eio3Sio4);
    const auto alternatives = page(R"({"events":[
        {"type":"donation","id":7,"ref":"other"},
        {"type":"donation","id":8,"ref":"seven"},
        {"type":"donation","id":null,"ref":""},
        {"type":"donation","parameters":{"amount":12,"currency":"EUR"}}
    ]})",
                                   0, 4);
    ASSERT_EQ(alternatives.size(), 4);
    EXPECT_EQ(compare("A", original, "A", alternatives[0], "id"), Comparison::Equal);
    EXPECT_EQ(compare("A", original, "A", alternatives[0], "ref"), Comparison::Different);
    EXPECT_EQ(compare("A", original, "A", alternatives[1], "id"), Comparison::Different);
    EXPECT_EQ(compare("A", original, "A", alternatives[1], "ref"), Comparison::Equal);
    const QJsonObject subscription{{"type", "subscription"}, {"id", 7}, {"ref", "seven"}};
    for (const auto *field : {"id", "ref"}) {
        EXPECT_EQ(compare("A", original, "A", subscription, field), Comparison::OutsideScope);
        EXPECT_EQ(compare("A", original, "A", alternatives[2], field), Comparison::Missing);
        EXPECT_EQ(compare("A", original, "A", alternatives[3], field), Comparison::Missing);
    }
}

TEST(TipeeeStream, DistinctAndMissingSourceTimestamps) {
    const auto socket = replay(Profile::Eio4Sio5);
    const auto rows = page(history, 0, 2);
    ASSERT_EQ(rows.size(), 2);
    EXPECT_EQ(socket.value("created_at"), "2000-01-01T01:00:00+0100");
    EXPECT_EQ(socket.value("inserted_at"), "2000-01-01T01:00:03+0100");
    EXPECT_EQ(rows[0].value("created_at"), "2000-01-01T00:00:00Z");
    EXPECT_TRUE(rows[0].value("inserted_at").isUndefined());
    EXPECT_TRUE(rows[1].value("created_at").isUndefined());
    EXPECT_TRUE(rows[1].value("inserted_at").isUndefined());
}

TEST(TipeeeStream, AmountRepresentations) {
    const auto socket = replay(Profile::Eio3Sio4).value("parameters").toObject();
    const auto rows = page(history, 0, 2);
    ASSERT_EQ(rows.size(), 2);
    const auto archived = rows[0].value("parameters").toObject();
    EXPECT_EQ(socket.value("amount").toInteger(), 12);
    EXPECT_EQ(archived.value("amount").toString(), "12.00");
    EXPECT_EQ(socket.value("currency"), "EUR");
    EXPECT_EQ(archived.value("currency"), "EUR");
    EXPECT_TRUE(rows[1].value("parameters").isUndefined());

    // A JSON number can lose its original precision spelling in the shared decoder.
    const auto decimal =
        replay(Profile::Eio4Sio5,
               R"(42["new-event",{"event":{"type":"donation","parameters":{"amount":12.00}}}])");
    const auto params = decimal.value("parameters").toObject();
    EXPECT_EQ(params.value("amount").toJson(), QByteArray("12"));
    EXPECT_TRUE(params.value("currency").isUndefined());
}

TEST(TipeeeStream, NoConfirmationOrRefundLinkInDeletionExample) {
    const auto deleted = replay(Profile::Eio4Sio5, R"(42["new-event",{"event":{
        "type":"donation","id":7,"ref":"seven","deleted_at":"2000-01-02T00:00:00Z",
        "parameters":{"amount":"12.000001","currency":"USD"},
        "parameters.amount":"13.00","formattedAmount":"12.00"
    }}])");
    const auto rows = page(history, 0, 1);
    ASSERT_EQ(rows.size(), 1);
    for (const auto *field : {"id", "ref"})
        EXPECT_EQ(compare("A", deleted, "A", rows.front(), field), Comparison::Equal);

    // Inventory the entire payload without guessing names for undocumented status fields.
    EXPECT_EQ(deleted.keys(), QStringList({"deleted_at", "formattedAmount", "id", "parameters",
                                           "parameters.amount", "ref", "type"}));
    const auto params = deleted.value("parameters").toObject();
    EXPECT_EQ(params, QJsonObject({{"amount", "12.000001"}, {"currency", "USD"}}));
    EXPECT_EQ(deleted.value("parameters.amount"), "13.00");
    EXPECT_EQ(deleted.value("formattedAmount"), "12.00");
    EXPECT_EQ(deleted.value("deleted_at"), "2000-01-02T00:00:00Z");
    EXPECT_EQ(rows.front().keys(), QStringList({"created_at", "id", "parameters", "ref", "type"}));
    EXPECT_EQ(rows.front().value("parameters").toObject(),
              QJsonObject({{"amount", "12.00"}, {"currency", "EUR"}}));
}
} // namespace
