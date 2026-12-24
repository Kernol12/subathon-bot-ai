// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/overlay_links_model.hpp"

namespace subathon::desktop {

// #1654 stub: asks nothing and offers nothing.
OverlayLinksModel::OverlayLinksModel(Clock &, std::function<Time()>) {}
OverlayLinksModel::~OverlayLinksModel() = default;
void OverlayLinksModel::setLanguageModel(LanguageModel &) {}
void OverlayLinksModel::bind(ConnectionModel &, LoginModel &, OverlayLinksTransport &) {}
void OverlayLinksModel::detach() {}
bool OverlayLinksModel::offered() const { return false; }
bool OverlayLinksModel::ready() const { return false; }
bool OverlayLinksModel::busy() const { return false; }
QString OverlayLinksModel::statusId() const { return {}; }
QVariantList OverlayLinksModel::rows() const { return {}; }
void OverlayLinksModel::issue(const QString &, const QString &) {}
void OverlayLinksModel::revoke(const QString &, const QString &) {}
QString OverlayLinksModel::link(const QString &) const { return {}; }
void OverlayLinksModel::closeLink(const QString &) {}

} // namespace subathon::desktop
