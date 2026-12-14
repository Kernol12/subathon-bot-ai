// SPDX-License-Identifier: GPL-3.0-or-later
#include "adapter.hpp"

#include <gtest/gtest.h>

namespace {
using namespace socket_io_spike;

// Scripted peer frames. Version labels are never passed to the decoder by the peer.
constexpr auto open3 = R"(0{"sid":"engine","upgrades":[],"pingInterval":25000,"pingTimeout":5000})";
constexpr auto open4 =
    R"(0{"sid":"engine","upgrades":[],"pingInterval":25000,"pingTimeout":20000,"maxPayload":1000000})";
constexpr auto connected5 = R"(40{"sid":"socket"})";
constexpr auto event = R"(42["event",{"sample":1}])";

TEST(SocketIoSpike, StreamlabsExampleProfile) {
    Adapter client(Profile::Eio3Sio4);
    EXPECT_EQ(client.target(), "/socket.io/?EIO=3&transport=websocket");
    ASSERT_EQ(client.receive(open3), Result(Action::Wait));
    ASSERT_EQ(client.receive("40"), Result(Action::Connected));
    EXPECT_EQ(client.pingDue(), QByteArray("2"));
    ASSERT_EQ(client.receive("3"), Result(Action::Wait));
    EXPECT_EQ(client.receive(event), Result(Event{"event", {{"sample", 1}}}));
}

TEST(SocketIoSpike, TipeeeStreamCandidateEio3Sio4) {
    Adapter client(Profile::Eio3Sio4);
    ASSERT_EQ(client.receive(open3), Result(Action::Wait));
    EXPECT_TRUE(client.joinRoom().isEmpty());
    ASSERT_EQ(client.receive("40"), Result(Action::Connected));
    EXPECT_EQ(client.joinRoom(), R"(42["join-room",{}])");
    EXPECT_EQ(client.receive(R"(42["new-event",{"sample":2}])"),
              Result(Event{"new-event", {{"sample", 2}}}));
}

TEST(SocketIoSpike, TipeeeStreamCandidateEio4Sio5) {
    Adapter client(Profile::Eio4Sio5);
    EXPECT_EQ(client.target(), "/socket.io/?EIO=4&transport=websocket");
    ASSERT_EQ(client.receive(open4), Result(QByteArray("40")));
    EXPECT_TRUE(client.joinRoom().isEmpty());
    ASSERT_EQ(client.receive(connected5), Result(Action::Connected));
    EXPECT_EQ(client.joinRoom(), R"(42["join-room",{}])");
    EXPECT_TRUE(client.pingDue().isEmpty());
    ASSERT_EQ(client.receive("2"), Result(QByteArray("3")));
    EXPECT_EQ(client.receive(R"(42["new-event",{"sample":3}])"),
              Result(Event{"new-event", {{"sample", 3}}}));
}

TEST(SocketIoSpike, Eio3RejectsServerPing) {
    Adapter client(Profile::Eio3Sio4);
    ASSERT_EQ(client.receive(open3), Result(Action::Wait));
    ASSERT_EQ(client.receive("40"), Result(Action::Connected));
    EXPECT_EQ(client.receive("2"), Result(Action::Rejected));
    EXPECT_EQ(client.receive(event), Result(Action::Rejected));
}

TEST(SocketIoSpike, Eio4RejectsServerPong) {
    Adapter client(Profile::Eio4Sio5);
    ASSERT_EQ(client.receive(open4), Result(QByteArray("40")));
    ASSERT_EQ(client.receive(connected5), Result(Action::Connected));
    EXPECT_EQ(client.receive("3"), Result(Action::Rejected));
}

TEST(SocketIoSpike, Sio4RejectsConnectWithPayload) {
    Adapter client(Profile::Eio3Sio4);
    ASSERT_EQ(client.receive(open3), Result(Action::Wait));
    EXPECT_EQ(client.receive(connected5), Result(Action::Rejected));
}

TEST(SocketIoSpike, Sio5RejectsConnectWithoutPayload) {
    Adapter client(Profile::Eio4Sio5);
    ASSERT_EQ(client.receive(open4), Result(QByteArray("40")));
    EXPECT_EQ(client.receive("40"), Result(Action::Rejected));
}

TEST(SocketIoSpike, IncompleteOpen) {
    Adapter client(Profile::Eio3Sio4);
    EXPECT_EQ(client.receive(R"(0{"sid":"engine"})"), Result(Action::Rejected));
}

TEST(SocketIoSpike, EventBeforeNamespaceConnect) {
    Adapter client(Profile::Eio3Sio4);
    ASSERT_EQ(client.receive(open3), Result(Action::Wait));
    EXPECT_EQ(client.receive(event), Result(Action::Rejected));
}

TEST(SocketIoSpike, BareJsonAfterConnect) {
    Adapter client(Profile::Eio3Sio4);
    ASSERT_EQ(client.receive(open3), Result(Action::Wait));
    ASSERT_EQ(client.receive("40"), Result(Action::Connected));
    EXPECT_EQ(client.receive(R"(["event",{"sample":1}])"), Result(Action::Rejected));
}

TEST(SocketIoSpike, MalformedEvent) {
    Adapter client(Profile::Eio3Sio4);
    ASSERT_EQ(client.receive(open3), Result(Action::Wait));
    ASSERT_EQ(client.receive("40"), Result(Action::Connected));
    EXPECT_EQ(client.receive(R"(42["event",)"), Result(Action::Rejected));
}

TEST(SocketIoSpike, FrameByteLimit) {
    Adapter client(Profile::Eio3Sio4);
    ASSERT_EQ(client.receive(open3), Result(Action::Wait));
    ASSERT_EQ(client.receive("40"), Result(Action::Connected));
    const auto padded = QByteArray(event).leftJustified(4096, ' ');
    ASSERT_EQ(client.receive(padded), Result(Event{"event", {{"sample", 1}}}));
    EXPECT_EQ(client.receive(padded + ' '), Result(Action::Rejected));
}
} // namespace
