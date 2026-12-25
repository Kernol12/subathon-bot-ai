// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QLocale>
#include <QVariantList>

#include <array>

namespace subathon::desktop {

namespace overlay_links {
struct State;
}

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
    bool offered() const { return offered_; }
    bool ready() const;
    bool busy() const { return busy_; }
    QString statusId() const;
    QVariantList rows() const;

    // `revision` is the one the owner saw when deciding. Anything else sends nothing.
    Q_INVOKABLE void issue(const QString &overlay, const QString &revision) {
        command(OverlayLinkAction::Issue, overlay, revision);
    }
    Q_INVOKABLE void revoke(const QString &overlay, const QString &revision) {
        command(OverlayLinkAction::Revoke, overlay, revision);
    }
    // The new link that is still held, only for Show and Copy; otherwise empty.
    Q_INVOKABLE QString link(const QString &overlay) const;
    Q_INVOKABLE void closeLink(const QString &overlay);

  signals:
    void changed();

  private:
    // What the program keeps about one overlay besides the state from the server.
    struct Link {
        QByteArray held; // the new link, until it is closed or no longer valid
        qint64 heldRevision = 0;
        std::optional<qint64> lost; // the revision whose held link went with the connection
        // The last command, while no answer has settled it, and the revision it expected.
        std::optional<std::pair<OverlayLinkAction, qint64>> attempt;
        QString message; // what a settled command or a read left to say
        void wipe();
    };

    void sessionChanged();
    void cancel();
    void forget();
    void update();
    void command(OverlayLinkAction action, const QString &overlay, const QString &revision);
    void request(OverlayLinkAction action, const QByteArray &body);
    void complete(OverlayLinkAction action, HttpReply *reply);
    bool settles(OverlayLinkAction action, HttpReply &reply);
    void acceptRead(const HttpReply &reply);
    bool known() const;
    QString messageOf(qsizetype index) const;

    Clock &wake_;
    std::function<Time()> now_;
    QLocale locale_;
    QMetaObject::Connection languageConnection_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    OverlayLinksTransport *transport_ = nullptr;
    quint64 operation_ = 0; // a late answer carries an older one
    quint64 session_ = 0;   // the one the last request was sent with
    bool offered_ = false;
    bool active_ = false; // offered, and the server can be asked
    bool pending_ = false;
    bool busy_ = false;
    qsizetype commanded_ = 0; // the overlay of the last command
    Time next_{};
    Time expires_{};
    QString status_;
    QList<overlay_links::State> states_; // empty while unknown
    std::array<Link, 2> links_;
};

} // namespace subathon::desktop
