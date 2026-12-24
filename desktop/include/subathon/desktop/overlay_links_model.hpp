// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QVariantList>

namespace subathon::desktop {

enum class OverlayLinkAction { Read, Issue, Revoke };

// One operation at a time, completed on the owning event loop. The names are this port's own,
// so that one object can serve it beside the other ports.
struct OverlayLinksTransport {
    using Completion = std::function<void(TransportResult)>;
    virtual ~OverlayLinksTransport() = default;
    virtual void requestOverlayLinks(OverlayLinkAction action, const QByteArray &authorization,
                                     const QByteArray &body, Completion completion) = 0;
    virtual void cancelOverlayLinks() = 0;
};

// The two links for OBS (http-api-overlay-links-v1). It reads their state every second and sends
// a command only when the owner asks for it, never a second time by itself.
class OverlayLinksModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    // A command may be sent now.
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    // From a command to the next valid read.
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    // While offered always timer, then progress: overlay, stateId (empty when unknown), changed
    // (empty without a time that can be shown), revision, actions (make, replace, revoke),
    // messageId and held. Never the link.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    OverlayLinksModel(Clock &wake, std::function<Time()> now);
    ~OverlayLinksModel() override;
    void setLanguageModel(LanguageModel &language);
    void bind(ConnectionModel &connection, LoginModel &login, OverlayLinksTransport &transport);
    void detach();
    bool offered() const;
    bool ready() const;
    bool busy() const;
    QString statusId() const;
    QVariantList rows() const;

    // `revision` is the one the owner saw when deciding. Anything else sends nothing.
    Q_INVOKABLE void issue(const QString &overlay, const QString &revision);
    Q_INVOKABLE void revoke(const QString &overlay, const QString &revision);
    // The new link that is still held, only for Show and Copy; otherwise empty.
    Q_INVOKABLE QString link(const QString &overlay) const;
    Q_INVOKABLE void closeLink(const QString &overlay);

  signals:
    void changed();
};

} // namespace subathon::desktop
