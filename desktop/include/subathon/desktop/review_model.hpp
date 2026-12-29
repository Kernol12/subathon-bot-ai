// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QTimeZone>
#include <QVariantList>
#include <memory>

class QUrl;

namespace subathon::desktop {

class ReviewTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~ReviewTransport() = default;
    // One read at a time; the names are this port's own, as those of the sign-out.
    virtual void readReview(const QByteArray &authorization, const QByteArray &body,
                            Completion completion) = 0;
    virtual void cancelReview() = 0;
};
std::unique_ptr<ReviewTransport> makeReviewHttp(const QUrl &origin); // in http_transport.cpp

// One page of the held support (http-api-contribution-review-v1 §3), only shown. It is read on
// entry, on refresh() and on next(), never on a timer, and forgotten when its page is left or the
// session ends. Detach before replacing a borrowed session or port.
class ReviewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are no rows, or empty
    // For each contribution its lines, each with a "caption" and a "word" of the catalog and a
    // "text" to be shown as it is. What a line does not have is empty.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool canRefresh READ canRefresh NOTIFY changed)
    Q_PROPERTY(bool canNext READ canNext NOTIFY changed)

  public:
    explicit ReviewModel(std::function<QTimeZone()> zone); // in which arrivals are shown
    ~ReviewModel() override;
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    bool offered() const;
    QString statusId() const;
    QVariantList rows() const;
    bool canRefresh() const;
    bool canNext() const;

    Q_INVOKABLE void enter(); // reads the first page, as soon as the server offers it
    Q_INVOKABLE void leave();
    Q_INVOKABLE void refresh(); // from the first page
    Q_INVOKABLE void next();

  signals:
    void changed();
    void offeredChanged();
};

} // namespace subathon::desktop
