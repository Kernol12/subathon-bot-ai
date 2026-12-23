// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <subathon/server/scene_document.hpp>

namespace subathon::server::scene_storage {
QByteArray encode(const SceneContent &);
SceneContent decode(const QByteArray &);
} // namespace subathon::server::scene_storage
