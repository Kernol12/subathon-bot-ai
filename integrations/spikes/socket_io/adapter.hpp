// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArrayView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <string_view>
#include <variant>

namespace socket_io_spike {

enum class Profile { Eio3Sio4, Eio4Sio5 };
enum class Action { Wait, Connected, Rejected };
struct Event {
    QString name;
    QJsonObject argument;
    bool operator==(const Event &) const = default;
};

// Bytes in a result are one outgoing text frame.
using Result = std::variant<Action, QByteArray, Event>;

class Adapter {
  public:
    explicit Adapter(Profile profile) : legacy(profile == Profile::Eio3Sio4) {}

    std::string_view target() const {
        return legacy ? "/socket.io/?EIO=3&transport=websocket"
                      : "/socket.io/?EIO=4&transport=websocket";
    }

    Result receive(QByteArrayView frame) {
        if (phase == Phase::Failed || frame.isEmpty() || frame.size() > 4096)
            return reject();

        if (phase == Phase::Opening) {
            if (frame.front() != '0' || !validOpen(objectAfter(frame, 1)))
                return reject();
            phase = Phase::Joining;
            if (legacy)
                return Action::Wait;
            return QByteArray("40");
        }

        // Engine.IO heartbeats are independent of the namespace handshake.
        if (!legacy && frame == "2")
            return QByteArray("3");
        if (legacy && awaitingPong && frame == "3") {
            awaitingPong = false;
            return Action::Wait;
        }

        if (phase == Phase::Joining) {
            if (!frame.startsWith("40"))
                return reject();
            if (legacy ? frame.size() != 2
                       : objectAfter(frame, 2).value("sid").toString().isEmpty())
                return reject();
            phase = Phase::Connected;
            return Action::Connected;
        }

        // Engine.IO MESSAGE, Socket.IO EVENT, default namespace, one object argument.
        if (!frame.startsWith("42["))
            return reject();
        const auto items = QJsonDocument::fromJson(frame.sliced(2).toByteArray()).array();
        if (items.size() != 2 || items.at(0).toString().isEmpty() || !items.at(1).isObject())
            return reject();
        return Event{items.at(0).toString(), items.at(1).toObject()};
    }

    // The test supplies the timer tick.
    QByteArray pingDue() {
        if (!legacy || awaitingPong || phase == Phase::Opening || phase == Phase::Failed)
            return {};
        awaitingPong = true;
        return "2";
    }

    // Exercise only event framing and ordering. Deliberately omit the room and user.
    QByteArray joinRoom() const {
        if (phase != Phase::Connected)
            return {};
        const QJsonArray data{"join-room", QJsonObject{}};
        return "42" + QJsonDocument(data).toJson(QJsonDocument::Compact);
    }

  private:
    enum class Phase { Opening, Joining, Connected, Failed };
    const bool legacy;
    Phase phase = Phase::Opening;
    bool awaitingPong = false;

    static QJsonObject objectAfter(QByteArrayView frame, qsizetype prefix) {
        return QJsonDocument::fromJson(frame.sliced(prefix).toByteArray()).object();
    }

    bool validOpen(const QJsonObject &data) const {
        const auto upgrades = data.value("upgrades");
        return !data.value("sid").toString().isEmpty() && upgrades.isArray() &&
               upgrades.toArray().isEmpty() && data.value("pingInterval").toInteger() > 0 &&
               data.value("pingTimeout").toInteger() > 0 &&
               (legacy || data.value("maxPayload").toInteger() > 0);
    }

    Action reject() {
        phase = Phase::Failed;
        return Action::Rejected;
    }
};

} // namespace socket_io_spike
