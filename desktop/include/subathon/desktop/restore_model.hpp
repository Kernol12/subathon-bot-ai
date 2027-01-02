// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QJsonObject>
#include <QTimeZone>
#include <QVariantMap>
#include <memory>

namespace subathon::desktop {

// Reads a restored copy that waits for its owner, and continues it. One request at a time; the
// names are this port's own.
class RestoreTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~RestoreTransport() = default;
    virtual void readRestore(const QByteArray &authorization, Completion completion) = 0;
    virtual void continueRestore(const QByteArray &authorization, const QByteArray &body,
                                 Completion completion) = 0;
    virtual void cancelRestore() = 0;
};
std::unique_ptr<RestoreTransport> makeRestoreHttp(const class QUrl &origin); // the real port

// The review of a restored event (http-api-restore-v1): the saved clock as the server says it, and
// Continue, once for each question that was confirmed after a read. Nothing is sent before enter().
// Detach before replacing a borrowed session or port.
class RestoreModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    // Why there are no facts, or that the server has confirmed the Continue, as a catalog ID.
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    // Beside that: the copy had changed, or it is not known what became of the last Continue.
    Q_PROPERTY(QString noticeId READ noticeId NOTIFY changed)
    // The texts "restored" and, of an event that had started, "main", "grace", "saved" and "end",
    // which is empty without a fixed one; also "lifecycle" and "phase" as the server names them,
    // the IDs "reasons", and "waiting" (for the confirmation of the end) and "reached".
    Q_PROPERTY(QVariantMap facts READ facts NOTIFY changed)
    Q_PROPERTY(bool canAsk READ canAsk NOTIFY changed)
    Q_PROPERTY(bool asking READ asking NOTIFY changed)
    Q_PROPERTY(bool canCheck READ canCheck NOTIFY changed)

  public:
    explicit RestoreModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {}
    ~RestoreModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, RestoreTransport &port);
    void detach();
    // Spells the facts in the chosen format, or else as the system did when they were read.
    void setLanguageModel(LanguageModel &language);
    bool offered() const { return offered_; }
    QString statusId() const { return status_; }
    QString noticeId() const { return notice_; }
    QVariantMap facts() const { return facts_; }
    bool canAsk() const;
    bool asking() const { return asking_; }
    bool canCheck() const { return open_ && sent_ == Sent::None && live(); }

    Q_INVOKABLE void enter();   // reads once
    Q_INVOKABLE void ask();     // whether to continue, which sends nothing
    Q_INVOKABLE void dismiss(); // takes the question back
    Q_INVOKABLE void confirm(); // continues from what was read
    Q_INVOKABLE void check();   // asks the server again what it offers, and then reads once

  signals:
    void changed();

  private:
    bool live() const;
    void sessionChanged();
    void clear();
    void drop(bool wrote);
    void send(const QByteArray &body = {});
    void complete(const TransportResult &result);
    bool take(const HttpReply &reply, bool wrote);

    std::function<QTimeZone()> zone_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    RestoreTransport *transport_ = nullptr;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0, session_ = 0;
    enum class Sent { None, Read, Continue } sent_ = Sent::None;
    bool offered_ = false, connected_ = false, open_ = false, asking_ = false;
    bool due_ = false;      // to be read as soon as the server can be asked
    bool returned_ = false; // a loss was already followed by such a read, without an answer since
    QString status_, notice_, revision_; // the last only of a copy that waits
    QVariantMap facts_;
    struct Source {
        QJsonObject review;
        QTimeZone zone;
        QLocale usual;
    };
    std::optional<Source> source_;  // of the facts, and only as long as they are there
    std::optional<QLocale> format_; // the chosen one
    QMetaObject::Connection languageConnection_;
};

} // namespace subathon::desktop
